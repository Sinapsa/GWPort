/* Network play over TCP: the port plays the part of Bullfrog's external IPX
 * network driver.
 *
 * GW.EXE's network library (dos_net, service type 1 "IPX") does not talk to
 * IPX itself. "-i:N" on the command line (parsed at code 0x8418e, stored by
 * LbNetworkSetupIPXAddress 0x9bc94 at data 0xa2490) gives it the linear
 * address N of a command block that a real-mode driver (a TSR) shares with
 * it. For each request the library writes a function code at block+2 and
 * calls the driver's interrupt (the word at block+0) through DPMI 0300h. The
 * driver delivers incoming packets into receive slots and raises a flag per
 * slot. Block layout (found from the library's code, 0xacb20-0xafea0):
 *   +0x00 w  interrupt number (ours: NET_INT)
 *   +0x02 w  function code
 *   +0x04 w  length of the packet in the send buffer
 *   +0x08 w  socket (functions 8 and 9; big-endian, 0x4545 + service flags)
 *   +0x0a..  library state (+0x0a session active, +0x0b list count,
 *            +0x0c/+0x0d player numbers, +0x34 name, +0x43/+0x44)
 *   +0x0e 4  destination network (functions 2 and 4)
 *   +0x12 6  destination node
 *   +0x2a 4  our network  (the driver fills it in)
 *   +0x2e 6  our node     (the driver fills it in)
 *   +0x46+i  slot i holds a received packet (the library clears it)
 *   +0x64    send buffer (slot 0)
 *   +0x64 + i*0x21c  receive slot i (i = 1..29; we deliver into 2..29,
 *            because +0x280 = slot 1 holds the address list of 5 / 0x0b)
 *   +0x280 + k*14  address list: network 4, node 6, 4 more bytes
 * Function codes:
 *   1 poll (the library then looks at the slot flags)
 *   2, 4  send the buffer to one address (+0x0e / +0x12)
 *   3     broadcast the buffer
 *   5, 0x0b  send the buffer to the addresses in the list (+0x0b = count)
 *   8     open socket   9  close socket
 * Packets carry the sender's address in their own header ("BU", game id,
 * session name, node at +0x1c, network at +0x22), so a slot holds only the
 * packet itself.
 *
 * Transport: one game hosts (listens on TCP), the others connect to it. Every
 * packet goes as a frame to the host, which delivers or forwards it (a star;
 * broadcasts go to everyone but the sender). Frame: u16 length of the rest,
 * destination node 6 (FF.. broadcast, 00.. "to the host only": hello),
 * source node 6, packet.
 *
 * GWPORT_NET=host[:PORT] | ADDRESS[:PORT] turns it on; GWPORT_NETLOG=1 logs
 * every driver call. The debug command "net" shows the state. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "game.h"
#include "trap.h"
#include "er.h"

#define NET_INT      0x7a        /* the interrupt IPX drivers used */
#define NET_PORT     4545
#define BLOCK_SIZE   0x4000
#define SLOT0        0x64
#define SLOT_SIZE    0x21c
#define SLOTS        30
#define FIRST_RX     2
#define LIST         0x280
#define MAX_PKT      SLOT_SIZE
#define MAX_CONN     8
#define QUEUE        1024        /* room for a few seconds of simulated lag */

static uint8_t block[BLOCK_SIZE] __attribute__((aligned(16)));

static int net_on, is_host, port = NET_PORT, sock_open, logging;
static char host_name[128];
static uint8_t my_node[6];
static SOCKET lsock = INVALID_SOCKET;

static struct conn {
    SOCKET s;
    uint8_t node[6];
    int known;
    uint8_t in[2 + 12 + MAX_PKT + 16];
    int have;
} conns[MAX_CONN];   /* host: its clients; client: conns[0] = the host */

static struct { uint16_t len; DWORD at; uint8_t data[MAX_PKT]; } queue[QUEUE];

/* fault simulation (debug "net lag|loss|hang|drop"): received packets held
 * back sim_lag ms; sim_loss % of sent packets thrown away */
static int sim_lag, sim_loss;
static unsigned long st_lost;
static uint32_t sim_rand = 0x2545f491;
static int q_head, q_count;
static unsigned long st_calls[16], st_sent, st_recv, st_dropped;
static DWORD next_connect;

