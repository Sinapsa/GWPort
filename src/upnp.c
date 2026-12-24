/* UPnP port forwarding for network play: the host asks the router (an
 * Internet Gateway Device) to forward its TCP port to this PC, so players
 * on the internet can join without a manual port forward.
 *
 * All in a worker thread (the router may take seconds or not answer):
 *  1. SSDP: M-SEARCH by UDP multicast to 239.255.255.250:1900 for an
 *     InternetGatewayDevice (1 and 2) or a WANIPConnection; the answers
 *     carry LOCATION, the URL of the device description.
 *  2. HTTP GET of the description: the controlURL of the service
 *     WANIPConnection:2 / :1 or WANPPPConnection:1.
 *  3. SOAP AddPortMapping (TCP, external port = internal port, to this PC's
 *     address on the router's network; lease 4 h, or permanent for routers
 *     that only take that, error 725), then GetExternalIPAddress.
 *  DeletePortMapping when the host stops hosting and at the exit.
 * GWPORT_UPNP=0 turns it off. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "trap.h"

#define ULOG(fmt, ...) gw_log("upnp: " fmt, ##__VA_ARGS__)

static CRITICAL_SECTION cs;
static HANDLE worker;
static volatile int want_port, mapped_port, state;   /* UPNP_* (upnp.h order) */
static char public_ip[48], local_ip[48];
static char ctl_host[128], ctl_path[256], svc_type[96];
static int ctl_port;
static volatile int disabled;

enum { U_OFF, U_SEARCH, U_OPEN, U_NO_ROUTER, U_FAILED, U_PRIVATE };

int upnp_state(void) { return disabled ? U_OFF : state; }
const char *upnp_public_ip(void) { return public_ip; }

/* "http://host[:port]/path" */
static int parse_url(const char *u, char *host, size_t hs, int *port, char *path, size_t ps)
{
    if (_strnicmp(u, "http://", 7)) return 0;
    u += 7;
    const char *e = u;
    while (*e && *e != '/' && *e != ':') e++;
    snprintf(host, hs, "%.*s", (int)(e - u), u);
    *port = 80;
    if (*e == ':') { *port = atoi(e + 1); while (*e && *e != '/') e++; }
    snprintf(path, ps, "%s", *e ? e : "/");
    return host[0] != 0;
}

/* one HTTP exchange (Connection: close): the whole answer in out */
static int http(const char *host, int port, const char *req, char *out, int outsz, char *lip, size_t lsz)
{
    struct addrinfo hints = {0}, *res = NULL;
    char ps[8];
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(ps, sizeof ps, "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) || !res) return -1;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    connect(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    struct timeval tv = {3, 0};
    if (select(0, NULL, &w, NULL, &tv) != 1) { closesocket(s); return -1; }
    nb = 0;
    ioctlsocket(s, FIONBIO, &nb);
    DWORD to = 4000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof to);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof to);
    if (lip) {   /* our address on the router's network */
        struct sockaddr_in a;
        int al = sizeof a;
        if (!getsockname(s, (struct sockaddr *)&a, &al)) inet_ntop(AF_INET, &a.sin_addr, lip, lsz);
    }
    int n = (int)strlen(req), done = 0;
    while (done < n) {
        int r = send(s, req + done, n - done, 0);
        if (r <= 0) { closesocket(s); return -1; }
        done += r;
    }
    int got = 0;
    for (;;) {
        int r = recv(s, out + got, outsz - 1 - got, 0);
        if (r <= 0) break;
        got += r;
        if (got >= outsz - 1) break;
    }
    out[got] = 0;
    closesocket(s);
    return got;
}

/* the text between <tag> and </tag> after p (namespace prefixes allowed) */
static int xml_text(const char *p, const char *tag, char *out, size_t os)
{
    char open[64];
    snprintf(open, sizeof open, "%s>", tag);
    const char *a = p;
    while ((a = strstr(a, open))) {
        if (a > p && (a[-1] == '<' || a[-1] == ':')) break;
        a++;
    }
    if (!a) return 0;
    a += strlen(open);
    const char *e = strchr(a, '<');
    if (!e) return 0;
    while (*a == ' ' || *a == '\r' || *a == '\n' || *a == '\t') a++;
    size_t l = (size_t)(e - a);
    while (l && (a[l - 1] == ' ' || a[l - 1] == '\r' || a[l - 1] == '\n' || a[l - 1] == '\t')) l--;
    snprintf(out, os, "%.*s", (int)l, a);
    return 1;
}

