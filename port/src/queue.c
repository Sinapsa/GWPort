/* Order queues (GOALS "Shift+click order queue").
 *
 * Specialists: an order given with Shift held (a move, an action on a
 * thing, a building or a plant zone to place) waits in that specialist's
 * own queue while he is busy, and goes out as his next order once he has
 * been idle for a few turns. An order without Shift empties his queue first
 * (it goes out at once, as always). The orders are the game's own packets,
 * caught in our turn record before the turn sends them (input.c
 * modern_turn), so network games get them as any other order:
 *   0x03 MOVE_TO       w0 x, w1 y (map units), w2 the specialist
 *   0x05 IFC_GO        w0 the specialist, w1 the action, w2 the target
 *   0x10 IFC_MOVE_GO   w0 the specialist, w1 low byte 0x0a build / 0x07
 *                      plant zone, w2 high byte the building family, w3 x,
 *                      +8 y
 *   0x15 IFC_ABORT_SPECIAL w0 the specialist
 * A specialist is idle in mode 1 (PlSpec +0x55; 8 = walking to an order).
 *
 * Gene buildings: the make button / Space with Shift held while the
 * building makes a creature adds one more of the creature shown to the
 * building's queue (5 at most, the one being made included); without Shift
 * it takes the last one off the queue, and only with an empty queue does it
 * what v1.1 does (start a creature, or cancel the one being made). A queued
 * creature starts as the game's own packet 0x0c (pPA_CREATE_A_CREATURE
 * 0x66a50: w0 species, w1 the building's index, w2 1 = start) once the
 * building is free and the player has its GOOP: the GOOP is taken when it
 * starts, as for a creature made by hand. The building's count (the one
 * being made and the queued ones, from 1) shows in yellow (the palette's
 * nearest at each pixel's brightness), in the font of the creature's "80%",
 * in the bottom right corner of the panel's creature window, drawn after
 * LabPad::Draw (0x59c10, through the thunk 0x59cf0 in the pad's vtable
 * 0x11dc4 slot 2). The messages' own colour (control code 1 0xe4, as their
 * text at data 0x5228 starts) is a base for the font's shades, so with this
 * font it came out purple. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>

#include "er.h"
#include "game.h"
#include "hook.h"
#include "trap.h"

#define LOCAL_PLAYER  0x17431
#define SPEC_TABLE    0x622d6
#define SPEC_SIZE     200
#define NSPECS        20
#define BLD_TABLE     0x63276
#define BLD_SIZE      67
#define NBLDS         256
#define PLAYERS       0x17a3c
#define PLAYER_SIZE   0x70d
#define GAME_TURN     0x17472
#define KEY_LSHIFT    0x9cb1a   /* lbKeyOn */
#define KEY_RSHIFT    0x9cb26
#define LABPAD        0x859d6
#define SPECIES_COST  0x42e4    /* 45 bytes a species: +0 the GOOP a creature costs */
#define LAB_SPECIES   0x6ae     /* Player +: the species list the gene pad shows */

#define SQ_MAX     16
#define PK         15           /* a queued packet: the 11 bytes, + a creature for 0x12, + its group step */
#define GROUP_WAIT 120          /* turns a group step waits for its last member once one is free */
#define CRE_TABLE  0x52f86
#define CRE_SIZE   124
#define NCRES      300
#define CQ_MAX     64
#define GROUP_LIST 0x157fc      /* s16 *: the creatures of the group packet 0x12 being sent */
#define IDLE_TURNS 1            /* idle this many turns (and as long since the last order) before the next */
#define LAB_MAX    5            /* creatures a building: the one made + 4 */

static struct {
    uint8_t pk[SQ_MAX][PK];
    int n, idle;
    uint32_t sent;
    uint8_t cur[PK];            /* the build released last: its ghost stays */
    int cur_on;                 /* until he starts it or gets another order */
} sq[NSPECS];

static struct {
    int16_t bld;                /* building index, -1 = free slot */
    int8_t species[LAB_MAX];
    int n;
    uint32_t sent;
} lq[16];

/* creatures' queues (one per creature with orders waiting) */
static struct {
    int16_t cre;
    uint8_t pk[SQ_MAX][PK];
    int n, idle;
    uint32_t sent;
} cq[CQ_MAX];

static int shift_held(void) { return D8(KEY_LSHIFT) || D8(KEY_RSHIFT); }

static uint8_t *spec_at(int i) { return (uint8_t *)DPTR(SPEC_TABLE + (uint32_t)i * SPEC_SIZE); }
static uint8_t *bld_at(int i) { return (uint8_t *)DPTR(BLD_TABLE + (uint32_t)i * BLD_SIZE); }

static int my_spec(int i)
{
    if (i < 0 || i >= NSPECS) return 0;
    const uint8_t *s = spec_at(i);
    return s[6] == 3 && s[24] == D8(LOCAL_PLAYER);
}

/* the specialist a packet is for, -1 = not a specialist's order */
static int packet_spec(const uint8_t *p)
{
    const int16_t *w = (const int16_t *)p;
    switch (p[10]) {
    case 0x03: return w[2];
    case 0x05: case 0x10: case 0x15: return w[0];
    }
    return -1;
}

static int16_t pw(const uint8_t *p, int i) { int16_t v; memcpy(&v, p + 2 * i, 2); return v; }

static uint8_t *cre_at(int i) { return (uint8_t *)DPTR(CRE_TABLE + (uint32_t)i * CRE_SIZE); }

/* yours and alive (state 24.. dying, bones) */
static int my_cre(int i)
{
    if (i < 0 || i >= NCRES) return 0;
    const uint8_t *c = cre_at(i);
    return c[6] == 1 && c[24] == D8(LOCAL_PLAYER) && c[94] < 24;
}

/* walking to an order: flags (+0x60) bit 0x8000, set by the order
 * (0x3a470: +0x61 |= 0x80), cleared where it arrives */
static int cre_busy(int i) { return (*(const uint16_t *)(cre_at(i) + 0x60) & 0x8000) != 0; }

static int cq_slot(int cre, int make)
{
    int fr = -1;
    for (int k = 0; k < CQ_MAX; k++) {
        if (cq[k].n && cq[k].cre == cre) return k;
        if (!cq[k].n && fr < 0) fr = k;
    }
    if (make && fr >= 0) { cq[fr].cre = (int16_t)cre; cq[fr].idle = 0; }
    return make ? fr : -1;
}

/* --- Shift + click on a busy specialist ---
 * v1.1 lets a busy specialist take no new order from the panel or the map,
 * so with Shift held (and one of your specialists selected) these tests see
 * him as idle; the order he then gets is held back above (he is not in mode
 * 1):
 *   the order list's lock (data 0x69f0 bit 0, the building list only; the
 *   plant list is never locked, gamefix.c), cleared while Shift is held;
 *   0x5d32e, the building's footprint under the pointer (busy: none);
 *   0x5c4d2, the specialist pad's draw (0x5c490): the building's ghost at
 *   the pointer (0x5caa0; busy: none, and no pointer either);
 *   0x5d474, the map action's "row picked and not busy" (gamefix.c);
 *   0x2d65d, the engineer's build action (none with a job in submode 0);
 *   0x2d8c9, the botanist's zone during planting (gamefix.c);
 *   0xffd8, a click on the picked row: picked again instead of unpicked;
 *   0x68ef4, the pointer's thing: with Shift v1.1 takes only things of
 *   players you are not allied with (to pick one for the alliance key), so
 *   Shift + click on a plant (player 4) or your own thing was a move;
 *   skipped always (orders on things, the queue line of the hovered unit,
 *   also with nothing selected); a thing of another player is still
 *   picked, so the alliance key's Shift + click works. */