static const uint8_t BCAST[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static const uint8_t ZERO6[6];

int net_enabled(void) { return net_on; }

static void close_conn(struct conn *c, const char *why)
{
    if (c->s == INVALID_SOCKET) return;
    gw_log("net: connection %s closed (%s)", c->known ? "to a player" : "", why);
    closesocket(c->s);
    c->s = INVALID_SOCKET;
    c->known = 0;
    c->have = 0;
}

static void send_frame(struct conn *c, const uint8_t *dest, const uint8_t *src, const uint8_t *p, int len)
{
    if (c->s == INVALID_SOCKET) return;
    uint8_t f[2 + 12 + MAX_PKT];
    if (len > MAX_PKT) len = MAX_PKT;
    f[0] = (uint8_t)(len + 12);
    f[1] = (uint8_t)((len + 12) >> 8);
    memcpy(f + 2, dest, 6);
    memcpy(f + 8, src, 6);
    memcpy(f + 14, p, (size_t)len);
    int total = len + 14, done = 0;
    DWORD until = GetTickCount() + 2000;
    while (done < total) {   /* small frames: the socket buffer nearly always takes them at once */
        int r = send(c->s, (const char *)f + done, total - done, 0);
        if (r > 0) { done += r; continue; }
        if (WSAGetLastError() != WSAEWOULDBLOCK || GetTickCount() > until) { close_conn(c, "send failed"); return; }
        Sleep(1);
    }
}

static void deliver(const uint8_t *p, int len)
{
    if (!sock_open) { st_dropped++; return; }
    if (q_count == QUEUE) { st_dropped++; return; }
    int i = (q_head + q_count++) % QUEUE;
    queue[i].len = (uint16_t)len;
    queue[i].at = GetTickCount() + (DWORD)sim_lag;
    if (logging >= 2) gw_log("net: in len %d type %u from %02x%02x", len, len > 0x2a ? p[0x2a] : 0, p[0x20], p[0x21]);
    memcpy(queue[i].data, p, (size_t)len);
    st_recv++;
}

/* A frame from connection c (host side: route it; client side: it's ours). */
static void on_frame(struct conn *c, const uint8_t *dest, const uint8_t *src, const uint8_t *p, int len)
{
    if (!is_host) { deliver(p, len); return; }
    if (!c->known || memcmp(c->node, src, 6)) {
        memcpy(c->node, src, 6);
        c->known = 1;
        gw_log("net: player node %02x%02x%02x%02x%02x%02x connected", src[0], src[1], src[2], src[3], src[4], src[5]);
    }
    if (!memcmp(dest, ZERO6, 6)) return;   /* hello */
    int bcast = !memcmp(dest, BCAST, 6);
    if (bcast || !memcmp(dest, my_node, 6)) deliver(p, len);
    for (int i = 0; i < MAX_CONN; i++) {
        struct conn *o = &conns[i];
        if (o == c || o->s == INVALID_SOCKET) continue;
        if (bcast || (o->known && !memcmp(o->node, dest, 6))) send_frame(o, dest, src, p, len);
    }
}

static void read_conn(struct conn *c)
{
    for (;;) {
        if (c->s == INVALID_SOCKET) return;
        int r = recv(c->s, (char *)c->in + c->have, (int)sizeof c->in - c->have, 0);
        if (r == 0) { close_conn(c, "closed by the other side"); return; }
        if (r < 0) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) close_conn(c, "receive failed");
            return;
        }
        c->have += r;
        for (;;) {
            if (c->have < 2) break;
            int flen = c->in[0] | c->in[1] << 8;
            if (flen < 12 || flen > 12 + MAX_PKT) { close_conn(c, "bad frame"); return; }
            if (c->have < 2 + flen) break;
            on_frame(c, c->in + 2, c->in + 8, c->in + 14, flen - 12);
            memmove(c->in, c->in + 2 + flen, (size_t)(c->have - 2 - flen));
            c->have -= 2 + flen;
        }
    }
}

static void nonblock(SOCKET s)
{
    u_long one = 1;
    ioctlsocket(s, FIONBIO, &one);
    int nd = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&nd, sizeof nd);
}

