/* Specialist info in the side panel (GOALS "Specialist and plant info").
 *
 * The specialist's box under the panel (x 84, y 382, 78 x 21: the pad drawer
 * at 0x5cf90) shows sprintf("%s\n%s", name, class) (format at data 0xdfdb)
 * drawn by the font renderer 0x5f120 at 0x5d010. A third line is added: his
 * speed. PlSpec::MaxMoveSpeed (0x2ec70) is specRaceData[race].speed (data
 * 0x47b0, 16 bytes a race: speed, sight range, max ability, max strength;
 * GWRecomp misc.hpp SpecRaceData) by the race at Specialist +0x15 alone:
 * Earthling 960, Saurian 576, Bohemian 1088, Schnozzoid 832. Shown / 64
 * (15, 9, 17, 13).
 *
 * The crew portraits' tooltips ("Jeff: 49%\nEngineer", sprintf of format
 * 0xdefc / 0xdf08 with the Specialist, his ability and class name, at
 * 0x577d9 / 0x578cf, then 0x518b0) get his race, the race's trait from the
 * manual and its Monolith limits (max ability and strength, the same table):
 * "Bohemian: creatures leave them be, heal faster\nMax ability 75%,
 * strength 65%".
 *
 * The plants' help texts (help mode, a click on a plant; topics 44..55, the
 * title / text pointer pairs at data 0x15148 + 8 (topic - 1), filled when
 * the texts load) get their spread from the species table (PSpecies, data
 * 0x4848, 32 bytes: name[16], terrain[8], +0x18 seedTime, +0x19 range,
 * +0x1a maxNeighbours, +0x1b lifeSpan): a plant seeds when its age is a
 * multiple of seedTime, `range` random steps away (Plant::Update 0x47301). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hook.h"
#include "trap.h"

#define SPEC_BOX_DRAW  0x5d010   /* call 0x5f120 in the specialist pad's drawer */
#define SELECTED_THING 0x17434   /* Thing *: +6 kind (3 specialist), PlSpec +0xc0 -> Specialist */
#define SPEC_RACE_DATA 0x47b0
#define BOX_H          24