/* the device description at loc: the port mapping service's control URL */
static int read_description(const char *loc)
{
    char host[128], path[256], req[512];
    int port;
    static char buf[65536];
    if (!parse_url(loc, host, sizeof host, &port, path, sizeof path)) return 0;
    snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", path, host, port);
    if (http(host, port, req, buf, sizeof buf, local_ip, sizeof local_ip) <= 0) { ULOG("no description from %s", loc); return 0; }
    static const char *types[] = {"urn:schemas-upnp-org:service:WANIPConnection:2",
                                  "urn:schemas-upnp-org:service:WANIPConnection:1",
                                  "urn:schemas-upnp-org:service:WANPPPConnection:1"};
    for (int i = 0; i < 3; i++) {
        const char *t = strstr(buf, types[i]);
        if (!t) continue;
        char cu[200];
        if (!xml_text(t, "controlURL", cu, sizeof cu)) continue;
        snprintf(svc_type, sizeof svc_type, "%s", types[i]);
        if (!_strnicmp(cu, "http://", 7)) {
            if (!parse_url(cu, ctl_host, sizeof ctl_host, &ctl_port, ctl_path, sizeof ctl_path)) continue;
        } else {
            snprintf(ctl_host, sizeof ctl_host, "%s", host);
            ctl_port = port;
            snprintf(ctl_path, sizeof ctl_path, "%s%s", cu[0] == '/' ? "" : "/", cu);
        }
        ULOG("router %s:%d, service %s, control %s, this PC %s", ctl_host, ctl_port, svc_type + 29, ctl_path, local_ip);
        return 1;
    }
    ULOG("%s has no port mapping service", loc);
    return 0;
}

/* SSDP search: the first answering gateway with a port mapping service */
static int discover(void)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    int ttl = 2;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof ttl);
    struct sockaddr_in to = {0};
    to.sin_family = AF_INET;
    to.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &to.sin_addr);
    static const char *st[] = {"urn:schemas-upnp-org:device:InternetGatewayDevice:1",
                               "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
                               "urn:schemas-upnp-org:service:WANIPConnection:1"};
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 3; i++) {
            char m[256];
            snprintf(m, sizeof m, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: %s\r\n\r\n", st[i]);
            sendto(s, m, (int)strlen(m), 0, (struct sockaddr *)&to, sizeof to);
        }
        DWORD until = GetTickCount() + 3000;
        char tried[4][256];
        int nt = 0;
        while ((int32_t)(GetTickCount() - until) < 0) {
            fd_set r;
            FD_ZERO(&r);
            FD_SET(s, &r);
            struct timeval tv = {0, 250000};
            if (select(0, &r, NULL, NULL, &tv) != 1) continue;
            char buf[2048];
            int n = recv(s, buf, sizeof buf - 1, 0);
            if (n <= 0) continue;
            buf[n] = 0;
            for (char *l = buf; l && *l; ) {   /* the LOCATION header */
                char *e = strstr(l, "\r\n");
                if (e) *e = 0;
                if (!_strnicmp(l, "LOCATION:", 9)) {
                    char *v = l + 9;
                    while (*v == ' ') v++;
                    int seen = 0;
                    for (int k = 0; k < nt; k++) seen |= !strcmp(tried[k], v);
                    if (!seen && nt < 4) {
                        snprintf(tried[nt++], sizeof tried[0], "%.255s", v);
                        if (read_description(v)) { closesocket(s); return 1; }
                    }
                }
                l = e ? e + 2 : NULL;
            }
        }
    }
    closesocket(s);
    return 0;
}

/* a SOAP action on the control URL; returns the HTTP status, the answer in out */
static int soap(const char *action, const char *args, char *out, int outsz)
{
    char body[1536], req[2560];
    snprintf(body, sizeof body,
             "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%s xmlns:u=\"%s\">%s</u:%s>"
             "</s:Body></s:Envelope>\r\n", action, svc_type, args, action);
    snprintf(req, sizeof req,
             "POST %s HTTP/1.1\r\nHost: %s:%d\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
             "SOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
             ctl_path, ctl_host, ctl_port, svc_type, action, (int)strlen(body), body);
    if (http(ctl_host, ctl_port, req, out, outsz, NULL, 0) <= 0) return -1;
    return !strncmp(out, "HTTP/", 5) ? atoi(strchr(out, ' ') ? strchr(out, ' ') + 1 : out) : -1;
}