#define SELECTED_THING 0x17434
#define GROUP_SELECT    0x85bb6   /* +4 s16 x 300 creature indices */
#define GROUP_COUNT     0x85e1a   /* u16: creatures in the box group */
#define GROUP_SPEC_BITS 0x85e23   /* u8: bit i = Player +4 + i */
#define MD_HOVER        0x6cd88   /* MapDisplay +0x18: the thing under the pointer */
#define CUR_IFC        0x157e8
#define IFC_LEVEL      0x85e9a
#define SPEC_BUSY      0x1743c   /* the selected specialist has a job */
#define ORDER_LIST     0x8595f   /* +0 PlSpec, +4 mode (0 buildings) */
#define LIST_LOCK      0x69f0    /* bit 0: the list takes no clicks */

static int own_spec_selected(void)
{
    const uint8_t *t = (const uint8_t *)(uintptr_t)D32(SELECTED_THING);
    return t && t[6] == 3 && t[24] == D8(LOCAL_PLAYER);
}

int queue_shift_override(void);
int queue_shift_override(void)
{
    return shift_held() && own_spec_selected();
}

/* every input poll (buildkeys_poll) */
void queue_poll(void);
void queue_poll(void)
{
    static int unlocked;
    if (D32(CUR_IFC) != g_data_base + IFC_LEVEL) lbScreenView.lines = NULL;   /* the map is not drawn */
    const uint8_t *l = (const uint8_t *)DPTR(ORDER_LIST);
    int buildings = *(const uint32_t *)l && *(const uint32_t *)l == D32(SELECTED_THING) && l[4] == 0;
    if (queue_shift_override() && buildings) {
        if (D8(LIST_LOCK) & 1) { D8(LIST_LOCK) &= (uint8_t)~1; unlocked = 1; }
    } else if (unlocked) {
        unlocked = 0;
        if (buildings && D8(SPEC_BUSY)) D8(LIST_LOCK) |= 1;
    }
    /* a building or plant zone placed with Shift held stays armed (the
     * list's +0x50 bit 0, cleared by the placement), so the next click
     * places another */
    static int armed;
    uint8_t *lw = (uint8_t *)DPTR(ORDER_LIST);
    int placing = *(const uint32_t *)l && *(const uint32_t *)l == D32(SELECTED_THING)
                  && l[4] <= 1 && (int8_t)l[9 + l[4]] >= 0;
    if (queue_shift_override() && placing) {
        if (armed && !(lw[0x50] & 1)) lw[0x50] |= 1;
        armed = lw[0x50] & 1;
    } else armed = 0;
}

uint32_t qj_hover_a, qj_hover_b, qj_footprint_a, qj_footprint_b, qj_engineer_a, qj_engineer_b;
uint32_t qj_ghost_a, qj_ghost_b;
int qj_ghost_c(uint32_t eax);
int qj_ghost_c(uint32_t eax) { (void)eax; return D8(SPEC_BUSY) && !queue_shift_override(); }
int qj_hover_c(uint32_t eax);
int qj_hover_c(uint32_t eax) { (void)eax; return 0; }
int qj_footprint_c(uint32_t eax);
int qj_footprint_c(uint32_t eax) { (void)eax; return D8(SPEC_BUSY) && !queue_shift_override(); }
int qj_engineer_c(uint32_t pls);
int qj_engineer_c(uint32_t pls)
{
    const uint8_t *p = (const uint8_t *)(uintptr_t)pls;
    return p[0x82] && p[0x7e] == 0 && !queue_shift_override();
}

/* an order of ours before it is sent (the turn record or input.c's queue):
 * 1 = taken into a specialist's queue (not to be sent now) */
static uint32_t order_place(const uint8_t *p);

/* an order going out now: his new current one (its place keeps the ghost
 * and starts the queue line) */
static void set_current(int i, const uint8_t *p)
{
    memcpy(sq[i].cur, p, 11);
    sq[i].cur_on = order_place(p) != 0;
}

/* a creature's order now or into its queue (Shift, and it is busy or has
 * some waiting); 1 = queued */
static uint32_t cre_sent[NCRES];
static uint32_t cre_cur[NCRES];   /* where its order now sends it (x | y << 16), 0 = none */
static int cre_take(int c, const uint8_t *p, int shift)
{
    uint32_t turn = D32(GAME_TURN);
    int k = cq_slot(c, 0);
    if (!shift) {
        if (k >= 0) { gw_log("queue: creature %d: order 0x%02x without Shift, %d queued dropped", c, p[10], cq[k].n); cq[k].n = 0; }
        cre_sent[c] = turn;
        cre_cur[c] = order_place(p);
        return 0;
    }
    if (k < 0 && !cre_busy(c) && turn - cre_sent[c] >= IDLE_TURNS) { cre_sent[c] = turn; cre_cur[c] = order_place(p); return 0; }
    if (k < 0) k = cq_slot(c, 1);
    if (k < 0 || cq[k].n >= SQ_MAX) return 1;
    if (!cq[k].n) cq[k].sent = cre_sent[c];
    memcpy(cq[k].pk[cq[k].n++], p, PK);
    gw_log("queue: creature %d: order 0x%02x (%d %d %d %d) queued, %d waiting", c, p[10],
           pw(p, 0), pw(p, 1), pw(p, 2), pw(p, 3), cq[k].n);
    return 1;
}

static int spec_idle(int i)
{
    return !sq[i].n && spec_at(i)[0x55] == 1 && D32(GAME_TURN) - sq[i].sent >= IDLE_TURNS;
}

/* the group order 0x12 (pPA GROUP 0x67090; w0 0 = to a place, 1 = on a
 * thing; w3 the creatures, listed at *0x157fc; the specialists' bits in +8
 * (place) or +9 (thing), bit i = Player +4 + i). With Shift and a member
 * busy (or with orders waiting) it is split: each member gets the same
 * packet for itself alone (a specialist: its bit only, no creatures; a
 * creature: no bits, itself as the list) in its own queue. */