uint32_t specinfo_box_text(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t specinfo_box_text(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    const uint8_t *sel = (const uint8_t *)(uintptr_t)D32(SELECTED_THING);
    const char *t = (const char *)(uintptr_t)c;
    if (sel && sel[6] == 3 && t) {
        const uint8_t *sp = (const uint8_t *)(uintptr_t)*(const uint32_t *)(sel + 0xc0);
        int race = sp ? (int8_t)sp[0x15] : -1;
        if (race >= 0 && race < 4) {
            static char text[96];
            int32_t speed = (int32_t)D32(SPEC_RACE_DATA + 16 * (uint32_t)race);
            snprintf(text, sizeof text, "%.60s\nSPEED %ld", t, (long)(speed / 64));
            c = (uint32_t)(uintptr_t)text;
        }
    }
    return GAME_CALL(0x5f120, a, d, b, c);
}

static const char *const race_names[4] = {"Earthling", "Saurian", "Bohemian", "Schnozzoid"};
static const char *const race_traits[4] = {
    "good at research; creatures attack them",
    "tough; creatures attack them",
    "creatures leave them be; heal faster",
    "cloaking device, hard to see",
};

/* the game's sprintf (0x86b23, cdecl) for the crew tooltips */
int specinfo_tip(char *buf, const char *fmt, const uint8_t *spec, int ability, const char *cls);
int specinfo_tip(char *buf, const char *fmt, const uint8_t *spec, int ability, const char *cls)
{
    (void)fmt;
    int race = (int8_t)spec[0x15];
    if (race < 0 || race > 3)
        return sprintf(buf, "%s: %d%%\n%s", (const char *)spec, ability, cls);
    const int32_t *rd = (const int32_t *)DPTR(SPEC_RACE_DATA + 16 * (uint32_t)race);
    return sprintf(buf, "%s: %d%%\n%s\n%s: %s\nMax ability %ld%%, strength %ld%%", (const char *)spec, ability, cls,
                   race_names[race], race_traits[race], (long)rd[2], (long)rd[3]);
}

/* The tooltip routine 0x518b0 makes its box 24 px tall when the text has a
 * newline, else 12 (`mov $0x18, eax` at 0x51917): two lines at most. For
 * the crew tooltips the immediate is 12 per line during the call. */
#define TIP_HEIGHT_IMM 0x51918
/* Padding (user: 3 px on every side, inside the 1 px border): the text at
 * box + 4 (was x + 2, y + 1), the width text + 8 (was + 5), the height
 * 10 px a line (the 9 px font's pitch; capitals 7 px) + 5 (was 12 / 24). */
#define TIP_PAD 3
#define TIP_H(n) (10u * (uint32_t)(n) + 2u * TIP_PAD - 1u)
uint32_t specinfo_tip_show(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t specinfo_tip_show(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    int lines = 1;
    for (const char *p = (const char *)(uintptr_t)b; p && *p; p++) lines += *p == '\n';
    uint32_t *imm = (uint32_t *)CODE(TIP_HEIGHT_IMM);
    if (lines > 2) *imm = TIP_H(lines);
    uint32_t r = GAME_CALL(0x518b0, a, d, b, c);
    *imm = TIP_H(2);
    return r;
}

/* ...and its width is the text's (0x5ef70 at 0x51961), which counts every
 * line in one: the widest line instead, for every tooltip. */
uint32_t specinfo_tip_width(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t specinfo_tip_width(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    const char *t = (const char *)(uintptr_t)d;
    if (!t || !strchr(t, '\n')) return GAME_CALL(0x5ef70, a, d, b, c);
    uint32_t best = 0;
    while (*t) {
        char line[160];
        size_t n = strcspn(t, "\n");
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, t, n);
        line[n] = 0;
        uint32_t w = GAME_CALL(0x5ef70, a, (uint32_t)(uintptr_t)line, b, c);
        if (w > best) best = w;
        t += strcspn(t, "\n");
        if (*t) t++;
    }
    return best;
}

#define HELP_TEXTS     0x15148
#define PLANT_TOPIC0   44          /* Terrinium Bulb; the 12 species in order */
#define PSPECIES       0x4848
#define PSPECIES_SIZE  32

void specinfo_poll(void);
void specinfo_poll(void)
{
    static char *mine[12];
    for (int i = 0; i < 12; i++) {
        uint32_t *tp = (uint32_t *)DPTR(HELP_TEXTS + 8 * (uint32_t)(PLANT_TOPIC0 - 1 + i) + 4);
        const char *t = (const char *)(uintptr_t)*tp;
        if (!t || t == mine[i]) continue;   /* not loaded yet, or done */
        const uint8_t *ps = DPTR(PSPECIES + PSPECIES_SIZE * (uint32_t)i);
        size_t n = strlen(t) + 120;
        char *c = realloc(mine[i], n);
        if (!c) continue;
        snprintf(c, n, "%s\nSPREAD: SEEDS EVERY %d GROWTH STAGES, UP TO %d %s AWAY. LIFESPAN %d STAGES.",
                 t, ps[0x18], ps[0x19], ps[0x19] == 1 ? "TILE" : "TILES", ps[0x1b]);
        mine[i] = c;
        *tp = (uint32_t)(uintptr_t)c;
    }
}

void specinfo_install(void);
void specinfo_install(void)
{
    extern char wct_specinfo_box_text[];
    hook_call(SPEC_BOX_DRAW, wct_specinfo_box_text, 0x5f120);
    extern char wcs_specinfo_tip[];
    hook_call(0x577d9, wcs_specinfo_tip, 0x86b23);
    hook_call(0x578cf, wcs_specinfo_tip, 0x86b23);
    /* the tooltip's padding (see TIP_PAD) */
    static const struct { uint32_t off; uint8_t old[3], new_[3]; int n; } pad[] = {
        {0x51966, {0x05, 0x05, 0x00}, {0x05, 2 + 2 * TIP_PAD, 0x00}, 3},   /* add $5, eax (imm32): the width */
        {0x51a87, {0x83, 0xc2, 0x02}, {0x83, 0xc2, 1 + TIP_PAD}, 3},      /* add $2, edx: text x */
        {0x51a81, {0x31, 0xc0, 0x43}, {0x83, 0xc3, 1 + TIP_PAD}, 3},      /* xor eax,eax; inc ebx -> add $4, ebx: text y
                                                                              (eax's upper bytes are 0 already, 0x51a70) */
    };
    for (unsigned i = 0; i < sizeof pad / sizeof pad[0]; i++) {
        uint8_t *q = (uint8_t *)CODE(pad[i].off);
        if (memcmp(q, pad[i].old, (size_t)pad[i].n)) gw_fatal("specinfo: tooltip code at %06x differs", pad[i].off);
        memcpy(q, pad[i].new_, (size_t)pad[i].n);
    }
    if (*(uint32_t *)CODE(TIP_HEIGHT_IMM) != 0x18 || *(uint32_t *)CODE(0x5191f) != 0xc)
        gw_fatal("specinfo: tooltip height at %06x differs", TIP_HEIGHT_IMM);
    *(uint32_t *)CODE(TIP_HEIGHT_IMM) = TIP_H(2);
    *(uint32_t *)CODE(0x5191f) = TIP_H(1);
    extern char wct_specinfo_tip_show[];
    hook_call(0x577ec, wct_specinfo_tip_show, 0x518b0);
    hook_call(0x578e2, wct_specinfo_tip_show, 0x518b0);
    extern char wct_specinfo_tip_width[];
    hook_call(0x51961, wct_specinfo_tip_width, 0x5ef70);
    /* the box's height (21: two lines) for the clear (0x10b40), the clip
     * (0x5ee60) and the refresh rectangle (0x54e40): 24 for three */
    static const uint32_t heights[] = {0x5cfc5, 0x5d03c};
    for (unsigned i = 0; i < 2; i++) {
        uint32_t *p = (uint32_t *)CODE(heights[i]);
        if (*p != 0x15) gw_fatal("specinfo: box height at %06x: expected 0x15, found %08x", heights[i], *p);
        *p = BOX_H;
    }
}