static int soap_error(const char *out)
{
    char e[16];
    return xml_text(out, "errorCode", e, sizeof e) ? atoi(e) : 0;
}

static int is_private(const char *ip)
{
    int a, b;
    if (sscanf(ip, "%d.%d", &a, &b) != 2) return 1;
    return a == 10 || a == 127 || a == 0 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) ||
           (a == 100 && b >= 64 && b <= 127) || (a == 169 && b == 254);
}

static int add_mapping(int port)
{
    static char out[8192];
    char args[512];
    for (int lease = 14400; ; lease = 0) {
        snprintf(args, sizeof args,
                 "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>TCP</NewProtocol>"
                 "<NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
                 "<NewPortMappingDescription>Gene Wars (GWPort)</NewPortMappingDescription>"
                 "<NewLeaseDuration>%d</NewLeaseDuration>", port, port, local_ip, lease);
        int st = soap("AddPortMapping", args, out, sizeof out);
        if (st == 200) { ULOG("TCP port %d forwarded to %s (lease %d s)", port, local_ip, lease); return 1; }
        int err = soap_error(out);
        if (err == 725 && lease) continue;   /* OnlyPermanentLeasesSupported */
        ULOG("AddPortMapping failed: HTTP %d, error %d%s", st, err,
             err == 718 ? " (the port is forwarded to another PC)" : err == 606 ? " (not allowed: UPnP control off on the router?)" : "");
        return 0;
    }
}

static void delete_mapping(int port)
{
    static char out[4096];
    char args[256];
    snprintf(args, sizeof args, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>TCP</NewProtocol>", port);
    int st = soap("DeletePortMapping", args, out, sizeof out);
    ULOG("TCP port %d: forwarding removed (HTTP %d)", port, st);
}

static DWORD WINAPI work(LPVOID unused)
{
    (void)unused;
    int found = 0;
    for (;;) {
        Sleep(200);
        EnterCriticalSection(&cs);
        int want = want_port;
        if (want != mapped_port) {
            if (mapped_port) { if (state == U_OPEN || state == U_PRIVATE) delete_mapping(mapped_port); mapped_port = 0; state = U_OFF; }
            if (want) {
                state = U_SEARCH;
                if (!found) {
                    ULOG("looking for the router");
                    found = discover();
                    if (!found) ULOG("no UPnP router answered (UPnP off on the router, or none)");
                }
                if (!found) { state = U_NO_ROUTER; mapped_port = want; }   /* do not search again for this port */
                else if (add_mapping(want)) {
                    static char out[4096];
                    mapped_port = want;
                    state = U_OPEN;
                    if (soap("GetExternalIPAddress", "", out, sizeof out) == 200 &&
                        xml_text(out, "NewExternalIPAddress", public_ip, sizeof public_ip)) {
                        ULOG("the router's internet address: %s", public_ip);
                        if (is_private(public_ip)) {
                            state = U_PRIVATE;
                            ULOG("that address is private: the provider shares one public address (CGNAT), players outside cannot reach this PC");
                        }
                    }
                } else { state = U_FAILED; mapped_port = want; }
            }
        }
        LeaveCriticalSection(&cs);
    }
    return 0;
}

/* gw_exit (ExitProcess skips atexit): remove the forwarding */
void upnp_shutdown(void)
{
    if (!worker) return;
    EnterCriticalSection(&cs);   /* the worker is between steps */
    if (mapped_port && (state == U_OPEN || state == U_PRIVATE)) delete_mapping(mapped_port);
    mapped_port = want_port = 0;
    /* the worker stays blocked: the process is ending */
}

/* the host listens on port (0: hosting stopped) */
void upnp_forward(int port)
{
    if (disabled) return;
    if (!worker) {
        const char *e = getenv("GWPORT_UPNP");
        if (e && (*e == '0' || !_stricmp(e, "off"))) { disabled = 1; ULOG("off (GWPORT_UPNP)"); return; }
        if (!port) return;
        InitializeCriticalSection(&cs);
        worker = CreateThread(NULL, 0, work, NULL, 0, NULL);
    }
    want_port = port;
}