static int group_take(const uint8_t *p)
{
    int sub = pw(p, 0), cnt = pw(p, 3);
    if ((sub != 0 && sub != 1) || cnt < 0 || cnt > NCRES) return 0;
    int mb = sub ? 9 : 8;
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)D8(LOCAL_PLAYER) * PLAYER_SIZE);
    const int16_t *list = (const int16_t *)(uintptr_t)D32(GROUP_LIST);
    if (!list) cnt = 0;
    int shift = shift_held(), busy = 0;
    for (int b = 0; b < 5; b++) {
        if (!(p[mb] & (1 << b))) continue;
        int si = (int8_t)pl[4 + b];
        if (!my_spec(si)) continue;
        if (!shift) {
            if (sq[si].n) gw_log("queue: spec %d: group order without Shift, %d queued dropped", si, sq[si].n);
            sq[si].n = 0; sq[si].sent = D32(GAME_TURN);
            set_current(si, p);
        } else if (!spec_idle(si)) busy = 1;
    }
    for (int j = 0; j < cnt; j++) {
        int c = list[j];
        if (!my_cre(c)) continue;
        if (!shift) cre_take(c, p, 0);
        else if (cq_slot(c, 0) >= 0 || cre_busy(c) || D32(GAME_TURN) - cre_sent[c] < IDLE_TURNS) busy = 1;
    }
    if (!shift) return 0;
    uint32_t turn = D32(GAME_TURN);
    if (!busy) {                    /* all free: the order as it is */
        for (int b = 0; b < 5; b++)
            if (p[mb] & (1 << b) && my_spec((int8_t)pl[4 + b])) { sq[(int8_t)pl[4 + b]].sent = turn; set_current((int8_t)pl[4 + b], p); }
        for (int j = 0; j < cnt; j++) if (my_cre(list[j])) { cre_sent[list[j]] = turn; cre_cur[list[j]] = order_place(p); }
        return 0;
    }
    uint8_t q[PK];
    static uint16_t gtag;
    if (!++gtag) gtag = 1;
    for (int b = 0; b < 5; b++) {
        int si = (int8_t)pl[4 + b];
        if (!(p[mb] & (1 << b)) || !my_spec(si) || sq[si].n >= SQ_MAX) continue;
        memset(q, 0, PK);
        memcpy(q, p, 11);
        q[mb] = (uint8_t)(1 << b);
        q[6] = q[7] = 0;
        memcpy(q + 13, &gtag, 2);
        if (spec_idle(si)) { sq[si].sent = turn; sq[si].idle = 0; }
        memcpy(sq[si].pk[sq[si].n++], q, PK);
        gw_log("queue: spec %d: group order (%d) queued, %d waiting", si, sub, sq[si].n);
    }
    for (int j = 0; j < cnt; j++) {
        int c = list[j];
        if (!my_cre(c)) continue;
        memset(q, 0, PK);
        memcpy(q, p, 11);
        q[mb] = 0;
        q[6] = 1; q[7] = 0;
        memcpy(q + 11, &list[j], 2);
        memcpy(q + 13, &gtag, 2);
        int k = cq_slot(c, 1);
        if (k < 0 || cq[k].n >= SQ_MAX) continue;
        if (!cq[k].n) cq[k].sent = cre_sent[c];
        memcpy(cq[k].pk[cq[k].n++], q, PK);
    }
    gw_log("queue: group order (%d, %d creatures, specialists 0x%02x) split into the members' queues", sub, cnt, p[mb]);
    return 1;
}

int queue_take(const uint8_t *p);
int queue_take(const uint8_t *p)
{
    if (p[10] == 0x12) return group_take(p);
    if (p[10] == 0x17 || p[10] == 0x11) {   /* a creature's order on a thing (its pad, input.c
                                                  group_orders) / to a place (0x11: w1 x, w2 y) */
        int c = pw(p, 0);
        if (!my_cre(c)) return 0;
        uint8_t q[PK] = {0};
        memcpy(q, p, 11);
        return cre_take(c, q, shift_held());
    }
    int i = packet_spec(p);
    if (!my_spec(i)) return 0;
    uint32_t turn = D32(GAME_TURN);
    if (!shift_held()) {
        if (sq[i].n) gw_log("queue: spec %d: order 0x%02x without Shift, %d queued dropped", i, p[10], sq[i].n);
        sq[i].n = 0;
        sq[i].sent = turn;
        set_current(i, p);
        return 0;
    }
    int busy = sq[i].n || spec_at(i)[0x55] != 1 || turn - sq[i].sent < IDLE_TURNS;
    if (!busy) { sq[i].sent = turn; sq[i].idle = 0; set_current(i, p); return 0; }
    if (sq[i].n >= SQ_MAX) return 1;
    memset(sq[i].pk[sq[i].n], 0, PK);
    memcpy(sq[i].pk[sq[i].n++], p, 11);
    gw_log("queue: spec %d: order 0x%02x (%d %d %d %d) queued, %d waiting", i, p[10],
           pw(p, 0), pw(p, 1), pw(p, 2), pw(p, 3), sq[i].n);
    return 1;
}

/* --- gene buildings --- */

static int lab_slot(int bld, int make)
{
    for (int i = 0; i < 16; i++) if (lq[i].n && lq[i].bld == bld) return i;
    if (!make) return -1;
    for (int i = 0; i < 16; i++) if (!lq[i].n) { lq[i].bld = (int16_t)bld; lq[i].sent = 0; return i; }
    return -1;
}

static int bld_busy(const uint8_t *b)
{
    int32_t gene;
    memcpy(&gene, b + 0x36, 4);
    return b[0x1b] || gene > 0;
}

/* the building can make a creature: built, not being upgraded (the make
 * button's own test of Building +0x31) */
static int bld_ready(const uint8_t *b)
{
    uint16_t f;
    memcpy(&f, b + 0x31, 2);
    return (f & 1) && !(f & 0x40) && !(f & 0x100);
}

/* buildkeys.c: the make button's acting release, or Space, on the shown
 * gene building; 1 = taken here (the game's press does not run) */
int queue_lab_press(uint32_t pad);
int queue_lab_press(uint32_t pad)
{
    const uint8_t *lp = (const uint8_t *)(uintptr_t)pad;
    uint32_t bp;
    memcpy(&bp, lp + 4, 4);
    if (!bp) return 0;
    const uint8_t *b = (const uint8_t *)(uintptr_t)bp;
    int bld = (int)((bp - (g_data_base + BLD_TABLE)) / BLD_SIZE);
    if (bld < 0 || bld >= NBLDS || b[24] != D8(LOCAL_PLAYER)) return 0;
    int s = lab_slot(bld, 0);
    int queued = s >= 0 ? lq[s].n : 0;
    if (!shift_held()) {
        if (!queued) return 0;   /* v1.1: start one, or cancel the one made */
        lq[s].n--;
        gw_log("queue: building %d: one queued creature off, %d queued", bld, lq[s].n);
        return 1;
    }
    if (!queued && !bld_busy(b)) return 0;   /* nothing made yet: start it now */
    if (queued + 1 >= LAB_MAX) return 1;
    s = lab_slot(bld, 1);
    if (s < 0) return 1;
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)D8(LOCAL_PLAYER) * PLAYER_SIZE);
    int8_t sp = (int8_t)pl[LAB_SPECIES + (int8_t)lp[0x7d]];
    lq[s].species[lq[s].n++] = sp;
    gw_log("queue: building %d: species %d queued, %d queued", bld, sp, lq[s].n);
    return 1;
}

/* the gene building's queued creatures (the panel's stats line) */
int queue_lab_count(uint32_t bp);
int queue_lab_count(uint32_t bp)
{
    int bld = (int)((bp - (g_data_base + BLD_TABLE)) / BLD_SIZE);
    int s = lab_slot(bld, 0);
    return s >= 0 ? lq[s].n : 0;
}

/* --- the count in the gene pad --- */

#define LBD_GWIDTH   0x9ca78   /* lbDisplay.GraphicsScreenWidth, Height */
#define LBD_GHEIGHT  0x9ca7c
#define LAB_DRAW     0x59cf0   /* the vtable's thunk to LabPad::Draw */
#define COUNT_RIGHT  98        /* GUI: left of the window's right arrow */
#define COUNT_TOP    316       /* the row of the "80%" */

#define FONT_PCT     0x86bbc   /* the font state the creature's "80%" is drawn with */
#define FONT_DRAW    0x5f120   /* eax = font state, edx = x, ebx = y, ecx = text */
#define FONT_WIDTH   0x5ef70   /* eax = font state, edx = text: its width */
#define GWIN_SET     0x5ee60   /* graphics window: eax x, edx y, ebx w, ecx h */
#define LBD_GWIN     0x9ca80   /* lbDisplay.GraphicsWindowX, Y, Width, Height */

/* the palette colour nearest yellow at the brightness of colour c */
static uint8_t yellow_of(const unsigned char *pal, uint8_t c)
{
    int r = pal[3 * c], g = pal[3 * c + 1], b = pal[3 * c + 2];
    int l = r > g ? r : g;
    if (b > l) l = b;
    int want_r = l, want_g = l * 7 / 8;
    long best = -1;
    uint8_t bi = c;
    for (int i = 0; i < 256; i++) {
        int dr = pal[3 * i] - want_r, dg = pal[3 * i + 1] - want_g, db = pal[3 * i + 2];
        long d = (long)dr * dr + (long)dg * dg + 2L * db * db;
        if (best < 0 || d < best) { best = d; bi = (uint8_t)i; }
    }
    return bi;
}

