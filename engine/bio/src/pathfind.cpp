/******************************************************************************/
// Free implementation of Bullfrog's GeneWars strategy game.
/******************************************************************************/
/** @file pathfind.cpp
 *     A* routes for walking creatures and specialists.
 * @par Purpose:
 *     v1.1 steers a mover straight at its target (SmartMovingThing +0xb) and,
 *     when the straight line is blocked, crawls around the obstacle
 *     (ScanAroundObstacle). Movers get stuck behind long walls, water and
 *     building rows that way. This file plans an A* route on the 128 x 128
 *     tile grid and feeds the mover the route's corners one by one.
 * @par Comment:
 *     SmartMovingThing::Physics (0x49f60, vtable +0x94) steers towards
 *     "where going to": the avoid point while avoiding, else the target
 *     (+0xb). The port points the creature and specialist vtables' Physics
 *     slot at pathfind_physics(), which puts the route's current corner into
 *     +0xb for the length of the original Physics call and then puts the real
 *     target back. So v1.1's own steering, local avoidance, speed and arrival
 *     code run unchanged, and the rest of the game only ever sees the real
 *     target. Arrival (0x4aa7e: within 32 units at low speed) cannot happen at
 *     a corner: a corner is passed at one tile.
 *
 *     Determinism (network games): everything here depends on game state
 *     only (the passability test is the game's XY::IsPassable, the line test
 *     its LineOfPassage), work is capped by node counts and plans per game
 *     turn (not by time), ties are broken by node number. All players must
 *     run the same mode; the host sends its mode to the others (net.c).
 *
 *     The map is a torus: tile = (coord >> 8) & 0x7f, and the game measures
 *     differences in 15 bits, so a route may cross the map's edge.
 * @author   Gene Wars port
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#include <stdio.h>
#include <string.h>
#include "bftypes.h"

/* Functions and data of GW.EXE v1.1 (docs/gw_v11_symbols.md, Movement). XY
 * arguments are passed packed: x in the low 16 bits, y in the high. */
extern "C" {
void gw_SmartMovingThing_Physics(UBYTE *thing);
UBYTE gw_XY_IsPassable(ULONG *xy, ULONG impassableBits, UBYTE *allowedBuilding, UBYTE *mover);
UBYTE gw_LineOfPassage(ULONG *from, ULONG to, ULONG impassableBits, ULONG *lastFree, UBYTE *mover,
    UBYTE *allowedBuilding);
extern ULONG gw_game_turn;
extern UBYTE gw_species_move[];
extern UBYTE gw_creatures[];
extern UBYTE gw_plspecs[];
extern UBYTE gw_buildings[];
}

/* Thing / SmartMovingThing fields (EngineRewrite thing.hpp, smvthing.hpp) */
enum {
    T_TTYPE = 0x06, T_LOC = 0x07, T_TGT = 0x0b, T_FLAGS2 = 0x16,
    S_MFLAGS = 0x49, S_TGTBUILDING = 0x4d, S_MOVETGT = 0x50, S_IMPASSABLE = 0x53,
    C_SPECIES = 0x7a,
};
enum { TT_CREATURE = 1, TT_PLS = 3, TT_BUILDING = 4 };
enum { MF_MOVING_TO_TGT = 0x10 };
#define CRE_COUNT   300
#define CRE_SIZE    124
#define SPEC_COUNT  20
#define SPEC_SIZE   200
#define BLD_COUNT   256
#define BLD_SIZE    67

#define GRID        128
#define NODES       (GRID * GRID)
#define MAX_WP      40          /* corners kept per route; a longer one is planned again at its end */
#define MAX_EXPAND  6000        /* nodes a plan may close before it settles for the nearest one */
#define PLANS_PER_TURN 4        /* the others wait a turn (and steer as v1.1 meanwhile) */
#define PASS_DIST2  0x10000     /* a corner within one tile counts as passed */
#define STALL_TURNS 400         /* no corner passed for this long: plan again */

extern "C" {
/* 0 = v1.1 movement, 1 = A*; set from GWPORT_PATHFIND / the host (net.c) */
int pathfind_mode = 1;
/* counters for the debug command "path" */
ULONG pathfind_plans, pathfind_expanded, pathfind_partial, pathfind_straight, pathfind_waited;
}

