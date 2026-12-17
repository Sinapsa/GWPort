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
#include "hook.h"
#include "launcher.h"

void upnp_forward(int port);
int upnp_state(void);
const char *upnp_public_ip(void);
#include <SDL3/SDL.h>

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

/* net.c's log lines carry the ms since the start (timelines of faults) */
static DWORD t_start;
static DWORD last_frame, stall_logged;   /* the game's last frame; a stall in the library's wait */
#define NLOG(fmt, ...) gw_log("net: [%lu] " fmt, GetTickCount() - t_start, ##__VA_ARGS__)

static uint8_t block[BLOCK_SIZE] __attribute__((aligned(16)));

static int net_on, is_host, port = NET_PORT, sock_open, logging;
static char host_name[128];
/* what the player asked for (GWPORT_NET, then the Multiplay screen's
 * address field); is_host / host_name / port are what runs (a host whose
 * port is taken joins 127.0.0.1 instead) */
static int env_host = 1, env_port = NET_PORT, forced_host;
static char env_addr[128];
static int want_host = -1, want_port;
static char want_addr[128];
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
static DWORD sim_cut_until;   /* "net cut MS": nothing in or out until then (TCP stays up) */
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
    NLOG("connection %s closed (%s)", c->known ? "to a player" : "", why);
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

/* when each node was last heard from (the packet's own sender, +0x1c) */
#define HEARD 16
static struct { uint8_t node[6]; DWORD at; } heard[HEARD];
static void note_heard(const uint8_t *node)
{
    int free_i = -1, old_i = 0;
    for (int i = 0; i < HEARD; i++) {
        if (!memcmp(heard[i].node, node, 6)) { heard[i].at = GetTickCount(); return; }
        if (!heard[i].at && free_i < 0) free_i = i;
        if (heard[i].at < heard[old_i].at) old_i = i;
    }
    int i = free_i >= 0 ? free_i : old_i;
    memcpy(heard[i].node, node, 6);
    heard[i].at = GetTickCount();
}
static DWORD heard_ago(const uint8_t *node)
{
    for (int i = 0; i < HEARD; i++)
        if (!memcmp(heard[i].node, node, 6)) return GetTickCount() - heard[i].at;
    return 0xffffffffu;
}

static unsigned long sessions_heard;
unsigned long net_sessions_heard(void) { return sessions_heard; }

static void deliver(const uint8_t *p, int len)
{
    if (!sock_open) { st_dropped++; return; }
    if (sim_cut_until && (int32_t)(GetTickCount() - sim_cut_until) < 0) { st_lost++; return; }
    if (q_count == QUEUE) { st_dropped++; return; }
    if (len >= 0x22) note_heard(p + 0x1c);
    if (len > 0x2a && p[0x2a] == 1) sessions_heard++;   /* a host's session announcement */
    int i = (q_head + q_count++) % QUEUE;
    queue[i].len = (uint16_t)len;
    queue[i].at = GetTickCount() + (DWORD)sim_lag;
    if (logging >= 2) NLOG("in len %d type %u from %02x%02x", len, len > 0x2a ? p[0x2a] : 0, p[0x20], p[0x21]);
    memcpy(queue[i].data, p, (size_t)len);
    st_recv++;
}

/* The port's own settings that change the game, from the host to each player
 * that connects (a frame "to the host only" address, which the game never
 * sends to players): "GWPS", then the pathfinding mode (ER pathfind.cpp). */
extern int pathfind_mode;
static void send_port_settings(struct conn *c)
{
    const uint8_t ps[5] = {'G', 'W', 'P', 'S', (uint8_t)pathfind_mode};
    send_frame(c, ZERO6, my_node, ps, sizeof ps);
}