/* n in the game's font of the "80%", right edge at x, in yellow: drawn,
 * then each pixel it changed turned to the yellow of its brightness */
static void put_count(int n, int right, int top)
{
    uint8_t *ws = (uint8_t *)(uintptr_t)D32(0x9ca5c);   /* lbDisplay.WScreen */
    int pitch = (int)D32(LBD_GWIDTH), h = (int)D32(LBD_GHEIGHT);
    if (!ws || pitch <= 0 || top + 16 > h || !D32(FONT_PCT)) return;
    static char t[8];
    snprintf(t, sizeof t, "%d", n);
    int w = (int)GAME_CALL(FONT_WIDTH, g_data_base + FONT_PCT, (uint32_t)(uintptr_t)t, 0, 0);
    int x0 = right - w;
    enum { BW = 44, BH = 16 };
    if (w <= 0 || w > 40 || x0 < 0 || x0 + BW > pitch) return;
    static uint8_t before[BH][BW];
    for (int y = 0; y < BH; y++) memcpy(before[y], ws + (top + y) * pitch + x0, BW);
    int32_t win[4];
    memcpy(win, DPTR(LBD_GWIN), sizeof win);
    GAME_CALL(GWIN_SET, 0, 0, (uint32_t)pitch, (uint32_t)h);
    GAME_CALL(FONT_DRAW, g_data_base + FONT_PCT, (uint32_t)x0, (uint32_t)top, (uint32_t)(uintptr_t)t);
    GAME_CALL(GWIN_SET, (uint32_t)win[0], (uint32_t)win[1], (uint32_t)win[2], (uint32_t)win[3]);
    unsigned char pal[768];
    LbPaletteGet(pal);
    uint8_t map[256], done[256];
    memset(done, 0, sizeof done);
    for (int y = 0; y < BH; y++) {
        uint8_t *row = ws + (top + y) * pitch + x0;
        for (int x = 0; x < BW; x++) {
            if (row[x] == before[y][x]) continue;
            uint8_t c = row[x];
            if (!done[c]) { map[c] = yellow_of(pal, c); done[c] = 1; }
            row[x] = map[c];
        }
    }
}

/* LabPad's draw (the vtable thunk, eax = the pad's base part): the game's,
 * then the count of the shown building */
uint32_t queue_lab_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t queue_lab_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint32_t r = wc_call(CODE(LAB_DRAW), a, d, b, c);
    uint32_t bp = D32(LABPAD + 4);
    if (!bp) return r;
    int bld = (int)((bp - (g_data_base + BLD_TABLE)) / BLD_SIZE);
    if (bld < 0 || bld >= NBLDS) return r;
    const uint8_t *bb = bld_at(bld);
    if (bb[24] != D8(LOCAL_PLAYER)) return r;
    int s = lab_slot(bld, 0);
    int count = (s >= 0 ? lq[s].n : 0) + bld_busy(bb);
    if (count) put_count(count, COUNT_RIGHT, COUNT_TOP);   /* being made + queued */
    return r;
}

/* `cmpb $0, disp32` (80 3d) of the data byte at code offset off */
static void check_cmpb(uint32_t off, uint32_t data)
{
    const uint8_t *c = (const uint8_t *)(uintptr_t)(g_code_base + off);
    uint32_t d;
    memcpy(&d, c + 2, 4);
    if (c[0] != 0x80 || c[1] != 0x3d || d != g_data_base + data || c[6] != 0)
        gw_fatal("queue: code at 0x%x differs - wrong GW.EXE version?", (unsigned)off);
}

/* --- the ghosts of queued buildings ---
 * The specialist pad's draw (0x5c490, called through the thunk 0x3860 in
 * the base part's vtable 0x11bc0 slot 2 at 0x11bc8; 0x11be0 is not used)
 * draws the building under the pointer with 0x5c780 (edx = the snapped map
 * position, x | y << 16; bl = the family's size, 0x4aa8; cl = the colour).
 * After it, each queued build of yours (packet 0x10, w1 0x0a, w2 the family
 * << 8, w3 x, +8 y: already snapped, 0x5d5fa) gets the same footprint, until
 * he starts building it (mode 9) or the queue is dropped (an order without
 * Shift); the one released last keeps it while he walks there. Drawn while
 * one of your specialists is selected (the pad is drawn only then). */
#define FOOTPRINT_DRAW 0x5c780
#define FAMILY_SIZE    0x4aa8
#define GHOST_COLOUR   0x86a4d   /* the footprint's colour where it can go */
#define PROJECT        0x55630   /* gw_mapxy_to_screenxy(&sx, &sy, x, y): view-relative, with the ground height */
#define PLAYER_RAMP    0xc0      /* + player * 16: the player's 16 shades, dark to light (MAIN.PAL;
                                    the radar's creature dot is shade 7, 0x13692) */
#define POINTER_MAP    0x6cd7c   /* the pointer's map position (x, y s16) */

#define SETUP_VECS     0xd8963   /* setup_vecs(screen, map, screen width, window width; stack height) */
#define MAP_LEFT       0x6cd8d   /* MapDisplay +0x1d: the map's left edge (u16) */
uint32_t wc_call5(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx, uint32_t s1);
uint32_t wc_call6(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx, uint32_t s1, uint32_t s2);

/* where an order sends him (x | y << 16), 0 = not a place (an action on a
 * thing) */
static uint32_t order_place(const uint8_t *p)
{
    if (!p) return 0;
    switch (p[10]) {
    case 0x03: return (uint16_t)pw(p, 0) | (uint32_t)(uint16_t)pw(p, 1) << 16;
    case 0x10: return (uint16_t)pw(p, 3) | (uint32_t)(uint16_t)pw(p, 4) << 16;
    case 0x12: return pw(p, 0) ? 0 : (uint16_t)pw(p, 1) | (uint32_t)(uint16_t)pw(p, 2) << 16;
    case 0x11: return (uint16_t)pw(p, 1) | (uint32_t)(uint16_t)pw(p, 2) << 16;
    }
    return 0;
}

/* the queue line ("rope", user's pick G of previews/path_designs.png):
 * one pixel in the player's colour (shade 5) over a shadow (shade 1), with
 * light glints (shade 10) travelling towards the target; a small diamond
 * at each place. Drawn straight into the frame after the map, not over the
 * side panel (x < leftEdge, y < 480). */
static uint8_t *rope_ws;
static int rope_pitch, rope_h, rope_left, rope_ramp;
static float rope_d, rope_phase;

/* The rope is drawn into a layer of its own (lbScreenView.lines, the
 * presenter puts it over the map and under the GUI layer), never into the
 * frame: the map redraws only what changed and keeps parts of the frame,
 * so pixels drawn there stayed behind. */
static uint8_t *lines_buf;
static uint8_t *lines_alpha;   /* each pixel's opacity: ropes solid, blueprints see-through */
static int lines_w, lines_h, lines_used;
#define BP_ALPHA 120           /* the blueprints' opacity, 47 % (user: more transparent than v0.9.61's every
                                  * other pixel solid); GWPORT_BLUEPRINT_ALPHA = 1..255 sets it */
static int bp_alpha = -1;