struct Route {
    SWORD fx, fy;       /* the target the route was planned for */
    UBYTE state;        /* 0 none, 1 planned (n may be 0: straight / no route) */
    UBYTE n, i;         /* corners, the one being walked to */
    UBYTE partial;      /* the route ends short of the target (cap or unreachable) */
    ULONG planned;      /* game turn of the plan */
    ULONG progress;     /* game turn a corner was last passed */
    SWORD wx[MAX_WP], wy[MAX_WP];
};
static Route routes[CRE_COUNT + SPEC_COUNT];

static inline SWORD xy_x(ULONG p) { return (SWORD)(p & 0xffff); }
static inline SWORD xy_y(ULONG p) { return (SWORD)(p >> 16); }
static inline ULONG xy_pack(SLONG x, SLONG y) { return (ULONG)(UWORD)x | (ULONG)(UWORD)y << 16; }
static inline SWORD rd16(const UBYTE *p) { SWORD v; memcpy(&v, p, 2); return v; }
static inline ULONG rd32(const UBYTE *p) { ULONG v; memcpy(&v, p, 4); return v; }
static inline void wr32(UBYTE *p, ULONG v) { memcpy(p, &v, 4); }

/* the game's 15-bit wrapped difference (0x4ec60) */
static inline SLONG wrap_d(SLONG a, SLONG b) { return (SWORD)((a - b) << 1) >> 1; }
static inline SLONG dist2(SLONG ax, SLONG ay, SLONG bx, SLONG by)
{
    SLONG dx = wrap_d(ax, bx), dy = wrap_d(ay, by);
    return dx * dx + dy * dy;
}

static Route *route_of(UBYTE *t)
{
    if (t[T_TTYPE] == TT_CREATURE && t >= gw_creatures && t < gw_creatures + CRE_COUNT * CRE_SIZE)
        return &routes[(t - gw_creatures) / CRE_SIZE];
    if (t[T_TTYPE] == TT_PLS && t >= gw_plspecs && t < gw_plspecs + SPEC_COUNT * SPEC_SIZE)
        return &routes[CRE_COUNT + (t - gw_plspecs) / SPEC_SIZE];
    return NULL;
}

/* ThingIDX (s16 index, u8 type) of a creature, specialist or building */
static UBYTE *thing_at(const UBYTE *idx)
{
    SWORD i = rd16(idx);
    switch (idx[2]) {
    case TT_CREATURE: return i >= 0 && i < CRE_COUNT ? gw_creatures + i * CRE_SIZE : NULL;
    case TT_PLS: return i >= 0 && i < SPEC_COUNT ? gw_plspecs + i * SPEC_SIZE : NULL;
    case TT_BUILDING: return i >= 0 && i < BLD_COUNT ? gw_buildings + i * BLD_SIZE : NULL;
    }
    return NULL;
}

static int is_flyer(const UBYTE *t)
{
    return t[T_TTYPE] == TT_CREATURE && gw_species_move[2 * (SBYTE)t[C_SPECIES]] == 3;
}

/* LineOfPassage says "clear" when the start itself is blocked (a mover on a
 * building's tile), so a blocked start counts as no line here */
static int line_clear(UBYTE *t, ULONG from, ULONG to, UBYTE *bld)
{
    ULONG f = from, last;
    if (!gw_XY_IsPassable(&f, t[S_IMPASSABLE], bld, t)) return 0;
    f = from;
    return gw_LineOfPassage(&f, to, t[S_IMPASSABLE], &last, t, bld) != 0;
}

/* Physics checks the line to its target only when asked (mflags 0x04, set
 * by SetMoveToTgt): ask whenever the corner changes */
static inline void rescan(UBYTE *t) { t[S_MFLAGS] |= 0x04; }

/* ---- the planner -------------------------------------------------------- */

static UBYTE *p_mover, *p_bld;
static UBYTE p_bits;
static int p_goal;
static ULONG stamp;
static ULONG pass_stamp[NODES], seen_stamp[NODES], closed_stamp[NODES];
static UBYTE pass_val[NODES];
static SLONG gcost[NODES];
static UWORD parent[NODES];

static int passable(int n)
{
    if (pass_stamp[n] != stamp) {
        pass_stamp[n] = stamp;
        if (n == p_goal) pass_val[n] = 1;   /* the target itself may be a building's door or crowded */
        else {
            ULONG c = xy_pack(((n & 127) << 8) + 128, ((n >> 7) << 8) + 128);
            pass_val[n] = gw_XY_IsPassable(&c, p_bits, p_bld, p_mover) != 0;
        }
    }
    return pass_val[n];
}