static void try_connect(void)
{
    if (conns[0].s != INVALID_SOCKET || GetTickCount() < next_connect) return;
    next_connect = GetTickCount() + 2000;
    struct addrinfo hints = {0}, *res = NULL;
    char ps[8];
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(ps, sizeof ps, "%d", port);
    if (getaddrinfo(host_name, ps, &hints, &res) || !res) { gw_log("net: unknown host %s", host_name); return; }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    nonblock(s);
    connect(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    struct timeval tv = {1, 0};
    if (select(0, NULL, &w, NULL, &tv) != 1) {
        gw_log("net: no answer from %s:%d", host_name, port);
        closesocket(s);
        return;
    }
    conns[0].s = s;
    conns[0].have = 0;
    conns[0].known = 1;
    gw_log("net: connected to %s:%d", host_name, port);
    send_frame(&conns[0], ZERO6, my_node, NULL, 0);   /* hello: the host learns our node */
}

static int started, start_failed;
static void start_tcp(void);

static void pump(void)
{
    if (!started) return;
    if (is_host) {
        for (;;) {
            SOCKET s = accept(lsock, NULL, NULL);
            if (s == INVALID_SOCKET) break;
            int i = 0;
            while (i < MAX_CONN && conns[i].s != INVALID_SOCKET) i++;
            if (i == MAX_CONN) { closesocket(s); continue; }
            nonblock(s);
            conns[i].s = s;
            conns[i].have = 0;
            conns[i].known = 0;
            gw_log("net: a player connected (connection %d)", i);
        }
    } else
        try_connect();
    for (int i = 0; i < MAX_CONN; i++) read_conn(&conns[i]);

    /* hand queued packets to free receive slots, oldest first */
    for (int slot = FIRST_RX; slot < SLOTS && q_count; slot++) {
        if (block[0x46 + slot]) continue;
        if ((int32_t)(GetTickCount() - queue[q_head].at) < 0) break;   /* simulated lag */
        memcpy(block + SLOT0 + slot * SLOT_SIZE, queue[q_head].data, queue[q_head].len);
        block[0x46 + slot] = 1;
        q_head = (q_head + 1) % QUEUE;
        q_count--;
    }
}

/* send the packet in the send buffer to one node, everyone, or the host */
static void out_packet(const uint8_t *dest)
{
    int len = block[4] | block[5] << 8;
    if (len > MAX_PKT) len = MAX_PKT;
    if (!sock_open) return;
    const uint8_t *p = block + SLOT0;
    st_sent++;
    if (sim_loss) {
        sim_rand = sim_rand * 1103515245u + 12345u;
        if ((int)((sim_rand >> 16) % 100) < sim_loss) { st_lost++; return; }
    }
    if (!is_host) { send_frame(&conns[0], dest, my_node, p, len); return; }
    int bcast = !memcmp(dest, BCAST, 6);
    for (int i = 0; i < MAX_CONN; i++) {
        struct conn *o = &conns[i];
        if (o->s == INVALID_SOCKET) continue;
        if (bcast || (o->known && !memcmp(o->node, dest, 6))) send_frame(o, dest, my_node, p, len);
    }
}

/* DPMI 0300h with BL = the block's interrupt: one driver request */
int net_driver_call(int num)
{
    if (!net_on || num != NET_INT) return 0;
    int fn = block[2] | block[3] << 8;
    st_calls[fn & 15]++;
    if (logging >= 2 && fn != 1)
        gw_log("net: out fn %d len %d type %u to %02x%02x", fn, block[4] | block[5] << 8, block[SLOT0 + 0x2a],
               block[0x16], block[0x17]);
    else if (logging && fn != 1 && st_calls[fn & 15] % 500 == 1)   /* the 1st, 501st, ..: there are many */
        gw_log("net: driver function %d len %d (call %lu)", fn, block[4] | block[5] << 8, st_calls[fn & 15]);
    switch (fn) {
    case 1: break;
    case 2: case 4: out_packet(block + 0x12); break;
    case 3: out_packet(BCAST); break;
    case 5: case 0x0b: {
        int n = block[0x0b];
        uint8_t sent[8][6];
        int ns = 0;
        for (int k = 0; k < n && k < 8; k++) {
            const uint8_t *node = block + LIST + k * 14 + 4;
            if (!memcmp(node, ZERO6, 6) || !memcmp(node, my_node, 6)) continue;
            int dup = 0;
            for (int j = 0; j < ns; j++) dup |= !memcmp(sent[j], node, 6);
            if (dup) continue;
            memcpy(sent[ns++], node, 6);
            out_packet(node);
        }
        break;
    }
    case 8: if (!started) start_tcp(); sock_open = 1; q_count = 0; memset(block + 0x46, 0, SLOTS); gw_log("net: socket open"); break;
    case 9: sock_open = 0; q_count = 0; gw_log("net: socket closed"); break;
    default: gw_log("net: unknown driver function %d", fn); break;
    }
    pump();
    return 1;
}

/* Winsock and the connection: when the Multiplay screen first opens the
 * socket, so single-player games never touch the network (no firewall
 * question). */
static void start_tcp(void)
{
    started = 1;
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd)) { gw_log("net: no Winsock"); started = 0; start_failed = 1; return; }
    if (is_host) {
        lsock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        struct sockaddr_in a = {0};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(lsock, (struct sockaddr *)&a, sizeof a) || listen(lsock, 8)) {
            gw_log("net: cannot listen on TCP port %d (error %d)", port, WSAGetLastError());
            closesocket(lsock);
            started = 0;
            start_failed = 1;
            return;
        }
        nonblock(lsock);
        gw_log("net: hosting on TCP port %d", port);
    } else
        try_connect();
}