static void rope_px(int x, int y, int shade)
{
    if (x < 0 || y < 0 || x >= rope_pitch || y >= rope_h || (x < rope_left && y < 480)) return;
    rope_ws[y * rope_pitch + x] = (uint8_t)(rope_ramp + shade);
    lines_alpha[y * rope_pitch + x] = 255;
    lines_used = 1;
}

/* no lines layer (out of a level, or nothing drawn) */
static void lines_off(void)
{
    lbScreenView.lines = NULL;
}

static int rope_project(uint32_t xy, int *x, int *y)
{
    int32_t sx = 0, sy = 0;
    GAME_CALL(PROJECT, (uint32_t)(uintptr_t)&sx, (uint32_t)(uintptr_t)&sy, xy & 0x7fff, (xy >> 16) & 0x7fff);
    *x = sx + rope_left;
    *y = sy;
    return *x > -2000 && *x < 4000 && *y > -2000 && *y < 4000;
}

static void rope_begin(void)
{
    rope_pitch = (int)D32(LBD_GWIDTH);
    rope_h = (int)D32(LBD_GHEIGHT);
    if (!lines_buf || lines_w != rope_pitch || lines_h != rope_h) {
        free(lines_buf);
        free(lines_alpha);
        lines_buf = calloc((size_t)rope_pitch * rope_h, 1);
        lines_alpha = calloc((size_t)rope_pitch * rope_h, 1);
        if (!lines_alpha) { free(lines_buf); lines_buf = NULL; }
        lines_w = lines_buf ? rope_pitch : 0;
        lines_h = lines_buf ? rope_h : 0;
    } else if (lines_used)
        memset(lines_buf, 0, (size_t)lines_w * lines_h);   /* the alpha only counts where an index is */
    lines_used = 0;
    rope_ws = lines_buf;
    rope_left = *(const uint16_t *)DPTR(MAP_LEFT);
    rope_ramp = PLAYER_RAMP + (D8(LOCAL_PLAYER) & 3) * 16;
    rope_phase = (float)(GetTickCount() % 100000u) * 0.02f;   /* 20 pixels a second */
}

/* from one map place to another over the ground: a point every 1/8 tile
 * projected with its height (the terrain is not flat), joined on screen */
#define ROPE_PTS 2048
static void rope_line(uint32_t from, uint32_t to)
{
    static int px[ROPE_PTS], py[ROPE_PTS];
    if (!rope_ws || !from || !to || from == to) return;
    /* the map wraps every 128 tiles (32768 units), and orders past its edge
     * carry x or y above 32767 (user: lines broken near the edge): the
     * short way round, each point back on the map */
    int32_t ax = (int32_t)(from & 0x7fff), ay = (int32_t)((from >> 16) & 0x7fff);
    int32_t bx = (int32_t)(to & 0x7fff), by = (int32_t)((to >> 16) & 0x7fff);
    int32_t dx = ((bx - ax) & 0x7fff), dy = ((by - ay) & 0x7fff);
    if (dx >= 0x4000) dx -= 0x8000;
    if (dy >= 0x4000) dy -= 0x8000;
    int n = (int)(sqrtf((float)dx * dx + (float)dy * dy) / 32.0f) + 1;   /* 32 = 1/8 tile */
    if (n >= ROPE_PTS) n = ROPE_PTS - 1;
    for (int k = 0; k <= n; k++) {
        uint32_t xy = (uint32_t)((ax + dx * k / n) & 0x7fff) | (uint32_t)((ay + dy * k / n) & 0x7fff) << 16;
        if (!rope_project(xy, &px[k], &py[k])) return;
    }
    for (int pass = 0; pass < 2; pass++) {
        float d = rope_d;
        for (int k = 0; k < n; k++) {
            float sx = (float)(px[k + 1] - px[k]), sy = (float)(py[k + 1] - py[k]);
            float len = sqrtf(sx * sx + sy * sy);
            int steps = (int)(len * 2) + 1;
            for (int m = 0; m <= steps; m++) {
                float t = (float)m / (float)steps;
                int x = (int)lroundf((float)px[k] + sx * t), y = (int)lroundf((float)py[k] + sy * t);
                if (!pass) { rope_px(x, y + 1, 1); continue; }
                float g = fmodf(d + len * t - rope_phase, 10.0f);
                if (g < 0) g += 10.0f;
                rope_px(x, y, g < 2.0f ? 10 : 5);
            }
            d += len;
        }
        if (pass) rope_d = d;
    }
}

/* the diamond at a place: 11 x 5, over its shadow */
static void rope_marker(uint32_t xy)
{
    int x, y;
    if (!rope_ws || !xy || !rope_project(xy, &x, &y)) return;
    for (int i = -5; i <= 5; i++) {
        int h = (5 - abs(i)) / 2;
        rope_px(x + i, y + h + 1, 1);
    }
    for (int i = -5; i <= 5; i++) {
        int h = (5 - abs(i)) / 2;
        rope_px(x + i, y - h, 10);
        rope_px(x + i, y + h, 10);
    }
}

/* with Shift held, the selected specialist's queue as the rope line
 * (rope_line): from him to his current place (the order he was given last, until
 * he starts building there or stands idle), through each queued place in
 * order, on to the pointer while a building or zone is armed */
static uint32_t thing_pos(const uint8_t *t)
{
    uint32_t at;
    memcpy(&at, t + 7, 4);                  /* Thing +7 x, +9 y; bit 15 a flag */
    return at & 0x7fff7fff;
}

/* a unit's path: from it to its current place, then each queued place;
 * returns the last place */
static uint32_t path_lines(uint32_t at, uint32_t cur, uint8_t (*pk)[PK], int n)
{
    rope_d = 0;
    if (cur) { rope_line(at, cur); rope_marker(cur); at = cur; }
    for (int j = 0; j < n; j++) {
        uint32_t t = order_place(pk[j]);
        rope_line(at, t);
        rope_marker(t);
        if (t) at = t;
    }
    return at;
}

static void queue_lines(int i)
{
    const uint8_t *s = spec_at(i);
    uint32_t at = path_lines(thing_pos(s), sq[i].cur_on ? order_place(sq[i].cur) : 0, sq[i].pk, sq[i].n);
    /* on to the pointer only with a building or plant zone armed (its
     * ghost there): the list is his, a row picked, +0x50 bit 0 */
    const uint8_t *l = (const uint8_t *)DPTR(ORDER_LIST);
    int armed = *(const uint32_t *)l == (uint32_t)(uintptr_t)s && l[4] <= 1
                && (int8_t)l[9 + l[4]] >= 0 && (l[0x50] & 1);
    if (armed && (sq[i].n || sq[i].cur_on)) rope_line(at, D32(POINTER_MAP));
}

/* the footprint's triangles draw through the polygon vectors; the ghost
 * at the pointer sets them up (0x5cbce), so without it (no building armed)
 * they had another origin: the same setup first */
static void footprint_setup(void)
{
    uint32_t left = *(const uint16_t *)DPTR(MAP_LEFT);
    wc_call5(CODE(SETUP_VECS), D32(0x9ca5c) + left, 0, 0, D32(LBD_GWIDTH) - left, D32(LBD_GHEIGHT));
}

/* --- blueprints (v0.9.61; user: a queued building as the building itself,
 * blue, like a blueprint still to be built) ---
 * A building draws with StaticThing::Draw (0x5ed40, vtable slot 9): its
 * family's anim table (data 0x156d0[family], set by slot 24 0x29d20),
 * anim +0x19 (a finished building: stage + 1, so 1 for the first stage;
 * 0x2c7b3), frame +0x1b; 10 bytes an anim (+0 the frames), 14 bytes a
 * frame. Building::Draw (0x289e0, slot 6) then calls 0x819c0(eax x, edx y
 * view-relative in the graphics window, ebx the frame, cl the owner's
 * colour base 0xc0 + owner * 16) with draw flags 0x9cab8 = 0. Here: the
 * frame is saved, each queued building drawn that way, every pixel it
 * changed goes into the lines layer as the blue of its brightness, at
 * BP_ALPHA opacity (v0.9.69; before, every other pixel solid), and the
 * frame is put back. */