static SLONG heur(int a, int b)
{
    SLONG dx = (a & 127) - (b & 127), dy = (a >> 7) - (b >> 7);
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if (dx > 64) dx = 128 - dx;
    if (dy > 64) dy = 128 - dy;
    return dx > dy ? 14 * dy + 10 * (dx - dy) : 14 * dx + 10 * (dy - dx);
}

/* binary heap of (f, h, node); ordered by f, then h, then node number */
struct HeapNode { SLONG f, h; UWORD n; };
static HeapNode heap[NODES * 2];
static int heap_len;
static inline int heap_less(const HeapNode &a, const HeapNode &b)
{
    return a.f != b.f ? a.f < b.f : a.h != b.h ? a.h < b.h : a.n < b.n;
}
static void heap_push(SLONG f, SLONG h, int n)
{
    if (heap_len >= (int)(sizeof heap / sizeof heap[0])) return;
    int i = heap_len++;
    HeapNode v = {f, h, (UWORD)n};
    while (i > 0) {
        int p = (i - 1) / 2;
        if (!heap_less(v, heap[p])) break;
        heap[i] = heap[p];
        i = p;
    }
    heap[i] = v;
}
static HeapNode heap_pop(void)
{
    HeapNode top = heap[0], v = heap[--heap_len];
    int i = 0;
    for (;;) {
        int c = 2 * i + 1;
        if (c >= heap_len) break;
        if (c + 1 < heap_len && heap_less(heap[c + 1], heap[c])) c++;
        if (!heap_less(heap[c], v)) break;
        heap[i] = heap[c];
        i = c;
    }
    if (heap_len) heap[i] = v;
    return top;
}

/* tile line (tile centre to tile centre, sampled every 32 units) over passable tiles */
static int tile_line(int a, int b)
{
    SLONG ax = ((a & 127) << 8) + 128, ay = ((a >> 7) << 8) + 128;
    SLONG dx = wrap_d(((b & 127) << 8) + 128, ax), dy = wrap_d(((b >> 7) << 8) + 128, ay);
    SLONG len = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    int steps = len / 32 + 1, last = a;
    for (int s = 1; s <= steps; s++) {
        SLONG x = ax + dx * s / steps, y = ay + dy * s / steps;
        int n = (((y >> 8) & 127) << 7) | ((x >> 8) & 127);
        if (n == last) continue;
        if (!passable(n)) return 0;
        /* a diagonal step between two tiles: both side tiles must be free */
        if ((n & 127) != (last & 127) && (n >> 7) != (last >> 7)) {
            if (!passable((last & ~127) | (n & 127)) || !passable((n & ~127) | (last & 127))) return 0;
        }
        last = n;
    }
    return 1;
}

static const int DX[8] = {1, 0, -1, 0, 1, -1, -1, 1};
static const int DY[8] = {0, 1, 0, -1, 1, 1, -1, -1};