/* A frame from connection c (host side: route it; client side: it's ours). */
static void on_frame(struct conn *c, const uint8_t *dest, const uint8_t *src, const uint8_t *p, int len)
{
    if (!is_host) {
        if (!memcmp(dest, ZERO6, 6) && len >= 5 && !memcmp(p, "GWPS", 4)) {
            if (pathfind_mode != p[4]) NLOG("pathfinding: the host's %s", p[4] ? "A*" : "v1.1");
            pathfind_mode = p[4];
            return;
        }
        deliver(p, len);
        return;
    }
    if (!c->known || memcmp(c->node, src, 6)) {
        memcpy(c->node, src, 6);
        c->known = 1;
        NLOG("player node %02x%02x%02x%02x%02x%02x connected", src[0], src[1], src[2], src[3], src[4], src[5]);
        send_port_settings(c);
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

/* client: connect without blocking the game (an address that does not
 * answer would freeze the menu): a pending socket, checked on every call,
 * given up after 3 s and tried again 2 s later */
static SOCKET pend = INVALID_SOCKET;
static DWORD pend_until;
static int no_answer_logged;
static void try_connect(void)
{
    if (conns[0].s != INVALID_SOCKET) return;
    if (pend == INVALID_SOCKET) {
        if (GetTickCount() < next_connect) return;
        next_connect = GetTickCount() + 5000;
        struct addrinfo hints = {0}, *res = NULL;
        char ps[8];
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        snprintf(ps, sizeof ps, "%d", port);
        if (getaddrinfo(host_name, ps, &hints, &res) || !res) { NLOG("unknown host %s", host_name); return; }
        pend = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        nonblock(pend);
        connect(pend, res->ai_addr, (int)res->ai_addrlen);
        freeaddrinfo(res);
        pend_until = GetTickCount() + 3000;
    }
    fd_set w, x;
    FD_ZERO(&w);
    FD_ZERO(&x);
    FD_SET(pend, &w);
    FD_SET(pend, &x);
    struct timeval tv = {0, 0};
    int r = select(0, NULL, &w, &x, &tv);
    int err = 0, el = sizeof err;
    if (r > 0 && FD_ISSET(pend, &w)) getsockopt(pend, SOL_SOCKET, SO_ERROR, (char *)&err, &el);
    if (r > 0 && FD_ISSET(pend, &w) && !err) {
        conns[0].s = pend;
        pend = INVALID_SOCKET;
        conns[0].have = 0;
        conns[0].known = 1;
        no_answer_logged = 0;
        NLOG("connected to %s:%d", host_name, port);
        send_frame(&conns[0], ZERO6, my_node, NULL, 0);   /* hello: the host learns our node */
        return;
    }
    if (r > 0 || (int32_t)(GetTickCount() - pend_until) >= 0) {
        if (!no_answer_logged++) NLOG("no answer from %s:%d (trying again every 5 s)", host_name, port);
        closesocket(pend);
        pend = INVALID_SOCKET;
    }
}

static int started, start_failed;
static void start_tcp(void);
static void apply_address(void);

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
            NLOG("a player connected (connection %d)", i);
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
    if (len > 0x2a && p[0x2a] == 1 && !is_host && !forced_host) {   /* NEW: we announce a session, so we host */
        forced_host = 1;
        NLOG("NEW: hosting");
        apply_address();
        if (!is_host) return;
    }
    st_sent++;
    if (sim_cut_until && (int32_t)(GetTickCount() - sim_cut_until) < 0) { st_lost++; return; }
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

/* A player stops answering in a running game. The library waits inside
 * the turn's exchange (0xadf8c) until its timeout (data 0xabb0, clock()
 * centiseconds: 3000 for the host, 5000 for a player who joined), then
 * drops whoever is missing; the game then sees their old packets, finds
 * the checksums differ and resyncs every turn (about 1.4 s each, towards
 * a player who is gone) - the game crawls on and the window shows nothing
 * during the wait. Instead: no timeout while a game runs (the game stays
 * paused, the player can come back), and after WAIT_SHOW ms of waiting
 * this screen: the last picture with "waiting for NAME". Esc ends the
 * wait: the library's timeout is set to 0, so it drops the missing
 * players now, and each gets a PA_QUIT (action 1) in his turn record after
 * the exchange (net_exchange_turn), so the game takes them out as if they
 * had quit - no resync. The Esc also reaches the game: its Options screen
 * opens, with Quit. */
#define NET_TIMEOUT  0xabb0   /* the library's wait for missing players, centiseconds */
#define PLAYERS_NET  0xa24c1  /* the library's players: 8 x 0x1c (node +4, name +0x0a, used +0x1a) */
#define WAIT_SHOW    1500
#define TURN_RECORDS 0x179c0  /* the turn's packet per player, 13 bytes; +0x0a action, +0x0b checksum */
static int giving_up, wait_drawing;
static uint8_t quit_mask;     /* players to take out after the exchange */
static char wait_text[160];

static void wait_screen(void)
{
    static DWORD next_draw;
    DWORD w = GetTickCount() - last_frame;
    if (w < WAIT_SHOW || giving_up || (int32_t)(GetTickCount() - next_draw) < 0) return;
    next_draw = GetTickCount() + 50;
    char names[96] = "";
    uint8_t missing = 0;
    for (int i = 0; i < 8; i++) {
        const uint8_t *pl = (const uint8_t *)(uintptr_t)(g_data_base + PLAYERS_NET + i * 0x1c);
        if (!pl[0x1a] || i == D8(0xa24bf)) continue;
        if (heard_ago(pl + 4) < 1000) continue;
        missing |= (uint8_t)(1 << i);
        size_t l = strlen(names);
        snprintf(names + l, sizeof names - l, "%s%.16s", l ? ", " : "", (const char *)pl + 0x0a);
    }
    snprintf(wait_text, sizeof wait_text, "Waiting for %s: %lu s  -  Esc: go on without them",
             names[0] ? names : "the other players", (unsigned long)(w / 1000));
    lbScreenView.overlay = wait_text;
    wait_drawing = 1;   /* net_frame: this picture is not a game frame */
    LbScreenPresent();
    LbWindowsControl();
    wait_drawing = 0;
    const bool *ks = SDL_GetKeyboardState(NULL);
    if ((ks && ks[SDL_SCANCODE_ESCAPE]) || D8(0x9caf1)) {   /* the key, or the game's lbKeyOn[Esc] (key scripts) */
        giving_up = 1;
        quit_mask = missing;
        D32(NET_TIMEOUT) = 0;   /* the library drops the missing players at its next check */
        NLOG("waiting %lu ms: Esc, players %02x taken out", (unsigned long)w, missing);
    }
}

/* The turn's exchange (0x82b90, wc; returns al): after it, the PA_QUIT for
 * the players Esc gave up on. Each record is a copy of ours (so the
 * checksums agree) with action 1. */
static void *orig_exchange_turn;
uint32_t net_exchange_turn(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t net_exchange_turn(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint32_t r = wc_call(orig_exchange_turn, a, d, b, c);
    if (quit_mask) {
        int me = D8(0x17431);
        const uint8_t *mine = (const uint8_t *)(uintptr_t)(g_data_base + TURN_RECORDS + me * 13);
        for (int i = 0; i < 4; i++) {
            if (!(quit_mask & (1 << i)) || i == me) continue;
            uint8_t *rec = (uint8_t *)(uintptr_t)(g_data_base + TURN_RECORDS + i * 13);
            memcpy(rec, mine, 13);
            rec[0x0a] = 1;   /* PA_QUIT */
            NLOG("player %d taken out (PA_QUIT) at turn %lu", i, (unsigned long)D32(0x17472));
        }
        quit_mask = 0;
        giving_up = 0;
    }
    return r;
}

/* The text width (0x5ef70, wc: eax = font, edx = string). A network game's
 * win (0x4e130, 0x4e749) sets the level-won flag 0x17464 bit 0x40 without
 * the banner setup (0x14890), and the game screen measures the banner text,
 * a NULL: DOS/4GW reads address 0 harmlessly, here it faults. NULL = "". */
static void *orig_text_width;
uint32_t net_text_width(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t net_text_width(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (!d) return 0;
    return wc_call(orig_text_width, a, d, b, c);
}

/* DPMI 0300h with BL = the block's interrupt: one driver request */
int net_driver_call(int num)
{
    if (!net_on || num != NET_INT) return 0;
    int fn = block[2] | block[3] << 8;
    st_calls[fn & 15]++;
    if (logging >= 2 && fn != 1)
        NLOG("out fn %d len %d type %u to %02x%02x", fn, block[4] | block[5] << 8, block[SLOT0 + 0x2a],
               block[0x16], block[0x17]);
    else if (logging && fn != 1 && st_calls[fn & 15] % 500 == 1)   /* the 1st, 501st, ..: there are many */
        NLOG("driver function %d len %d (call %lu)", fn, block[4] | block[5] << 8, st_calls[fn & 15]);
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
    case 8: apply_address(); if (!started) start_tcp(); sock_open = 1; q_count = 0; memset(block + 0x46, 0, SLOTS); NLOG("socket open"); break;
    case 9: sock_open = 0; q_count = 0; forced_host = 0; NLOG("socket closed"); break;
    default: NLOG("unknown driver function %d", fn); break;
    }
    pump();
    if (fn == 1 && block[0x0a] == 2 && last_frame) wait_screen();
    if (block[0x0a] == 2 && last_frame) {   /* the turn is waiting in the library: how long */
        DWORD w = GetTickCount() - last_frame;
        if (w >= stall_logged + 1000) {   /* once a second */
            stall_logged = w;
            NLOG("no frame for %lu ms (turn %lu, players %u)", w, (unsigned long)D32(0x17472), D8(0xa25a1));
        }
    }
    return 1;
}

/* The Multiplay screen (IFCCustom; its this is data 0x84ae4). On NETWORK
 * the modem's two empty boxes are the address and the port:
 *  - the address: the phone number field (+0x3ff, 32 characters; hotspot
 *    id 0x23 at data 0x70d0, bit 0 = off, which SetService 0x64540 sets for
 *    NETWORK), edited by the game's own text edit;
 *  - the port: the baud box (hotspot id 0x20 at data 0x7058); its entry in
 *    Update's jump table (code 0x62d40) goes to a stub that only flags the
 *    click, and the draw starts the same text edit on port_buf.
 * A click erases the field; Enter (or a click elsewhere) keeps what was
 * typed, an empty or invalid entry (port 1..65535) brings the old value
 * back, Esc too. "ADDRESS:PORT" in the address sets both. Both are saved
 * in gwport.ini (net_address, net_port; launcher.c) and shown again on the
 * next start. An address = join it; none = host. NEW always hosts. */
#define IFC_MULTIPLAY 0x858e9
#define MP_KIND       0x3f9
#define MP_FIELD      0x3ff
#define HOT_PORT      0x7058
#define HOT_PHONE     0x70d0
#define HOT_QUIT      0x6f90   /* QUIT, id 0x19: the LOCAL / INTERNET switch */
#define EDIT_STATE    0x84800   /* the text edit: +0 buffer, +5 size, +6 1 editing, 2 Enter, 3 Esc */
#define EDITING       0x84806
static DWORD mp_drawn_at;   /* the screen's last draw (net_paste: it is up) */
static uint8_t *mp_obj;     /* the screen's this (its draw's eax) */
static char cfg_addr[64];   /* what the fields hold (gwport.ini) */
static int cfg_port = NET_PORT;
static char port_buf[8];    /* the port while it is typed */
static volatile uint8_t port_clicked;   /* set by the jump table stubs */
static volatile uint8_t mode_clicked;
static int mode_queued;   /* a switch click waiting for the 1.5 s / the router */
static int cfg_internet = 0;   /* (LOCAL by default) the LOCAL / INTERNET button (QUIT's place): UPnP on the host's router */
void launcher_save_net(const char *address, int port, int internet);

static void stop_tcp(void)
{
    if (lsock != INVALID_SOCKET) { closesocket(lsock); lsock = INVALID_SOCKET; upnp_forward(0); }
    for (int i = 0; i < MAX_CONN; i++) close_conn(&conns[i], "the address changed");
    if (pend != INVALID_SOCKET) { closesocket(pend); pend = INVALID_SOCKET; }
    no_answer_logged = 0;
    q_count = 0;
    started = 0;
}

/* (re)connect if the address or port changed; never in a running game */
static void apply_address(void)
{
    if (!net_on || block[0x0a] == 2) return;
    int h = forced_host || !cfg_addr[0], pt = cfg_port;
    if (h == want_host && pt == want_port && (h || !_stricmp(cfg_addr, want_addr))) return;
    want_host = h;
    want_port = pt;
    snprintf(want_addr, sizeof want_addr, "%s", h ? "" : cfg_addr);
    if (h) NLOG("address: host on TCP port %d", pt);
    else NLOG("address: join %s port %d", cfg_addr, pt);
    int was = started;
    stop_tcp();
    is_host = h;
    port = pt;
    snprintf(host_name, sizeof host_name, "%s", h ? "host" : cfg_addr);
    next_connect = 0;
    if (was || sock_open) start_tcp();
}

static int parse_port(const char *t)
{
    if (!*t) return 0;
    for (const char *q = t; *q; q++) if (*q < '0' || *q > '9') return 0;
    long v = strtol(t, NULL, 10);
    return v >= 1 && v <= 65535 ? (int)v : 0;
}

/* an IPv4 address: four numbers 0..255 with dots, nothing else */
static int valid_ip(const char *t)
{
    int parts = 0;
    while (parts < 4) {
        if (*t < '0' || *t > '9') return 0;
        int v = 0, digits = 0;
        while (*t >= '0' && *t <= '9') { v = v * 10 + (*t++ - '0'); if (++digits > 3) return 0; }
        if (v > 255) return 0;
        parts++;
        if (parts < 4 && *t++ != '.') return 0;
    }
    return *t == 0;
}

static void save_fields(void)
{
    if (getenv("GWPORT_NET") && *getenv("GWPORT_NET")) return;   /* tests: their own address, not the player's */
    launcher_save_net(cfg_addr, cfg_port, cfg_internet);
}

/* an edit of the address (field) or the port (port_buf) ended */
static void field_done(char *buf, int esc)
{
    char *field = (char *)mp_obj + MP_FIELD;
    if (buf == port_buf) {
        int v = esc ? 0 : parse_port(port_buf);
        if (v && v != cfg_port) { cfg_port = v; NLOG("port field: %d", v); save_fields(); }
        else if (!v) NLOG("port field: \"%s\" is no port, %d stays", port_buf, cfg_port);
        return;
    }
    if (buf != field) return;
    char a[64];
    const char *f = field;
    while (*f == ' ') f++;
    snprintf(a, sizeof a, "%s", f);
    for (char *q = a + strlen(a); q > a && q[-1] == ' '; ) *--q = 0;
    char *c = strrchr(a, ':');
    int v = 0;
    if (c) {   /* ADDRESS:PORT */
        v = parse_port(c + 1);
        *c = 0;
    }
    if (esc || !a[0] || !valid_ip(a) || (c && !v)) {
        NLOG("address field: \"%s%s%s\" is no IP address%s, %s stays", a, c ? ":" : "", c ? c + 1 : "",
             c && !v ? " and port" : "", cfg_addr[0] ? cfg_addr : "(none: host)");
    } else {
        if (v) cfg_port = v;
        snprintf(cfg_addr, sizeof cfg_addr, "%s", a);
        NLOG("address field: %s port %d", cfg_addr, cfg_port);
    }
    snprintf(field, 32, "%.31s", cfg_addr);
    save_fields();
}

/* Update's jump table (code 0x62d40, by id - 0xa; the entries are
 * absolute): an entry goes to a stub that only sets a flag and goes on at
 * 0x63912 (the end of the dispatch); the draw acts on the flag. Id 0x20 the
 * baud box (was 0x638ad, the baud cycle) = the port field; id 0x19 QUIT
 * (was 0x6351e: hang up / leave; the X below leaves too) = LOCAL / INTERNET. */
static uint8_t *stubs;
static void click_stub(int id, uint32_t was, volatile uint8_t *flag, const char *what)
{
    uint32_t *jt = (uint32_t *)CODE(0x62d40);
    int i = id - 0x0a;
    if (jt[i] != (uint32_t)(uintptr_t)CODE(was)) { NLOG("Multiplay jump table differs, %s stays as it is", what); return; }
    if (!stubs) stubs = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stubs) return;
    static int used;
    uint8_t *p = stubs + used, *start = p;
    uint32_t f = (uint32_t)(uintptr_t)flag, back = (uint32_t)(uintptr_t)CODE(0x63912);
    *p++ = 0xc6; *p++ = 0x05; memcpy(p, &f, 4); p += 4; *p++ = 1;   /* movb $1, flag */
    *p++ = 0x68; memcpy(p, &back, 4); p += 4; *p++ = 0xc3;          /* push back; ret */
    used += 16;
    jt[i] = (uint32_t)(uintptr_t)start;
}
static void port_click_install(void)
{
    click_stub(0x20, 0x638ad, &port_clicked, "the port box");
    click_stub(0x19, 0x6351e, &mode_clicked, "QUIT");
}

/* the Multiplay screen's draw (0x639e0, wc, eax = this): on NETWORK the
 * address, the port and the state in the modem's boxes */
static void *orig_mp_draw;
#define FONT 0x86bd8
static void mp_text(const char *t, int cx, int y)
{
    uint32_t w = GAME_CALL(0x5ef70, g_data_base + FONT, (uint32_t)(uintptr_t)t, 0, 0);
    GAME_CALL(0x5f120, g_data_base + FONT, (uint32_t)(cx - (int)w / 2) & 0xffff, (uint32_t)y, (uint32_t)(uintptr_t)t);
}
uint32_t wc_call5(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx, uint32_t s1);
uint32_t net_mp_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t net_mp_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint8_t *mp = (uint8_t *)(uintptr_t)a;
    if (mp != mp_obj) NLOG("Multiplay screen at %08x (data 0x858e9 = %08x)", a, (unsigned)(g_data_base + IFC_MULTIPLAY));
    mp_obj = mp;
    int network = mp[MP_KIND] == 0;
    char *field = (char *)mp + MP_FIELD;
    static int prev_state;
    static char *prev_buf;
    if (network) {
        D8(HOT_PHONE) &= (uint8_t)~1;   /* both boxes take clicks */
        D8(HOT_PORT) &= (uint8_t)~1;
        D8(HOT_QUIT) &= (uint8_t)~1;   /* off until a session exists: it was the hang up */
        if (GetTickCount() - mp_drawn_at > 1000) prev_state = 0;   /* just opened */
        int st = D8(EDITING);
        char *buf = (char *)(uintptr_t)D32(EDIT_STATE);
        /* no spamming: 1.5 s between switches, none while the router is
         * asked; a click in that time is queued (the label shows it at
         * once) and done when allowed, any more are dropped */
        static DWORD mode_at;
        int busy = GetTickCount() - mode_at < 1500 || upnp_state() == 1;
        if (mode_clicked && busy) {
            mode_clicked = 0;
            if (!mode_queued) { mode_queued = 1; NLOG("LOCAL / INTERNET: click queued (%s)", upnp_state() == 1 ? "the router is being asked" : "too soon"); }
            else NLOG("LOCAL / INTERNET: click dropped (one is queued)");
        }
        if (!busy && mode_queued) { mode_queued = 0; mode_clicked = 1; }
        if (mode_clicked) {
            mode_clicked = 0;
            mode_at = GetTickCount();
            cfg_internet = !cfg_internet;
            NLOG("%s: UPnP %s", cfg_internet ? "INTERNET" : "LOCAL", cfg_internet ? "on" : "off");
            if (is_host && lsock != INVALID_SOCKET) upnp_forward(cfg_internet ? port : 0);
            save_fields();
        }
        if (port_clicked) {
            port_clicked = 0;
            if (st != 1) {   /* start typing the port */
                port_buf[0] = 0;
                wc_call5(CODE(0x5530), g_data_base + EDIT_STATE, (uint32_t)(uintptr_t)port_buf, 6, 0, 0);
                st = 1;
                buf = port_buf;
            }
        }
        if (st == 1 && prev_state != 1 && buf == field) field[0] = 0;   /* a click erases the address */
        if (prev_state == 1 && st != 1) field_done(prev_buf, st == 3);
        prev_state = st;
        prev_buf = buf;
        /* not typed in: the field shows the saved address (the game loads
         * NNAME.INI's old phone number into it after the screen opens) */
        if (!(st == 1 && buf == field)) snprintf(field, 32, "%.31s", cfg_addr);
        if (st != 1) apply_address();
    }
    mp_drawn_at = GetTickCount();
    /* QUIT's label (text 280, pointer 0x150cc) is the switch's while the screen draws */
    uint32_t quit_text = D32(0x150cc);
    static const char t_internet[] = "INTERNET", t_local[] = "LOCAL";
    if (network) D32(0x150cc) = (uint32_t)(uintptr_t)(cfg_internet != mode_queued ? t_internet : t_local);   /* a queued click shows */
    uint32_t r = wc_call(orig_mp_draw, a, d, b, c);
    D32(0x150cc) = quit_text;
    if (network) {
        static char st[40], pt[24];
        int typing_port = D8(EDITING) == 1 && (char *)(uintptr_t)D32(EDIT_STATE) == port_buf;
        if (typing_port) snprintf(pt, sizeof pt, "%s%s", port_buf, (GetTickCount() / 300) & 1 ? "_" : " ");
        else snprintf(pt, sizeof pt, "PORT  %d", cfg_port);
        /* hosting: the UPnP state; the router's internet address once the port is open */
        static const char *const ust[] = {"HOSTING", "OPENING PORT", "", "NO UPNP", "NO UPNP", "CGNAT"};
        int u = upnp_state();
        const char *hs = lsock == INVALID_SOCKET ? "HOST" : u == 2 ? (upnp_public_ip()[0] ? upnp_public_ip() : "PORT OPEN") : ust[u >= 0 && u <= 5 ? u : 0];
        snprintf(st, sizeof st, "%s", is_host ? hs
                                    : conns[0].s != INVALID_SOCKET ? "CONNECTED" : no_answer_logged ? "NO ANSWER" : "CONNECTING");
        mp_text(st, 0x13d, 0x92);
        mp_text(pt, 0xcd, 0xb4);
        if (D8(EDITING) == 1 && (char *)(uintptr_t)D32(EDIT_STATE) == field) {
            /* typing the address, as the modem's number (0x640ff): clipped to its box */
            GAME_CALL(0x5ee60, 0x111, 0xb4, 0x5a, 0xb);
            GAME_CALL(0x5f100, g_data_base + FONT, 0x2d, 0, (uint32_t)(uintptr_t)field);
            GAME_CALL(0x5ee60, 0, 0, D32(0x9ca78), D32(0x9ca7c));
        } else {
            static char ip[48];
            snprintf(ip, sizeof ip, "IP %.31s", cfg_addr);
            mp_text(ip, 0x111 + 0x2d, 0xb4);   /* the box's middle */
        }
    }
    return r;
}

/* Ctrl+V / Shift+Insert (hotkeys.c's key hook, before the game sees the
 * key): the clipboard into the field being typed (the text edit only
 * appends): the address without spaces, the port digits only, the name as
 * it is. With no edit on, it replaces the address. Returns 1 when the key
 * is taken. */
int net_paste(int act)
{
    if (!net_on || !mp_obj || GetTickCount() - mp_drawn_at > 300 || mp_obj[MP_KIND]) return 0;
    char *field = (char *)mp_obj + MP_FIELD;
    int editing = D8(EDITING) == 1;
    char *buf = editing ? (char *)(uintptr_t)D32(EDIT_STATE) : field;
    int size = editing ? D8(EDIT_STATE + 5) : 32;
    if (!act) return 1;
    char *clip = SDL_GetClipboardText();
    if (!clip) return 1;
    size_t n = editing ? strlen(buf) : 0;
    for (const char *c = clip; *c && n + 1 < (size_t)size; c++) {
        if ((unsigned char)*c < 32 || (unsigned char)*c > 126) continue;   /* line ends, tabs, non-ASCII */
        if (buf == field && *c == ' ') continue;
        if (buf == port_buf && (*c < '0' || *c > '9')) continue;
        buf[n++] = *c;
    }
    buf[n] = 0;
    SDL_free(clip);
    NLOG("pasted: %s", buf);
    if (!editing) field_done(field, 0);
    return 1;
}

/* Winsock and the connection: when the Multiplay screen first opens the
 * socket, so single-player games never touch the network (no firewall
 * question). */
static void start_tcp(void)
{
    static int wsa;
    started = 1;
    WSADATA wd;
    if (!wsa && WSAStartup(MAKEWORD(2, 2), &wd)) { NLOG("no Winsock"); started = 0; start_failed = 1; return; }
    wsa = 1;
    if (is_host) {
        lsock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        struct sockaddr_in a = {0};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(lsock, (struct sockaddr *)&a, sizeof a) || listen(lsock, 8)) {
            NLOG("cannot listen on TCP port %d (error %d): joining a host on this PC instead", port, WSAGetLastError());
            closesocket(lsock);
            lsock = INVALID_SOCKET;
            is_host = 0;   /* two games on one PC: the second joins the first */
            snprintf(host_name, sizeof host_name, "127.0.0.1");
            next_connect = 0;
            try_connect();
            return;
        }
        nonblock(lsock);
        NLOG("hosting on TCP port %d", port);
        if (cfg_internet) upnp_forward(port);   /* the router forwards the port (upnp.c) */
    } else
        try_connect();
}