#define BLD_ANIMS    0x156d0   /* building family -> its anim table */
#define SPRITE_DRAW  0x819c0
#define GWIN_SPRITE  0x86338   /* graphics window: eax x, edx y, ebx w, ecx h */
#define DRAW_FLAGS   0x9cab8   /* u16 */
#define DRAW_OWNER   0x1741c   /* the owner of the thing being drawn (DrawMapSprites) */
#define BP_MAX       64
static uint32_t bp_pos[BP_MAX];
static uint8_t bp_fam[BP_MAX];
static int bp_n;

/* the palette colour nearest a blueprint blue at the brightness of c */
static uint8_t blue_of(const unsigned char *pal, uint8_t c)
{
    int r = pal[3 * c], g = pal[3 * c + 1], b = pal[3 * c + 2];
    int l = (r * 3 + g * 6 + b) / 10 + 8;
    if (l > 63) l = 63;
    int want_r = l * 3 / 10, want_g = l * 6 / 10, want_b = l;
    long best = -1;
    uint8_t bi = c;
    for (int i = 1; i < 256; i++) {
        int dr = pal[3 * i] - want_r, dg = pal[3 * i + 1] - want_g, db = pal[3 * i + 2] - want_b;
        long d = 2L * dr * dr + (long)dg * dg + 3L * db * db;
        if (best < 0 || d < best) { best = d; bi = (uint8_t)i; }
    }
    return bi;
}

static void blueprints(void)
{
    uint8_t *ws = (uint8_t *)(uintptr_t)D32(0x9ca5c);
    int pitch = (int)D32(LBD_GWIDTH), h = (int)D32(LBD_GHEIGHT);
    int left = *(const uint16_t *)DPTR(MAP_LEFT);
    if (!bp_n || !ws || !lines_buf || pitch != lines_w || h != lines_h || left >= pitch) { bp_n = 0; return; }
    static uint8_t *before;
    static size_t before_n;
    size_t n = (size_t)pitch * h;
    if (before_n < n) { free(before); before = malloc(n); before_n = before ? n : 0; }
    if (!before) { bp_n = 0; return; }
    memcpy(before, ws, n);
    int32_t win[4];
    memcpy(win, DPTR(LBD_GWIN), sizeof win);
    uint16_t flags = *(uint16_t *)DPTR(DRAW_FLAGS);
    uint8_t owner = D8(DRAW_OWNER);
    GAME_CALL(GWIN_SPRITE, (uint32_t)left, 0, (uint32_t)(pitch - left), (uint32_t)h);
    *(uint16_t *)DPTR(DRAW_FLAGS) = 0;
    D8(DRAW_OWNER) = D8(LOCAL_PLAYER);
    uint32_t remap = PLAYER_RAMP + (D8(LOCAL_PLAYER) & 3) * 16u;
    for (int k = 0; k < bp_n; k++) {
        uint32_t tbl = D32(BLD_ANIMS + bp_fam[k] * 4u);
        if (!tbl) continue;
        uint32_t frames = *(const uint32_t *)(uintptr_t)(tbl + 10);   /* anim 1: the first stage, built */
        if (!frames) continue;
        int32_t sx = 0, sy = 0;
        GAME_CALL(PROJECT, (uint32_t)(uintptr_t)&sx, (uint32_t)(uintptr_t)&sy, bp_pos[k] & 0x7fff, (bp_pos[k] >> 16) & 0x7fff);
        if (sx < -400 || sx > pitch + 400 || sy < -400 || sy > h + 400) continue;
        GAME_CALL(SPRITE_DRAW, (uint32_t)sx, (uint32_t)sy, frames, remap);
    }
    *(uint16_t *)DPTR(DRAW_FLAGS) = flags;
    D8(DRAW_OWNER) = owner;
    GAME_CALL(GWIN_SPRITE, (uint32_t)win[0], (uint32_t)win[1], (uint32_t)win[2], (uint32_t)win[3]);
    unsigned char pal[768];
    LbPaletteGet(pal);
    static uint8_t map[256], done[256];
    memset(done, 0, sizeof done);
    if (bp_alpha < 0) {
        const char *e = getenv("GWPORT_BLUEPRINT_ALPHA");
        bp_alpha = e && atoi(e) >= 1 && atoi(e) <= 255 ? atoi(e) : BP_ALPHA;
    }
    for (int y = 0; y < h; y++) {
        const uint8_t *a = before + (size_t)y * pitch;
        const uint8_t *b = ws + (size_t)y * pitch;
        uint8_t *l = lines_buf + (size_t)y * pitch, *la = lines_alpha + (size_t)y * pitch;
        for (int x = (y < 480 ? left : 0); x < pitch; x++) {
            if (a[x] == b[x]) continue;
            uint8_t c = b[x];
            if (!done[c]) { map[c] = blue_of(pal, c); done[c] = 1; }
            l[x] = map[c];
            la[x] = (uint8_t)bp_alpha;
            lines_used = 1;
        }
    }
    memcpy(ws, before, n);
    bp_n = 0;
}

/* specialist i's queued builds (and the current one) as footprints */
static void footprints(int i)
{
    for (int j = -1; j < sq[i].n; j++) {
        if (j < 0 && !sq[i].cur_on) continue;
        const uint8_t *p = j < 0 ? sq[i].cur : sq[i].pk[j];
        if (p[10] != 0x10 || p[2] != 0x0a) continue;
        uint8_t fam = p[5];
        if (fam > 13) continue;                 /* 0x0e: on a thing */
        uint32_t pos = (uint16_t)pw(p, 3) | (uint32_t)(uint16_t)pw(p, 4) << 16;
        GAME_CALL(FOOTPRINT_DRAW, 0, pos, D8(FAMILY_SIZE + fam), D8(GHOST_COLOUR));
        if (bp_n < BP_MAX) { bp_pos[bp_n] = pos; bp_fam[bp_n++] = fam; }
    }
}


/* er_hooks.c er_MapDraw, after the map: with Shift held, the path of each
 * selected unit of yours (the selected specialist or creature, or the box
 * group's members) and of the one under the pointer: from it to its current place and each queued place;
 * the selected specialist's on to the pointer while a building is armed.
 * Also ends the current places that are done. */