/* A* from the mover's tile to the target's; fills r (n = 0: no route needed / found) */
static void plan(UBYTE *t, Route *r, SLONG fx, SLONG fy)
{
    ULONG loc = rd32(t + T_LOC);
    int start = (((xy_y(loc) >> 8) & 127) << 7) | ((xy_x(loc) >> 8) & 127);
    int goal = (((fy >> 8) & 127) << 7) | ((fx >> 8) & 127);
    r->state = 1; r->n = r->i = 0; r->partial = 0;
    r->fx = (SWORD)fx; r->fy = (SWORD)fy;
    r->planned = r->progress = gw_game_turn;
    pathfind_plans++;
    if (start == goal) return;
    p_mover = t;
    p_bits = t[S_IMPASSABLE];
    p_bld = t[S_TGTBUILDING + 2] == TT_BUILDING ? thing_at(t + S_TGTBUILDING) : NULL;
    if (line_clear(t, loc, xy_pack(fx, fy), p_bld)) { pathfind_straight++; return; }   /* v1.1 walks it straight */
    stamp++;
    p_goal = goal;
    heap_len = 0;
    seen_stamp[start] = stamp;
    gcost[start] = 0;
    parent[start] = (UWORD)start;
    pass_stamp[start] = stamp; pass_val[start] = 1;   /* the mover stands there */
    heap_push(heur(start, goal), heur(start, goal), start);
    int best = start, expanded = 0, found = 0;
    SLONG best_h = heur(start, goal);
    while (heap_len) {
        HeapNode c = heap_pop();
        int n = c.n;
        if (closed_stamp[n] == stamp) continue;
        closed_stamp[n] = stamp;
        if (n == goal) { found = 1; best = n; break; }
        if (c.h < best_h || (c.h == best_h && n < best)) { best_h = c.h; best = n; }
        if (++expanded > MAX_EXPAND) break;
        int x = n & 127, y = n >> 7;
        for (int d = 0; d < 8; d++) {
            int nx = (x + DX[d]) & 127, ny = (y + DY[d]) & 127, m = ny << 7 | nx;
            if (closed_stamp[m] == stamp || !passable(m)) continue;
            if (d >= 4 && (!passable(y << 7 | nx) || !passable(ny << 7 | x))) continue;   /* no corner cutting */
            SLONG g = gcost[n] + (d < 4 ? 10 : 14);
            if (seen_stamp[m] == stamp && g >= gcost[m]) continue;
            seen_stamp[m] = stamp;
            gcost[m] = g;
            parent[m] = (UWORD)n;
            SLONG h = heur(m, goal);
            heap_push(g + h, h, m);
        }
    }
    pathfind_expanded += expanded;
    if (!found) pathfind_partial++;
    if (best == start) return;
    r->partial = !found;
    /* the tiles from the end back to the start */
    static UWORD path[NODES];
    int len = 0;
    for (int n = best; ; n = parent[n]) {
        path[len++] = (UWORD)n;
        if (n == start || len >= NODES) break;
    }
    /* string pulling: from each corner, the farthest tile still in a straight line */
    int at = len - 1;   /* path[len - 1] is the start */
    while (at > 0 && r->n < MAX_WP) {
        int next = at - 1;
        for (int k = 0; k < at - 1; k++) {   /* farthest first */
            if (tile_line(path[at], path[k])) { next = k; break; }
        }
        int n = path[next];
        r->wx[r->n] = (SWORD)(((n & 127) << 8) + 128);
        r->wy[r->n] = (SWORD)(((n >> 7) << 8) + 128);
        r->n++;
        at = next;
    }
    if (at > 0) r->partial = 1;   /* more corners than MAX_WP */
    if (found && at == 0) {       /* the last corner is the target itself: v1.1 walks the last leg */
        r->n--;
    }
}

/* ---- the Physics wrapper ------------------------------------------------ */

static ULONG plan_turn;
static int plans_this_turn;