/* The Multiplay screen's connection button (IFCCustom, data 0x858e9) steps
 * +0x3f9 through 0 network, 1 serial, 2 modem (0x63795: below 2 add one,
 * else 0) and calls SetService 0x64540. Network play is TCP only: the jge
 * at 0x63798 becomes a jmp, so the button always lands on 0, NETWORK. */
static void net_install(void)
{
    uint8_t *c = (uint8_t *)CODE(0x63798);
    if (c[0] != 0x7d || c[1] != 0x0c) { gw_log("net: code at 0x63798 differs, the connection button is unchanged"); return; }
    c[0] = 0xeb;
}

/* GWPORT_NET: "host[:PORT]" (the default) or "ADDRESS[:PORT]" to join, "off"
 * for the original modem / serial choices. Adds -i:<block> to the game's
 * command line (cmd, size cmdsize): network mode, service IPX - the
 * Multiplay screen then offers NETWORK, which runs over TCP here. */
void net_init(char *cmd, size_t cmdsize)
{
    const char *e = getenv("GWPORT_NET");
    for (int i = 0; i < MAX_CONN; i++) conns[i].s = INVALID_SOCKET;
    if (e && (!strcmp(e, "0") || !_stricmp(e, "off"))) return;
    logging = getenv("GWPORT_NETLOG") ? atoi(getenv("GWPORT_NETLOG")) : 0;   /* 1 calls, 2 every packet */
    snprintf(host_name, sizeof host_name, "%s", e && *e ? e : "host");
    char *colon = strrchr(host_name, ':');
    if (colon) { port = atoi(colon + 1); *colon = 0; }
    if (port <= 0 || port > 65535) port = NET_PORT;
    is_host = !_stricmp(host_name, "host") || !host_name[0];

    /* our node: random enough to be unique among a few players */
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    uint32_t x = (uint32_t)t.QuadPart ^ GetCurrentProcessId() * 2654435761u;
    my_node[0] = 0x02;   /* a locally administered address */
    for (int i = 1; i < 6; i++) { x = x * 1103515245u + 12345u; my_node[i] = (uint8_t)(x >> 16); }
    memset(block, 0, sizeof block);
    block[0] = NET_INT;
    memcpy(block + 0x2e, my_node, 6);   /* network +0x2a stays 0 */
    net_on = 1;

    char arg[32];
    snprintf(arg, sizeof arg, " -i:%u", (unsigned)(uintptr_t)block);
    strncat(cmd, arg, cmdsize - strlen(cmd) - 1);
    gw_log("net: %s port %d, node %02x%02x%02x%02x%02x%02x, driver block at %08x", is_host ? "host" : host_name, port,
           my_node[0], my_node[1], my_node[2], my_node[3], my_node[4], my_node[5], (unsigned)(uintptr_t)block);
    net_install();
}

/* Game speed in a network game follows the host. Each game paces itself
 * (lbFrameRateLimit, and the game loop's own throttle 0x827b6 aiming at
 * data 0x174a3) and every turn waits for the other players' packets, so
 * the slowest game would set the pace. While a network game runs
 * (block +0x0a = 2) and we are not its host (+0x0d), our pacing is off:
 * we take each turn as soon as the host's packets come. Called every frame. */
#define GAME_TARGET_TPS 0x174a3
static int speed_locked;
static unsigned saved_limit;
static uint8_t saved_target;
int net_speed_locked(void) { return speed_locked; }
void net_frame(void)
{
    if (!net_on) return;
    int client = block[0x0a] == 2 && D8(0xa24bf) != block[0x0d];
    if (client && !speed_locked) {
        saved_limit = lbFrameRateLimit;
        saved_target = D8(GAME_TARGET_TPS);
        speed_locked = 1;
        gw_log("net: network game as player %u: game speed follows the host", D8(0xa24bf));
    } else if (!client && speed_locked) {
        lbFrameRateLimit = saved_limit;
        D8(GAME_TARGET_TPS) = saved_target;
        speed_locked = 0;
        gw_log("net: game speed back to %u", saved_limit);
    }
    /* sync check: the game's random seed (0x1747e) and draw count (0x17476)
     * at every 250th turn; the same turn must show the same numbers in
     * every game of the session */
    static uint32_t last_turn;
    uint32_t turn = D32(0x17472);
    if (block[0x0a] == 2 && turn != last_turn && turn % 250 == 0)
        gw_log("net: sync turn %lu seed %04x draws %lu", (unsigned long)turn, D16(0x1747e), (unsigned long)D32(0x17476));
    last_turn = turn;
    if (speed_locked) {
        lbFrameRateLimit = 0;
        D8(GAME_TARGET_TPS) = 250;
    }
}