static int cre_index(uint32_t t)
{
    if (t < g_data_base + CRE_TABLE || t >= g_data_base + CRE_TABLE + NCRES * CRE_SIZE) return -1;
    return (int)((t - (g_data_base + CRE_TABLE)) / CRE_SIZE);
}
static void cre_lines(int c)
{
    if (!my_cre(c)) return;
    int k = cq_slot(c, 0);
    if (k >= 0 || cre_cur[c])
        path_lines(thing_pos(cre_at(c)), cre_cur[c], k >= 0 ? cq[k].pk : NULL, k >= 0 ? cq[k].n : 0);
}
static void map_lines(uint32_t sel, uint32_t hover);
void queue_map_lines(void);
void queue_map_lines(void)
{
    if (D32(CUR_IFC) != g_data_base + IFC_LEVEL) { lines_off(); return; }
    rope_begin();   /* the lines layer, cleared: blueprints and ropes */
    uint32_t turn = D32(GAME_TURN), sel = D32(SELECTED_THING), hover = D32(MD_HOVER);
    for (int i = 0; i < NSPECS; i++) {
        if (!my_spec(i)) { sq[i].cur_on = 0; continue; }
        int mode = spec_at(i)[0x55];
        if (sq[i].cur_on && (mode == 9 || mode == 3 || mode == 4 || (mode == 1 && turn - sq[i].sent > 30)))
            sq[i].cur_on = 0;
    }
    for (int c = 0; c < NCRES; c++) {
        if (!cre_cur[c]) continue;
        if (!my_cre(c) || (!cre_busy(c) && turn - cre_sent[c] > 30)) cre_cur[c] = 0;
    }
    /* the queued buildings' ghosts: every specialist's while one of yours
     * is selected, else the one under the pointer's and the box group's;
     * the side panel (x < leftEdge, y < 480) is kept as it was */
    int all = own_spec_selected(), set = 0;
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)D8(LOCAL_PLAYER) * PLAYER_SIZE);
    static uint8_t *panel;
    static uint32_t panel_size;
    uint32_t left = *(const uint16_t *)DPTR(MAP_LEFT), pitch = D32(LBD_GWIDTH), rows = D32(LBD_GHEIGHT);
    uint8_t *ws = (uint8_t *)(uintptr_t)D32(0x9ca5c);
    if (rows > 480) rows = 480;
    for (int i = 0; i < NSPECS; i++) {
        if (!my_spec(i) || (!sq[i].n && !sq[i].cur_on)) continue;
        int on = all || (uint32_t)(uintptr_t)spec_at(i) == hover;
        for (int b = 0; b < 5 && !sel && !on; b++)
            on = (D8(GROUP_SPEC_BITS) & (1 << b)) && (int8_t)pl[4 + b] == i;
        if (!on) continue;
        if (!set++) {
            footprint_setup();
            if (ws && left && left < pitch) {
                if (panel_size < left * rows) { free(panel); panel = malloc(left * rows); panel_size = panel ? left * rows : 0; }
                for (uint32_t y = 0; panel && y < rows; y++) memcpy(panel + y * left, ws + y * pitch, left);
            }
        }
        footprints(i);
    }
    if (set && ws && panel && left && left < pitch && panel_size >= left * rows)
        for (uint32_t y = 0; y < rows; y++) memcpy(ws + y * pitch, panel + y * left, left);
    blueprints();
    if (shift_held()) map_lines(sel, hover);
    if (lines_used && lines_buf) {
        lbScreenView.lines = lines_buf;
        lbScreenView.lines_alpha = lines_alpha;
        lbScreenView.lines_w = lines_w;
        lbScreenView.lines_h = lines_h;
    } else
        lines_off();
}

static void map_lines(uint32_t sel, uint32_t hover)
{
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)D8(LOCAL_PLAYER) * PLAYER_SIZE);
    for (int i = 0; i < NSPECS; i++) {
        if (!my_spec(i)) continue;
        int on = (uint32_t)(uintptr_t)spec_at(i) == sel;
        for (int b = 0; b < 5 && !sel && !on; b++)
            on = (D8(GROUP_SPEC_BITS) & (1 << b)) && (int8_t)pl[4 + b] == i;
        if (on) queue_lines(i);
        else if ((uint32_t)(uintptr_t)spec_at(i) == hover && (sq[i].n || sq[i].cur_on)) queue_lines(i);
    }
    int hc = cre_index(hover), hc_done = 0;
    if (sel) {
        int c = cre_index(sel);
        if (c >= 0) { cre_lines(c); hc_done = c == hc; }
    } else {
        const int16_t *list = (const int16_t *)DPTR(GROUP_SELECT + 4);
        for (int j = 0; j < D16(GROUP_COUNT) && j < NCRES; j++) {
            if (list[j] < 0 || list[j] >= NCRES) continue;
            cre_lines(list[j]);
            if (list[j] == hc) hc_done = 1;
        }
    }
    if (hc >= 0 && !hc_done) cre_lines(hc);
}

/* hook.c: LabPad's draw slot, the Shift tests */
void queue_install(void);
void queue_install(void)
{
    extern char qj_hover[], qj_footprint[], qj_engineer[];
    check_cmpb(0x68ef4, 0x9cb1a);
    qj_hover_a = g_code_base + 0x690b8;
    qj_hover_b = g_code_base + 0x68f0a;
    hook_jump(0x68ef4, qj_hover, NULL, 0);
    check_cmpb(0x5d32e, SPEC_BUSY);
    qj_footprint_a = g_code_base + 0x5d337;
    qj_footprint_b = g_code_base + 0x5d369;
    hook_jump(0x5d32e, qj_footprint, NULL, 0);
    extern char qj_ghost[];
    check_cmpb(0x5c4d2, SPEC_BUSY);
    qj_ghost_a = g_code_base + 0x5c4df;
    qj_ghost_b = g_code_base + 0x5c76b;
    hook_jump(0x5c4d2, qj_ghost, NULL, 0);
    static const uint8_t eng[] = {0x80, 0xb8, 0x82, 0x00, 0x00, 0x00, 0x00, 0x74, 0x0c};   /* cmpb $0, 0x82(%eax); je */
    qj_engineer_a = g_code_base + 0x2d672;
    qj_engineer_b = g_code_base + 0x2db45;
    hook_jump(0x2d65d, qj_engineer, eng, sizeof eng);
    extern char wct_queue_lab_draw[];
    uint32_t *slot = (uint32_t *)DPTR(0x11dc4 + 8);
    if (*slot != (uint32_t)(uintptr_t)CODE(LAB_DRAW))
        gw_fatal("queue: LabPad vtable slot 2 is 0x%x, not 0x59cf0", *slot);
    *slot = (uint32_t)(uintptr_t)wct_queue_lab_draw;
}

/* each turn, our turn record empty: the next queued order whose unit is
 * free goes in it (one a turn); 1 = one went */
/* a queued packet into our turn record; a group packet's creature list is
 * its one creature (static: the turn reads it after we return) */
static int16_t rel_list[NCRES];
static void put_rec(uint8_t *rec, const uint8_t *q)
{
    memcpy(rec, q, 11);
    if (rec[10] == 0x12) {
        memcpy(rel_list, q + 11, 2);
        D32(GROUP_LIST) = (uint32_t)(uintptr_t)rel_list;
    }
}

/* the group step of a queued order (0 = not part of a split group order) */
static uint16_t step_of(const uint8_t *q) { uint16_t t; memcpy(&t, q + 13, 2); return q[10] == 0x12 ? t : 0; }

static int spec_ready(int i, uint32_t turn)
{
    return sq[i].n && sq[i].idle >= IDLE_TURNS && turn - sq[i].sent >= IDLE_TURNS;
}
static int cre_ready(int k, uint32_t turn)
{
    return cq[k].n && cq[k].idle >= IDLE_TURNS && turn - cq[k].sent >= IDLE_TURNS;
}

static void spec_pop(int i, uint32_t turn)
{
    memmove(sq[i].pk[0], sq[i].pk[1], (size_t)(sq[i].n - 1) * PK);
    sq[i].n--;
    sq[i].sent = turn;
    sq[i].idle = 0;
}
static void cre_pop(int k, uint32_t turn)
{
    cre_cur[cq[k].cre] = order_place(cq[k].pk[0]);
    memmove(cq[k].pk[0], cq[k].pk[1], (size_t)(cq[k].n - 1) * PK);
    cq[k].n--;
    cq[k].sent = cre_sent[cq[k].cre] = turn;
    cq[k].idle = 0;
}

/* a group step going out: every other member that is free now and whose
 * next order is the same step goes with it, in the same packet (its
 * creatures in the list, its specialists' bits in the mask) */