extern "C" void pathfind_physics(UBYTE *t)
{
    Route *r = route_of(t);
    UWORD mf = (UWORD)(t[S_MFLAGS] | t[S_MFLAGS + 1] << 8);
    if (!pathfind_mode || !r || !(mf & MF_MOVING_TO_TGT) || (t[T_FLAGS2] & 8) || is_flyer(t)) {
        if (r) r->state = 0;
        gw_SmartMovingThing_Physics(t);
        return;
    }
    /* the real target: the followed thing's place, else +0xb */
    ULONG tgt = rd32(t + T_TGT);
    SLONG fx = xy_x(tgt), fy = xy_y(tgt);
    int follow = 0;
    if (t[S_MOVETGT + 2]) {
        UBYTE *o = thing_at(t + S_MOVETGT);
        if (!o) { r->state = 0; gw_SmartMovingThing_Physics(t); return; }
        ULONG ol = rd32(o + T_LOC);
        fx = xy_x(ol); fy = xy_y(ol);
        follow = 1;
    }
    ULONG turn = gw_game_turn;
    int replan = !r->state || r->planned > turn;   /* none, or from before a load */
    if (!replan) {
        if (follow) replan = ((fx >> 8) & 127) != ((r->fx >> 8) & 127) || ((fy >> 8) & 127) != ((r->fy >> 8) & 127);
        else replan = fx != r->fx || fy != r->fy;
        if (follow && replan && turn - r->planned < 32) replan = 0;   /* a moving target: at most every 32 turns */
        if (!replan && r->n && turn - r->progress > STALL_TURNS) replan = 1;
        if (!replan && r->partial && r->i >= r->n && turn - r->planned > 16) replan = 1;
    }
    if (replan) {
        if (plan_turn != turn) { plan_turn = turn; plans_this_turn = 0; }
        if (plans_this_turn < PLANS_PER_TURN) {
            plans_this_turn++;
            plan(t, r, fx, fy);
            if (r->n) rescan(t);
        } else {
            pathfind_waited++;
            r->state = 0;
        }
    }
    if (!r->state || r->i >= r->n) { gw_SmartMovingThing_Physics(t); return; }
    /* pass corners: within a tile, or (every 4th turn) when the next one is in a straight line */
    ULONG loc = rd32(t + T_LOC);
    SLONG lx = xy_x(loc), ly = xy_y(loc);
    int was = r->i;
    while (r->i < r->n) {
        if (dist2(lx, ly, r->wx[r->i], r->wy[r->i]) <= PASS_DIST2) { r->i++; continue; }
        if (((turn + (ULONG)(r - routes)) & 3) == 0) {
            ULONG nxt = r->i + 1 < r->n ? xy_pack(r->wx[r->i + 1], r->wy[r->i + 1])
                      : r->partial ? 0 : xy_pack(fx, fy);
            if (nxt && line_clear(t, loc, nxt, t[S_TGTBUILDING + 2] == TT_BUILDING ? thing_at(t + S_TGTBUILDING) : NULL)) {
                r->i++; continue;
            }
        }
        break;
    }
    if (r->i != was) { r->progress = turn; rescan(t); }
    if (r->i >= r->n) { gw_SmartMovingThing_Physics(t); return; }
    ULONG wp = xy_pack(r->wx[r->i], r->wy[r->i]);
    wr32(t + T_TGT, wp);
    gw_SmartMovingThing_Physics(t);
    if (rd32(t + T_TGT) == wp) wr32(t + T_TGT, tgt);   /* else the game set a new target */
}

/* ---- debug -------------------------------------------------------------- */

/* the route of a creature / specialist as text */
extern "C" int pathfind_describe(UBYTE *t, char *buf, int size)
{
    Route *r = route_of(t);
    if (!r) return snprintf(buf, size, "no route slot");
    int o = snprintf(buf, size, "route %s, target %.2f,%.2f, corner %d of %d%s, planned turn %lu, last progress %lu:",
        r->state ? "planned" : "none", r->fx / 256.0, r->fy / 256.0, r->i, r->n, r->partial ? " (partial)" : "",
        (unsigned long)r->planned, (unsigned long)r->progress);
    for (int k = 0; k < r->n && o < size - 16; k++)
        o += snprintf(buf + o, size - o, " %.1f,%.1f", r->wx[k] / 256.0, r->wy[k] / 256.0);
    return o;
}

/* a (2 rad + 1)^2 tile map around the mover, one row per line:
 * '#' blocked, '.' free, '@' the mover, 'G' the target, 'a'.. the corners */
extern "C" int pathfind_map(UBYTE *t, int rad, char *buf, int size)
{
    Route *r = route_of(t);
    ULONG loc = rd32(t + T_LOC), tgt = rd32(t + T_TGT);
    int cx = (xy_x(loc) >> 8) & 127, cy = (xy_y(loc) >> 8) & 127;
    stamp++;
    p_mover = t;
    p_bits = t[S_IMPASSABLE];
    p_bld = t[S_TGTBUILDING + 2] == TT_BUILDING ? thing_at(t + S_TGTBUILDING) : NULL;
    p_goal = -1;
    int o = 0;
    for (int y = cy - rad; y <= cy + rad && o < size - 2 * rad - 4; y++) {
        for (int x = cx - rad; x <= cx + rad; x++) {
            int n = (y & 127) << 7 | (x & 127);
            char ch = passable(n) ? '.' : '#';
            if (r) for (int k = 0; k < r->n; k++)
                if ((((r->wx[k] >> 8) & 127) | ((r->wy[k] >> 8) & 127) << 7) == n) ch = (char)('a' + k % 26);
            if (n == ((((xy_y(tgt) >> 8) & 127) << 7) | ((xy_x(tgt) >> 8) & 127))) ch = 'G';
            if (x == cx && y == cy) ch = '@';
            buf[o++] = ch;
        }
        buf[o++] = '\n';
    }
    buf[o] = 0;
    return o;
}

extern "C" void pathfind_reset(void)
{
    memset(routes, 0, sizeof routes);
}
/******************************************************************************/