/* the debug command "net" */
void net_status(void (*out)(const char *fmt, ...))
{
    if (!net_on) { out("net: off (GWPORT_NET=off: the original modem / serial choices)"); return; }
    int nconn = 0, slots = 0;
    for (int i = 0; i < MAX_CONN; i++) nconn += conns[i].s != INVALID_SOCKET;
    for (int i = FIRST_RX; i < SLOTS; i++) slots += block[0x46 + i] != 0;
    out("net: %s port %d, node %02x%02x%02x%02x%02x%02x, %d connection(s), socket %s",
        is_host ? "host" : host_name, port, my_node[0], my_node[1], my_node[2], my_node[3], my_node[4], my_node[5],
        nconn, sock_open ? "open" : "closed");
    if (!started) out(start_failed ? "net: TCP did not start (see the log)" : "net: TCP starts when the Multiplay screen opens");
    out("net: calls poll %lu send %lu bcast %lu list %lu open %lu close %lu; packets out %lu in %lu dropped %lu; queued %d, full slots %d",
        st_calls[1], st_calls[2] + st_calls[4], st_calls[3], st_calls[5] + st_calls[11], st_calls[8], st_calls[9],
        st_sent, st_recv, st_dropped, q_count, slots);
    if (sim_lag || sim_loss || st_lost) out("net: simulated lag %d ms, loss %d%% (%lu lost)", sim_lag, sim_loss, st_lost);
    out("net: game: service type %u, network mode %s, session active %u (2 = playing), players %u, me %u, host %u, turn %lu",
        D16(0x9f65a), D8(0x17660) & 4 ? "on" : "off", block[0x0a], D8(0xa25a1), D8(0xa24bf), block[0x0d],
        (unsigned long)D32(0x17472));
    static uint32_t t_turn;
    static DWORD t_ms;
    DWORD now = GetTickCount();
    uint32_t turn = D32(0x17472);
    unsigned tps = t_ms && now > t_ms && turn >= t_turn ? (unsigned)((turn - t_turn) * 1000ull / (now - t_ms)) : 0;
    out("net: pacing: %u turns a second since the last net, frame limit %u, game target %u%s", tps, lbFrameRateLimit,
        D8(GAME_TARGET_TPS), speed_locked ? " (following the host)" : "");
    t_turn = turn;
    t_ms = now;
    for (int i = 0; i < 8; i++) {
        const uint8_t *pl = (const uint8_t *)(uintptr_t)(g_data_base + 0xa24c1 + i * 0x1c);
        if (pl[0x1a]) out("net: player %d node %02x%02x%02x%02x%02x%02x name %.16s", i,
                          pl[4], pl[5], pl[6], pl[7], pl[8], pl[9], (const char *)pl + 0x0a);
    }
}

void net_log(int on) { logging = on; }

/* debug: net lag MS | loss PCT | hang MS | drop */
void net_sim(const char *what, int v, void (*out)(const char *fmt, ...))
{
    if (!_stricmp(what, "lag")) {
        sim_lag = v < 0 ? 0 : v;
        out("net: received packets held back %d ms", sim_lag);
    } else if (!_stricmp(what, "loss")) {
        sim_loss = v < 0 ? 0 : v > 100 ? 100 : v;
        out("net: %d%% of sent packets lost", sim_loss);
    } else if (!_stricmp(what, "hang")) {
        out("net: the game hangs for %d ms", v);
        Sleep((DWORD)(v < 0 ? 0 : v > 60000 ? 60000 : v));
        out("net: hang over");
    } else if (!_stricmp(what, "drop")) {
        int n = 0;
        for (int i = 0; i < MAX_CONN; i++)
            if (conns[i].s != INVALID_SOCKET) { close_conn(&conns[i], "dropped (debug)"); n++; }
        next_connect = GetTickCount() + 5000;   /* a client tries again after 5 s */
        out("net: %d connection(s) dropped", n);
    } else
        out("net lag MS | loss PCT | hang MS | drop");
}