static void merge_group(uint8_t *rec, uint16_t step, uint32_t turn)
{
    int mb = pw(rec, 0) ? 9 : 8, cnt = pw(rec, 3), joined = 0;
    for (int i = 0; i < NSPECS; i++) {
        if (!spec_ready(i, turn) || step_of(sq[i].pk[0]) != step) continue;
        rec[mb] |= sq[i].pk[0][mb];
        spec_pop(i, turn);
        set_current(i, rec);
        joined++;
    }
    for (int k = 0; k < CQ_MAX && cnt < NCRES; k++) {
        if (!cre_ready(k, turn) || step_of(cq[k].pk[0]) != step) continue;
        memcpy(&rel_list[cnt++], cq[k].pk[0] + 11, 2);
        cre_pop(k, turn);
        joined++;
    }
    if (!joined) return;
    int16_t c = (int16_t)cnt;
    memcpy(rec + 6, &c, 2);
    gw_log("queue: %d more members joined the group order (%d creatures, specialists 0x%02x)", joined, cnt, rec[mb]);
}

/* a group step goes out when all its members waiting on it are free, or
 * GROUP_WAIT turns after the first was (one stuck member does not hold the
 * rest for ever); orders not from a group always */
static struct { uint16_t step; uint32_t since; } step_wait[32];
/* GWPORT_GROUP_QUEUE=stagger (the launcher's Group queue): no waiting, each
 * member goes on when it is free (members free in the same turn still go together) */
static int group_stagger(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("GWPORT_GROUP_QUEUE"); v = e && !_stricmp(e, "stagger"); }
    return v;
}
static int step_due(uint16_t step, uint32_t turn)
{
    if (!step || group_stagger()) return 1;
    int all = 1;
    for (int i = 0; i < NSPECS && all; i++)
        if (sq[i].n && step_of(sq[i].pk[0]) == step && !spec_ready(i, turn)) all = 0;
    for (int k = 0; k < CQ_MAX && all; k++)
        if (cq[k].n && step_of(cq[k].pk[0]) == step && !cre_ready(k, turn)) all = 0;
    int w = step % 32;
    if (step_wait[w].step != step) { step_wait[w].step = step; step_wait[w].since = turn; }
    if (all) return 1;
    return turn - step_wait[w].since >= GROUP_WAIT;
}

int queue_release(uint8_t *rec);
int queue_release(uint8_t *rec)
{
    uint32_t turn = D32(GAME_TURN);
    uint8_t me = D8(LOCAL_PLAYER);
    int done = 0;
    for (int i = 0; i < NSPECS; i++) {     /* who is free this turn */
        if (!sq[i].n) continue;
        const uint8_t *s = spec_at(i);
        if (!my_spec(i) || s[0x55] == 4 || s[0x55] == 3) { sq[i].n = 0; continue; }
        sq[i].idle = s[0x55] == 1 ? sq[i].idle + 1 : 0;
    }
    for (int k = 0; k < CQ_MAX; k++) {
        if (!cq[k].n) continue;
        if (!my_cre(cq[k].cre)) { cq[k].n = 0; continue; }
        cq[k].idle = cre_busy(cq[k].cre) ? 0 : cq[k].idle + 1;
    }
    for (int i = 0; i < NSPECS && !done; i++) {
        if (!spec_ready(i, turn) || !step_due(step_of(sq[i].pk[0]), turn)) continue;
        put_rec(rec, sq[i].pk[0]);
        uint16_t step = step_of(sq[i].pk[0]);
        spec_pop(i, turn);
        set_current(i, rec);
        done = 1;
        gw_log("queue: spec %d: next order 0x%02x sent, %d waiting", i, rec[10], sq[i].n);
        if (step) merge_group(rec, step, turn);
    }
    for (int k = 0; k < CQ_MAX && !done; k++) {
        if (!cre_ready(k, turn) || !step_due(step_of(cq[k].pk[0]), turn)) continue;
        put_rec(rec, cq[k].pk[0]);
        uint16_t step = step_of(cq[k].pk[0]);
        int c = cq[k].cre;
        cre_pop(k, turn);
        done = 1;
        gw_log("queue: creature %d: next order 0x%02x sent, %d waiting", c, rec[10], cq[k].n);
        if (step) merge_group(rec, step, turn);
    }
    for (int i = 0; i < 16; i++) {
        if (!lq[i].n) continue;
        const uint8_t *b = bld_at(lq[i].bld);
        if (b[6] != 4 || b[24] != me) { lq[i].n = 0; continue; }
        if (done || bld_busy(b) || !bld_ready(b) || turn - lq[i].sent < IDLE_TURNS) continue;
        int sp = lq[i].species[0];
        const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)me * PLAYER_SIZE);
        int32_t have = (int32_t)(*(const uint32_t *)(pl + 0x4a3) + *(const uint32_t *)(pl + 0x4a7));
        if (have < (int32_t)D32(SPECIES_COST + (uint32_t)sp * 45)) continue;   /* wait for the GOOP */
        int16_t w[3] = {(int16_t)sp, lq[i].bld, 1};
        memset(rec, 0, 11);
        memcpy(rec, w, 6);
        rec[10] = 0x0c;
        memmove(lq[i].species, lq[i].species + 1, LAB_MAX - 1);
        lq[i].n--;
        lq[i].sent = turn;
        done = 1;
        gw_log("queue: building %d: next creature (species %d) started, %d queued", lq[i].bld, sp, lq[i].n);
    }
    return done;
}

/* a level left or loaded: nothing waits */
void queue_reset(void);
void queue_reset(void)
{
    for (int i = 0; i < NSPECS; i++) sq[i].n = sq[i].cur_on = 0;
    memset(cre_cur, 0, sizeof cre_cur);
    for (int i = 0; i < 16; i++) lq[i].n = 0;
    for (int k = 0; k < CQ_MAX; k++) cq[k].n = 0;
}

/* debug `queue` */
void queue_show(void (*out)(const char *fmt, ...));
void queue_show(void (*out)(const char *fmt, ...))
{
    int any = 0;
    for (int i = 0; i < NSPECS; i++) {
        if (!sq[i].n) continue;
        any = 1;
        out("queue: spec %d (mode %d): %d orders", i, spec_at(i)[0x55], sq[i].n);
        for (int k = 0; k < sq[i].n; k++) {
            const uint8_t *p = sq[i].pk[k];
            out("queue:   0x%02x  %d %d %d %d  +8 %02x %02x", p[10], pw(p, 0), pw(p, 1), pw(p, 2), pw(p, 3), p[8], p[9]);
        }
    }
    for (int k = 0; k < CQ_MAX; k++) {
        if (!cq[k].n) continue;
        any = 1;
        out("queue: creature %d (%s): %d orders", cq[k].cre, cre_busy(cq[k].cre) ? "on an order" : "free", cq[k].n);
        for (int j = 0; j < cq[k].n; j++) {
            const uint8_t *p = cq[k].pk[j];
            out("queue:   0x%02x  %d %d %d %d  +8 %02x %02x", p[10], pw(p, 0), pw(p, 1), pw(p, 2), pw(p, 3), p[8], p[9]);
        }
    }
    for (int i = 0; i < 16; i++) {
        if (!lq[i].n) continue;
        any = 1;
        char sp[40] = "";
        for (int k = 0; k < lq[i].n; k++) snprintf(sp + strlen(sp), sizeof sp - strlen(sp), " %d", lq[i].species[k]);
        out("queue: building %d (%s): species%s", lq[i].bld, bld_busy(bld_at(lq[i].bld)) ? "making" : "free", sp);
    }
    if (!any) out("queue: empty");
}