/* The Multiplay screen's connection button (IFCCustom, data 0x858e9) steps
 * +0x3f9 through 0 network, 1 serial, 2 modem (0x63795: below 2 add one,
 * else 0) and calls SetService 0x64540. Network play is TCP only: the jge
 * at 0x63798 becomes a jmp, so the button always lands on 0, NETWORK. */
static void net_install(void)
{
    extern char wct_net_exchange_turn[];
    static const uint8_t ex[] = {0x53, 0x51, 0x52, 0x83, 0xec, 0x08};   /* push ebx, ecx, edx; sub $8, esp */
    orig_exchange_turn = hook_wrap(0x82b90, wct_net_exchange_turn, sizeof ex, ex, sizeof ex);
    extern char wct_net_text_width[];
    static const uint8_t tw[] = {0x53, 0x51, 0x56, 0x57, 0x55};          /* push ebx, ecx, esi, edi, ebp */
    orig_text_width = hook_wrap(0x5ef70, wct_net_text_width, sizeof tw, tw, sizeof tw);
    extern char wct_net_mp_draw[];
    static const uint8_t md[] = {0x53, 0x51, 0x52, 0x56, 0x57};          /* push ebx, ecx, edx, esi, edi */
    orig_mp_draw = hook_wrap(0x639e0, wct_net_mp_draw, sizeof md, md, sizeof md);
    port_click_install();
    uint8_t *c = (uint8_t *)CODE(0x63798);
    if (c[0] != 0x7d || c[1] != 0x0c) { NLOG("code at 0x63798 differs, the connection button is unchanged"); return; }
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
    t_start = GetTickCount();
    logging = getenv("GWPORT_NETLOG") ? atoi(getenv("GWPORT_NETLOG")) : 0;   /* 1 calls, 2 every packet */
    snprintf(host_name, sizeof host_name, "%s", e && *e ? e : "host");
    char *colon = strrchr(host_name, ':');
    if (colon) { port = atoi(colon + 1); *colon = 0; }
    if (port <= 0 || port > 65535) port = NET_PORT;
    is_host = !_stricmp(host_name, "host") || !host_name[0];
    env_host = is_host;
    env_port = port;
    snprintf(env_addr, sizeof env_addr, "%s", is_host ? "" : host_name);
    if (e && *e) {   /* GWPORT_NET (tests): its address and port */
        snprintf(cfg_addr, sizeof cfg_addr, "%.63s", env_addr);
        cfg_port = port;
    } else {         /* the player's: gwport.ini */
        GwSettings gs;
        launcher_load(&gs);
        snprintf(cfg_addr, sizeof cfg_addr, "%s", gs.net_address);
        cfg_port = gs.net_port > 0 && gs.net_port <= 65535 ? gs.net_port : NET_PORT;
        cfg_internet = gs.net_internet;
        is_host = !cfg_addr[0];
        port = cfg_port;
        snprintf(host_name, sizeof host_name, "%s", is_host ? "host" : cfg_addr);
    }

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
    NLOG("%s port %d, node %02x%02x%02x%02x%02x%02x, driver block at %08x", is_host ? "host" : host_name, port,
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
int net_frame(void)
{
    if (!net_on) return 0;
    if (wait_drawing) return 1;   /* the waiting screen's own picture: keep its text */
    if (stall_logged) NLOG("frames again after %lu ms", GetTickCount() - last_frame);
    last_frame = GetTickCount();
    stall_logged = 0;
    {   /* the game's view: player count, the resync flag (runFlags 0x80), the turn once a second */
        static int last_players = -1, last_resync = -1;
        static DWORD last_sec;
        int pl = D8(0xa25a1), rs = (D8(0x17660) & 0x80) != 0;
        if (block[0x0a] == 2 && (pl != last_players || rs != last_resync))
            NLOG("game: players %d, resync %s, turn %lu", pl, rs ? "on" : "off", (unsigned long)D32(0x17472));
        last_players = pl;
        last_resync = rs;
        if (logging && block[0x0a] == 2 && GetTickCount() - last_sec >= 1000) {
            last_sec = GetTickCount();
            NLOG("turn %lu", (unsigned long)D32(0x17472));
        }
    }
    int client = block[0x0a] == 2 && D8(0xa24bf) != block[0x0d];
    if (client && !speed_locked) {
        saved_limit = lbFrameRateLimit;
        saved_target = D8(GAME_TARGET_TPS);
        speed_locked = 1;
        NLOG("network game as player %u: game speed follows the host", D8(0xa24bf));
    } else if (!client && speed_locked) {
        lbFrameRateLimit = saved_limit;
        D8(GAME_TARGET_TPS) = saved_target;
        speed_locked = 0;
        NLOG("game speed back to %u", saved_limit);
    }
    /* sync check: the game's random seed (0x1747e) and draw count (0x17476)
     * at every 250th turn; the same turn must show the same numbers in
     * every game of the session */
    static uint32_t last_turn;
    uint32_t turn = D32(0x17472);
    if (block[0x0a] == 2 && turn != last_turn && turn % 250 == 0)
        NLOG("sync turn %lu seed %04x draws %lu", (unsigned long)turn, D16(0x1747e), (unsigned long)D32(0x17476));
    last_turn = turn;
    if (block[0x0a] == 2 && !giving_up) D32(NET_TIMEOUT) = 0x7fffffff;   /* no timeout: see wait_screen */
    if (speed_locked) {
        lbFrameRateLimit = 0;
        D8(GAME_TARGET_TPS) = 250;
    }
    return 0;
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
    } else if (!_stricmp(what, "cut")) {
        sim_cut_until = GetTickCount() + (DWORD)(v < 0 ? 0 : v);
        out("net: no packets in or out for %d ms (the connection stays up)", v);
    } else if (!_stricmp(what, "drop")) {
        int n = 0;
        for (int i = 0; i < MAX_CONN; i++)
            if (conns[i].s != INVALID_SOCKET) { close_conn(&conns[i], "dropped (debug)"); n++; }
        next_connect = GetTickCount() + 5000;   /* a client tries again after 5 s */
        out("net: %d connection(s) dropped", n);
    } else
        out("net lag MS | loss PCT | hang MS | cut MS | drop");
}
