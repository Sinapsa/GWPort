/* Debug commands for testing without the mouse.
 *
 * Sources (both may be used at once):
 *   GWPORT_CMDS="ms:command;+ms:command;..."  run each command once the game
 *       has run ms milliseconds (the clock of GWPORT_KEYS and GWPORT_SHOTS;
 *       separator ';'); "+ms" = ms after the previous step (a step without a
 *       time is "+0"), and the step
 *       "wait level|menu|options" holds the script until that screen is up
 *       (level: until its turns run). E.g. GWPORT_LOAD=4 with
 *       "0:wait level;+500:centre spec 3;+1000:save 7 TEST".
 * Screen changes are logged ("screen: menu -> options at 5123 ms", "screen:
 * level running at ...") on the same clock.
 *   gwcmd.txt in the game folder: read and deleted every 200 ms; one command
 *       per line, run at once. Lets a running game be driven from outside.
 * Every command and its result goes to gwport.log with the prefix "cmd".
 * The settings the game runs with are logged at startup (debugcmd_settings).
 *
 * Commands (indices as in `dump`; X Y are map tiles, fractions allowed):
 *   help                         list the commands
 *   settings                     log the effective options again
 *   save N [name]                save to slot N (1..8) at once (in a level)
 *   load N                       load slot N (from the main menu or a level)
 *   level N                      on the mission screen: pick level N (1..)
 *   dump spec|creature|plant     list the things with their fields
 *   set spec|creature|plant I FIELD V   change one field (see `fields`)
 *   fill spec|creature I         strength / health / energy / seeds to max
 *   spawn plant|creature SPECIES X Y [OWNER]   create one at a map tile
 *   list                         the specialists of every player (yours with
 *                                their number key and panel circle), counts
 *                                and names of creatures, plants, buildings,
 *                                events, drones, ethereals; the selection
 *   kill KIND I | kill KIND all [OWNER]   kill a specialist, creature,
 *                                plant or building (or all of a kind, or
 *                                one player's) by the game's own death:
 *                                animation, corpse, wreck, counters
 *   clear [OWNER]                kill all creatures, plants, buildings and
 *                                the other players' specialists (with
 *                                OWNER: that player's things, specialists
 *                                too)
 *   select spec I                select a specialist (key, or a click)
 *   point X Y | point KIND I     move the pointer there (no click)
 *   pclick X Y [r]               click the side panel or a menu at its own
 *                                640x480 coordinates (no map margin)
 *   peek ADDR [N] / strs ADDR N  data bytes / a table of string pointers
 *   poke ADDR B [B...]           write bytes (hex) at data offset ADDR
 *   findptr OFF                  data words that point at data offset OFF
 *   centre X Y | centre spec|creature|plant I   move the view there
 *   click X Y [r] | click spec|creature|plant I [r]   click a map tile or a
 *                                thing on screen (r = right button)
 *   scroll DX DY | scroll left|right|up|down [N]   move the view by whole
 *                                tiles (left/right: 64 px a step, up/down 32)
 *   zoom N                       turn the mouse wheel N notches (+ = in;
 *                                from 1x, -5 = 0.5x)
 *   key HEX [ms]                 press a set-1 scancode (held ms, def. 120)
 *   wait level|menu|options      (scripts) hold until that screen is up
 *   wait turn N | wait net       (scripts) until the level's turn N / net auto is in the game
 *   cheat on|off                 the game's cheat mode (SALMONAXE)
 *   win                          win the running level: cheat mode on, then W
 *   tech N                       the tech level (1..25) now, or when the next level starts
 *   filter [N|name]              the screen filter (0 sharp .. 4 guest) and the renderer
 *   ntsc [N|name]                the NTSC stage (0 off, 1 simple, 2 guest)
 *   shot [NAME]                  the next picture as shown -> NAME.bmp in the game folder
 *   fxdump [NAME]                the water effects' view of the terrain -> NAME.bmp, indices in the log
 *   fx [on|off|HEX]              the water / GOOP effects on, off, or the layer mask
 *   lab make|left|right|state    the gene buildings' panel: make the creature, turn the list, show it
 *   panel click N                click row N of the open building list (picks or unpicks)
 */
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "er.h"
#include "game.h"
#include "trap.h"

static int ai_set(int on);
static void cmd_group(int n, char **a);
static void net_auto_set(const char *how, int n);
static int ai_state(void);

void LbInputKey(unsigned int set1_code, unsigned char pressed, unsigned char ascii);
void LbInputMouseMove(long x, long y);
void LbInputMouseButton(int button, unsigned char pressed);
uint32_t wc_call5(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx, uint32_t s1);
void vid_autoload_request(int slot);
uint64_t SDL_GetTicks(void);
extern void (*lbMouseWheel)(float dy);

/* game data (data object offsets) */
#define IFC_CURRENT   0x157e8
#define IFC_LEVEL     0x85e9a
#define IFC_MAIN_MENU 0x84ad8
#define IFC_OPTIONS   0x86034
#define OPTIONS_OBJ   0x85f04     /* IFCOptions: +0x19 slot used, +0x21 + 32 * slot names */
#define GAME_OBJ      0x17a28     /* BioGame; +4 = the game's name */
#define PATH_BUF_PTR  0x14ca8     /* -> path buffer */
#define HD_PATH       0x174b1
#define TURN          0x17472
#define CUR_PLAYER    0x17431
#define PLAYERS       0x17a3c
#define PLAYER_SIZE   0x70d
#define PLAYER_LEVEL  0x6e7       /* s8: level - 1 */
#define RUN_FLAGS_1   0x17661     /* bit 0x10: cheat mode */
#define SELECTED      0x17434     /* Thing *: the selection (0 = none) */
#define PLS_GADGETS   0x65b8      /* planetside gadget table (MyGadget, 40 bytes) */
#define MAP_DISPLAY   0x6cd70
#define MD_LEFT_EDGE  0x6cd8d

#define SPEC_TABLE    0x622d6
#define SPEC_SIZE     200
#define SPEC_COUNT    20
#define CRE_TABLE     0x52f86
#define CRE_SIZE      124
#define CRE_COUNT     300
#define PLANT_TABLE   0x5c0d6
#define PLANT_SIZE    49
#define PLANT_COUNT   512
#define PLANT_NUM     0x1af7a     /* s16: plants alive; Plant::Create refuses at 512 */

#define F_SAVE        0x4c350     /* BioGame save (eax = game, edx = path, bl = 0) */
#define F_PATH        0x944d0     /* put the folder (edx) in front of the name (eax) */
#define F_PLANT_NEW   0x46b60     /* Plant::Create(owner, species, XY) */
#define F_CRE_NEW     0x36c90     /* Creature::Create(owner, species, XY, cl, parent) */
#define F_CENTRE      0x68810     /* MapDisplay::CentreOn(md, XY) */
#define F_PROJECT     0x55630     /* map XY -> view-relative screen x, y */
#define F_FORCE_REDRAW 0x69d00    /* MapDisplay::ForceRedraw(md) */
#define ENGINE_BASE_X 0x84aac
#define ENGINE_BASE_Y 0x84ab0

enum { T_SPEC, T_CRE, T_PLANT, T_BLD, T_NKINDS };
/* ttype (Thing +6): 1 creature, 2 plant, 3 specialist, 4 building, 5 effect,
 * 6 event, 7 drone, 8 ethereal; 0 = a free entry */
static const struct { const char *name; uint32_t table, size; int count, ttype; } kinds[] = {
    {"spec", SPEC_TABLE, SPEC_SIZE, SPEC_COUNT, 3},
    {"creature", CRE_TABLE, CRE_SIZE, CRE_COUNT, 1},
    {"plant", PLANT_TABLE, PLANT_SIZE, PLANT_COUNT, 2},
    {"building", 0x63276, 67, 256, 4},
};

/* settable fields: kind, name, offset (spec: < 0x100 = PlSpec, >= 0x100 = its
 * Specialist + offset - 0x100), size (1 / 2 / -1 signed byte) */
static const struct { int kind; const char *name; int off, size; } fields[] = {
    {T_SPEC, "seeds", 0x72, 1},      {T_SPEC, "mode", 0x55, -1},
    {T_SPEC, "ability", 0x117, -1},  {T_SPEC, "resolve", 0x118, -1},
    {T_SPEC, "maxstr", 0x119, -1},   {T_SPEC, "str", 0x11a, -1},
    {T_SPEC, "curres", 0x11b, -1},
    {T_CRE, "maxenergy", 98, 2},     {T_CRE, "maxhealth", 100, 2},
    {T_CRE, "life", 102, 2},         {T_CRE, "energy", 104, 2},
    {T_CRE, "health", 106, 2},       {T_CRE, "state", 94, 1},
    {T_CRE, "mode", 95, 1},          {T_CRE, "species", 122, 1},
    {T_CRE, "flags", 0x61, 1},       /* bit 4 (4): its special power, as after a Monolith */
    {T_PLANT, "health", 44, 2},      {T_PLANT, "age", 47, 1},
    {T_PLANT, "wood", 48, 1},        {T_PLANT, "species", 43, 1},
    {T_BLD, "health", 43, 2},        {T_BLD, "type", 45, 1},
};

static void out(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    gw_log("cmd: %s", buf);
}

static uint8_t *thing(int kind, int i)
{
    if (i < 0 || i >= kinds[kind].count) return NULL;
    uint8_t *p = (uint8_t *)DPTR(kinds[kind].table + (uint32_t)i * kinds[kind].size);
    return p[6] == kinds[kind].ttype ? p : NULL;
}

static int kind_of(const char *s)
{
    for (int k = 0; k < T_NKINDS; k++)
        if (!_stricmp(s, kinds[k].name) || (s[0] && !_strnicmp(s, kinds[k].name, strlen(s)) && strlen(s) >= 2))
            return k;
    return -1;
}

static uint8_t *spec_of(uint8_t *p)
{
    uint32_t sp = *(uint32_t *)(p + 0xc0);
    if (sp < g_data_base || sp >= g_data_base + 0xa8c50) return NULL;
    return (uint8_t *)(uintptr_t)sp;
}

static int in_level(void) { return D32(IFC_CURRENT) == g_data_base + IFC_LEVEL; }

static uint32_t xy_pack(double x, double y)
{
    int16_t ix = (int16_t)(x * 256.0), iy = (int16_t)(y * 256.0);
    return (uint16_t)ix | ((uint32_t)(uint16_t)iy << 16);
}

static const char *txt(uint32_t table, int i, int max);
#define TXT_CLASS     0x14eac     /* 4 classes, then 4 races at +4 */

static void dump_one(int kind, int i, uint8_t *p)
{
    double x = (*(uint16_t *)(p + 7) & 0x7fff) / 256.0, y = (*(uint16_t *)(p + 9) & 0x7fff) / 256.0;
    if (kind == T_SPEC) {
        uint8_t *s = spec_of(p);
        int c = s ? s[22] : -1;
        out("spec %d: player %d %s %.20s at %.2f,%.2f mode %d seeds %d str %d/%d resolve %d/%d ability %d",
            i, p[24], c >= 0 ? txt(TXT_CLASS, c, 4) : "?", s ? (char *)s : "?", x, y, (int8_t)p[0x55], p[0x72],
            s ? (int8_t)s[26] : 0, s ? (int8_t)s[25] : 0, s ? (int8_t)s[27] : 0, s ? (int8_t)s[24] : 0,
            s ? (int8_t)s[23] : 0);
    } else if (kind == T_CRE) {
        out("creature %d: player %d species %d at %.2f,%.2f state %d mode %d health %d/%d energy %d/%d life %d"
            " flags 0x%04x cua %d turf %.2f,%.2f",
            i, p[24], p[122], x, y, p[94], p[95], *(int16_t *)(p + 106), *(int16_t *)(p + 100),
            *(int16_t *)(p + 104), *(int16_t *)(p + 98), *(int16_t *)(p + 102), *(uint16_t *)(p + 96), p[120],
            *(int16_t *)(p + 114) / 256.0, *(int16_t *)(p + 116) / 256.0);
    } else if (kind == T_PLANT) {
        out("plant %d: player %d species %d at %.2f,%.2f health %d age %d wood %d%s", i, p[24], p[43], x, y,
            *(int16_t *)(p + 44), p[47], p[48], p[0x2e] & 0x88 ? " (falling)" : "");
    } else {
        out("building %d: player %d %s (type %d) at %.2f,%.2f health %d", i, p[24], txt(0x14ed8, p[45], 42), p[45],
            x, y, *(int16_t *)(p + 43));
    }
}

static void cmd_dump(int kind, int all)
{
    int n = 0;
    for (int i = 0; i < kinds[kind].count; i++) {
        uint8_t *p = thing(kind, i);
        if (!p) continue;
        n++;
        if (kind == T_PLANT && !all && n > 60) continue;
        dump_one(kind, i, p);
    }
    if (kind == T_PLANT) out("plant count (game) %d of 512", (int16_t)D16(PLANT_NUM));
    out("%d %s%s%s", n, kinds[kind].name, n == 1 ? "" : "s",
        kind == T_PLANT && !all && n > 60 ? " (first 60 listed; `dump plant all`)" : "");
}

static void field_write(uint8_t *base, int size, int v)
{
    if (size == 2) *(int16_t *)base = (int16_t)v;
    else *base = (uint8_t)v;
}

static int cmd_set(int kind, int i, const char *name, int v)
{
    uint8_t *p = thing(kind, i);
    if (!p) { out("no %s %d", kinds[kind].name, i); return 0; }
    for (unsigned f = 0; f < sizeof fields / sizeof fields[0]; f++) {
        if (fields[f].kind != kind || _stricmp(fields[f].name, name)) continue;
        uint8_t *b = p;
        int off = fields[f].off;
        if (kind == T_SPEC && off >= 0x100) {
            b = spec_of(p);
            if (!b) { out("spec %d has no specialist record", i); return 0; }
            off -= 0x100;
        }
        field_write(b + off, fields[f].size, v);
        dump_one(kind, i, p);
        return 1;
    }
    out("no field %s for %s; fields:", name, kinds[kind].name);
    for (unsigned f = 0; f < sizeof fields / sizeof fields[0]; f++)
        if (fields[f].kind == kind) out("  %s", fields[f].name);
    return 0;
}

static void cmd_fill(int kind, int i)
{
    uint8_t *p = thing(kind, i);
    if (!p) { out("no %s %d", kinds[kind].name, i); return; }
    if (kind == T_BLD) { out("fill: not for buildings (`set building I health V`)"); return; }
    if (kind == T_SPEC) {
        uint8_t *s = spec_of(p);
        if (s) { s[26] = s[25]; s[27] = s[24]; }
        p[0x72] = 99;
    } else if (kind == T_CRE) {
        *(int16_t *)(p + 106) = *(int16_t *)(p + 100);
        *(int16_t *)(p + 104) = *(int16_t *)(p + 98);
    } else {
        *(int16_t *)(p + 44) = 0x7fff;
    }
    dump_one(kind, i, p);
}

static void cmd_save(int slot, const char *name)
{
    if (!in_level()) { out("save: not in a level"); return; }
    if (slot < 1 || slot > 8) { out("save: slot 1..8"); return; }
    int s = slot - 1;
    char nm[16];
    snprintf(nm, sizeof nm, "%s", name && *name ? name : "");
    if (!nm[0]) snprintf(nm, sizeof nm, "Save %d", slot);
    strcpy((char *)DPTR(OPTIONS_OBJ + 0x21 + 32 * s), nm);
    strcpy((char *)DPTR(GAME_OBJ + 4), nm);
    D8(OPTIONS_OBJ + 0x19 + s) = 1;
    char *path = (char *)(uintptr_t)D32(PATH_BUF_PTR);
    sprintf(path, "save\\save%d.sav", s);
    GAME_CALL(F_PATH, (uint32_t)(uintptr_t)path, g_data_base + HD_PATH, 0, 0);
    char shown[260];
    snprintf(shown, sizeof shown, "%s", path);
    uint32_t r = GAME_CALL(F_SAVE, g_data_base + GAME_OBJ, (uint32_t)(uintptr_t)path, 0, 0) & 0xff;
    out("save: slot %d \"%s\" -> %s (%s)", slot, nm, shown, r ? "ok" : "failed");
}

static void cmd_level(int n)
{
    if (n < 1) { out("level: 1.."); return; }
    uint32_t pl = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
    /* the cheat's S raises the level by one and refreshes the mission screen */
    D8(pl + PLAYER_LEVEL) = (uint8_t)(n - 2);
    D8(RUN_FLAGS_1) |= 0x10;
    LbInputKey(0x1f, 1, 's');
    out("level: %d (S pressed; the mission screen shows it)", n);
}

/* pending button / key releases */
static int zoom_left;          /* wheel notches still to turn (one per 150 ms: one call = one step) */
static uint64_t zoom_at;
static int switch_pending;   /* `load` ran and the screen has not changed yet (watch_screen) */
static int rel_button = -1, rel_key = -1, rel_hotkey = -1;
/* `click`: the press comes 100 ms after the pointer moved, so the game has
 * drawn a frame and knows the thing under the pointer (the modern controls
 * decide by it: with none a left press is a click on the ground) */
static int press_button = -1;
static int press_kind = -1, press_idx;   /* `click KIND I`: aimed again at the press (it may walk) */
static void cmd_team(int launch);
static void start_begin(int level, int brief);
static DWORD press_at;
static DWORD rel_hotkey_at;
static DWORD rel_at;
static int hold_key = -1;   /* `hold`: a key down while the script goes on */
static DWORD hold_at;

static int screen_of(double x, double y, long *cx, long *cy)
{
    if (!in_level()) return 0;
    int32_t sx = 0, sy = 0;
    uint32_t xy = xy_pack(x, y);
    GAME_CALL(F_PROJECT, (uint32_t)(uintptr_t)&sx, (uint32_t)(uintptr_t)&sy, xy & 0xffff, xy >> 16);
    *cx = sx + (int16_t)D16(MD_LEFT_EDGE);
    *cy = sy;
    return 1;
}

static double last_centre_x = 64, last_centre_y = 64;   /* the last `centre`: click ~DX ~DY */
static void cmd_click(double x, double y, int right)
{
    long cx, cy;
    if (!screen_of(x, y, &cx, &cy)) { out("click: not in a level"); return; }
    LbInputMouseMove(cx, cy);
    press_button = right;
    press_at = GetTickCount() + 100;
    out("click: %s at tile %.2f,%.2f = canvas %ld,%ld", right ? "right" : "left", x, y, cx, cy);
}

static int thing_xy(int kind, int i, double *x, double *y)
{
    uint8_t *p = thing(kind, i);
    if (!p) { out("no %s %d", kinds[kind].name, i); return 0; }
    *x = (*(uint16_t *)(p + 7) & 0x7fff) / 256.0;
    *y = (*(uint16_t *)(p + 9) & 0x7fff) / 256.0;
    return 1;
}

/* Move the camera by whole tiles, as ScrollHandler does (win, Engine.BaseX/Y,
 * isoMap topX/topY), then redraw the whole map (ForceRedraw). win.x + 1 moves
 * the view (+32, +16) px, win.y + 1 (-32, +16). */
static void cmd_scroll(int wx, int wy)
{
    if (!in_level()) { out("scroll: not in a level"); return; }
    uint8_t *md = (uint8_t *)DPTR(MAP_DISPLAY);
    int16_t *win = (int16_t *)md;
    win[0] = (int16_t)((win[0] + wx + 128) & 127);
    win[1] = (int16_t)((win[1] + wy + 128) & 127);
    D32(ENGINE_BASE_X) = (uint32_t)(int32_t)win[0];
    D32(ENGINE_BASE_Y) = (uint32_t)(int32_t)win[1];
    md[0x30] = (uint8_t)((uint8_t)win[0] - 0x26) & 0x7f;
    md[0x31] = (uint8_t)((uint8_t)win[1] - 0x30) & 0x7f;
    GAME_CALL(F_FORCE_REDRAW, g_data_base + MAP_DISPLAY, 0, 0, 0);
    out("scroll: win += (%d, %d) = (%d, %d)", wx, wy, win[0], win[1]);
}

/* peek ADDR [N]: hex dump of N bytes at data offset ADDR */
static void cmd_peek(uint32_t off, int n)
{
    if (n < 1) n = 64;
    if (n > 1024) n = 1024;
    for (int i = 0; i < n; i += 16) {
        char line[100];
        int k = snprintf(line, sizeof line, "%06lx:", (unsigned long)(off + i));
        for (int j = 0; j < 16 && i + j < n; j++) k += snprintf(line + k, sizeof line - k, " %02x", D8(off + i + j));
        out("%s", line);
    }
}

/* strs ADDR N: N string pointers at data offset ADDR (text tables) */
static void cmd_strs(uint32_t off, int n)
{
    if (n < 1) n = 16;
    if (n > 256) n = 256;
    for (int i = 0; i < n; i++) {
        uint32_t p = D32(off + 4 * i);
        if (p && !IsBadReadPtr((void *)(uintptr_t)p, 1)) out("%06lx[%d] = \"%.60s\"", (unsigned long)off, i, (char *)(uintptr_t)p);
        else out("%06lx[%d] = %08lx", (unsigned long)off, i, (unsigned long)p);
    }
}

/* the game's own name tables (text.dat strings, filled at load) */
#define TXT_BUILDING  0x14ed8     /* BuildingType, 42 */
#define TXT_CREATURE  0x14f80     /* creature species, 25 */
#define BLD_TABLE     0x63276     /* Building, 67 bytes x 256; type +45 */
#define EFF_TABLE     0x67576     /* Effect, 81 x 200 */
#define EVT_TABLE     0x6b4be     /* Event, 49 x 32; type +39 */
#define DRN_TABLE     0x6bade     /* Drone, 97 x 32; type +85 */
#define ETH_TABLE     0x6c6fe     /* Ethereal, 102 x 16; type +85 */

static const char *txt(uint32_t table, int i, int max)
{
    if (i < 0 || i >= max) return "?";
    uint32_t p = D32(table + 4 * (uint32_t)i);
    return p && !IsBadReadPtr((void *)(uintptr_t)p, 1) ? (const char *)(uintptr_t)p : "?";
}

static const char *const plant_names[12] = {"Bulb", "Root", "Waxleaf", "Bloom", "Bralm", "Palm",
                                            "Snowdrop", "Kelpie", "Spikey", "Fungus", "Spiral", "Cone"};

/* the player's specialist number (keys 1..5, the planetside key handler
 * 0x117c2 -> 0x12d60..): player +3 = how many, +4 + k - 1 = the PlSpec index
 * for key k; the panel lists them in this order */
static int spec_key(int idx, int player)
{
    uint32_t pl = PLAYERS + PLAYER_SIZE * (uint32_t)player;
    int n = (int8_t)D8(pl + 3);
    for (int k = 0; k < n && k < 8; k++)
        if ((int8_t)D8(pl + 4 + (uint32_t)k) == idx) return k + 1;
    return 0;
}

/* count things of one table by (player, type) and log "name x N" per player */
static void count_table(const char *what, uint32_t table, uint32_t size, int count, int ttype, int type_off,
                        uint32_t names, int nnames, const char *const *cnames)
{
    static int c[8][64];
    memset(c, 0, sizeof c);
    int total = 0;
    for (int i = 0; i < count; i++) {
        uint8_t *p = (uint8_t *)DPTR(table + (uint32_t)i * size);
        if (p[6] != ttype) continue;
        int t = type_off >= 0 ? (int8_t)p[type_off] : 0;
        c[p[24] & 7][t & 63]++;
        total++;
    }
    out("%s: %d", what, total);
    for (int pl = 0; pl < 8; pl++) {
        char line[600];
        int k = 0;
        for (int t = 0; t < 64; t++)
            if (c[pl][t]) {
                const char *nm = cnames ? (t < nnames ? cnames[t] : "?") : names ? txt(names, t, nnames) : "";
                k += snprintf(line + k, sizeof line - k, "%s%s(%d) x%d", k ? ", " : "", nm, t, c[pl][t]);
                if (k >= (int)sizeof line - 40) break;
            }
        if (k) out("  player %d: %s", pl, line);
    }
}

/* the selected thing (data 0x17434, Thing*; 0 = none) as "spec 3" etc. */
static const char *sel_name(uint32_t t)
{
    static char buf[40];
    static const struct { const char *n; uint32_t table, size, count; } tb[] = {
        {"creature", CRE_TABLE, CRE_SIZE, CRE_COUNT}, {"plant", PLANT_TABLE, PLANT_SIZE, PLANT_COUNT},
        {"spec", SPEC_TABLE, SPEC_SIZE, SPEC_COUNT}, {"building", BLD_TABLE, 67, 256},
    };
    if (!t) return "nothing";
    for (unsigned i = 0; i < 4; i++) {
        uint32_t b = g_data_base + tb[i].table;
        if (t >= b && t < b + tb[i].size * tb[i].count && (t - b) % tb[i].size == 0) {
            snprintf(buf, sizeof buf, "%s %lu", tb[i].n, (unsigned long)((t - b) / tb[i].size));
            return buf;
        }
    }
    snprintf(buf, sizeof buf, "%08lx", (unsigned long)t);
    return buf;
}

static void cmd_list(void)
{
    if (!in_level()) { out("list: not in a level"); return; }
    int me = D8(CUR_PLAYER);
    uint32_t pl = PLAYERS + PLAYER_SIZE * (uint32_t)me;
    uint32_t sel = D32(SELECTED);
    out("level byte %d, turn %lu, you are player %d, camera %d,%d, pointer at %.2f,%.2f, selected %s", (int8_t)D8(pl + PLAYER_LEVEL),
        (unsigned long)D32(TURN), me, (int16_t)D16(MAP_DISPLAY), (int16_t)D16(MAP_DISPLAY + 2),
        (D16(MAP_DISPLAY + 0xc) & 0x7fff) / 256.0, (D16(MAP_DISPLAY + 0xe) & 0x7fff) / 256.0, sel_name(sel));
    /* the map action a click would do (object 0x85a87 +0x1d; -1 none, 6 =
     * a botanist's zone); the pointer shows it: zone = plant animation,
     * research = magnifier, attack = red or blue cross */
    out("map action under the pointer: %d", (int8_t)D8(0x85aa4));
    out("specialists (key = number key, press twice to centre; `click spec I` / `centre spec I`):");
    for (int i = 0; i < SPEC_COUNT; i++) {
        uint8_t *p = thing(T_SPEC, i);
        if (!p) continue;
        uint8_t *s = spec_of(p);
        int k = p[24] == me ? spec_key(i, me) : 0;
        char key[64] = "";
        /* the panel's specialist circles: planetside gadgets 2..6 (table
         * 0x65b8, 40 bytes each, x +4, y +6). The panel takes the pointer
         * in these 640x480 GUI coordinates as they are (no map margin);
         * +17 is the circle's middle. Tested: pclick on the third selected
         * the third specialist. */
        if (k) snprintf(key, sizeof key, "key %d (panel circle: pclick %d %d) ", k,
                        (int16_t)D16(PLS_GADGETS + 40 * (uint32_t)(k + 1) + 4) + 17,
                        (int16_t)D16(PLS_GADGETS + 40 * (uint32_t)(k + 1) + 6) + 17);
        out("  spec %d: player %d %s%.20s, %s %s, at %.2f,%.2f mode %d", i, p[24], key, s ? (char *)s : "?",
            s ? txt(TXT_CLASS, s[22], 4) : "?", s ? txt(TXT_CLASS, 4 + s[21], 8) : "?",
            (*(uint16_t *)(p + 7) & 0x7fff) / 256.0, (*(uint16_t *)(p + 9) & 0x7fff) / 256.0, (int8_t)p[0x55]);
    }
    count_table("creatures", CRE_TABLE, CRE_SIZE, CRE_COUNT, 1, 122, TXT_CREATURE, 25, NULL);
    {   /* dead ones stay in the tables a while: corpses (state 0x18 dying,
         * 0x19/0x1a dead) until they rot or are eaten; plants falling over */
        int dc = 0, fp = 0;
        for (int i = 0; i < CRE_COUNT; i++) { uint8_t *p = thing(T_CRE, i); dc += p && p[0x5e] >= 0x18 && p[0x5e] <= 0x1a; }
        for (int i = 0; i < PLANT_COUNT; i++) { uint8_t *p = thing(T_PLANT, i); fp += p && (p[0x2e] & 0x88); }
        out("  (of those: %d creatures dying or dead, %d plants falling)", dc, fp);
    }
    count_table("plants", PLANT_TABLE, PLANT_SIZE, PLANT_COUNT, 2, 43, 0, 12, plant_names);
    count_table("buildings", BLD_TABLE, 67, 256, 4, 45, TXT_BUILDING, 42, NULL);
    static const char *const ev[] = {"drop lab", "ethereal", "meteor storm", "big bang", "shield arc up",
                                     "shield arc down", "ethereal scout", "laser blast", "smuggler"};
    static const char *const dr[] = {"chop", "chop drag", "farm"};
    static const char *const et[] = {"saucer", "putt"};
    count_table("events", EVT_TABLE, 49, 32, 6, 39, 0, 9, ev);
    count_table("drones", DRN_TABLE, 97, 32, 7, 85, 0, 3, dr);
    count_table("ethereals", ETH_TABLE, 102, 16, 8, 85, 0, 2, et);
    int ne = 0;
    for (int i = 0; i < 200; i++) ne += D8(EFF_TABLE + (uint32_t)i * 81 + 6) == 5;
    out("effects: %d; game counters: plants %d (limit 512), g %d, e %d (the cheat's D line)", ne,
        (int16_t)D16(PLANT_NUM), (int16_t)D16(0x19685), (int16_t)D16(0x1af7c));
}

/* panel: the side panel's order list (data 0x8595f): +0 PlSpec, +4 mode
 * (0 buildings, 1 plants, 2 ranger), +6 + mode scroll (first row shown, 4
 * rows), +9 + mode picked row, +0xc + i item, +0x2c + i disabled, +0x4c
 * count, +0x4e slide position, +0x50 bit 0 placement armed; the list
 * gadget's flags (0x69f0) bit 0 = locked (busy specialist) */
/* a building family's name: the title of its first help topic (data
 * 0x4a7c + 3 * family; topic k's title is the pointer at 0x15148 + 8 (k - 1)) */
static const char *family_name(int fam)
{
    if (fam < 0 || fam > 13) return "?";
    int topic = D8(0x4a7c + 3 * (uint32_t)fam);
    uint32_t p = topic ? D32(0x15148 + 8 * (uint32_t)(topic - 1)) : 0;
    return p ? (const char *)(uintptr_t)p : "?";
}
static void cmd_panel(void)
{
    if (!in_level()) { out("panel: not in a level"); return; }
    const uint8_t *l = (const uint8_t *)DPTR(0x8595f);
    int mode = (int8_t)l[4], cnt = l[0x4c];
    uint32_t pls = *(const uint32_t *)l;
    out("panel list: mode %d, count %d, scroll %d, picked %d, armed %d, locked %d, slide %d/%d, specialist %s",
        mode, cnt, mode >= 0 && mode < 3 ? l[6 + mode] : -1, mode >= 0 && mode < 3 ? (int8_t)l[9 + mode] : -1,
        l[0x50] & 1, D8(0x69f0) & 1, (int8_t)l[0x4e], (int8_t)l[0x4f], pls ? "set" : "none");
    for (int i = 0; i < cnt && i < 32; i++)
        out("  row %d: item %d %s%s", i, l[0xc + i], mode == 0 ? family_name(l[0xc + i]) : "",
            l[0x2c + i] ? " (disabled)" : "");
}

/* kill: through the game's own death paths, so it runs its normal death
 * (animation, references, counters):
 *  specialist: Damage, vtable +0x23 slot +0x34 (eax thing, edx amount, ebx 0)
 *  creature:   Creature::Kill 0x392c0 (eax creature, dl 4, ebx 0), as its
 *              starvation / old-age callers do (its Damage can shrug a hit off)
 *  plant:      Plant::Damage 0x46fb0 (eax plant, dx amount): health +0x2c
 *              drops below 0 and Plant::Die 0x46e30 fells it */
static int kill_one(int kind, int i)
{
    uint8_t *p = thing(kind, i);
    if (!p) return 0;
    if (kind == T_SPEC && ((int8_t)p[0x55] == 3 || (int8_t)p[0x55] == 4)) return 0;   /* dead / dying */
    if (kind == T_CRE) {
        /* the guards of its caller 0x3a5d0 (lifespan +0x66 run out):
         * not dead (vtable +0x68), not in state 0xf or 0x13 */
        uint32_t vt = *(uint32_t *)(p + 0x23);
        if (!vt || (wc_call((void *)(uintptr_t)*(uint32_t *)(uintptr_t)(vt + 0x68),
                            (uint32_t)(uintptr_t)p, 0, 0, 0) & 0xff)) return 0;
        if (p[0x5e] == 0xf || p[0x5e] == 0x13 || p[0x5e] == 0x18) return 0;
        GAME_CALL(0x392c0, (uint32_t)(uintptr_t)p, 4, 0, 0);
        return 1;
    }
    if (kind == T_PLANT) {
        if (p[0x2e] & 0x88) return 0;                        /* falling / fallen */
        GAME_CALL(0x46fb0, (uint32_t)(uintptr_t)p, 30000, 0, 0);
        return 1;
    }
    if (kind == T_BLD && *(int16_t *)(p + 43) <= 0) return 0;    /* wrecked */
    uint32_t vt = *(uint32_t *)(p + 0x23);
    uint32_t fn = vt ? *(uint32_t *)(uintptr_t)(vt + 0x34) : 0;
    if (!fn) return 0;
    wc_call((void *)(uintptr_t)fn, (uint32_t)(uintptr_t)p, 30000, 0, 0);
    return 1;
}

static void cmd_kill(int kind, const char *which, const char *owner)
{
    if (!in_level()) { out("kill: not in a level"); return; }
    if (_stricmp(which, "all")) {
        int i = atoi(which);
        out("kill: %s %d %s", kinds[kind].name, i, kill_one(kind, i) ? "hit" : "not there (or already dying)");
        return;
    }
    int n = 0, pl = owner ? atoi(owner) : -1;
    for (int i = 0; i < kinds[kind].count; i++) {
        uint8_t *p = thing(kind, i);
        if (p && (pl < 0 || p[24] == pl)) n += kill_one(kind, i);
    }
    out("kill: %d %ss hit%s", n, kinds[kind].name, pl >= 0 ? " (that player's)" : "");
}

static void cmd_clear(const char *owner)
{
    if (!in_level()) { out("clear: not in a level"); return; }
    int pl = owner ? atoi(owner) : -1, me = D8(CUR_PLAYER), n[T_NKINDS] = {0};
    for (int k = 0; k < T_NKINDS; k++)
        for (int i = 0; i < kinds[k].count; i++) {
            uint8_t *p = thing(k, i);
            if (!p || (pl >= 0 && p[24] != pl) || (pl < 0 && k == T_SPEC && p[24] == me)) continue;
            n[k] += kill_one(k, i);
        }
    out("clear: %d specialists, %d creatures, %d plants, %d buildings hit%s", n[T_SPEC], n[T_CRE], n[T_PLANT],
        n[T_BLD], pl >= 0 ? " (that player's)" : " (your specialists spared)");
}

/* gridwatch: the map's heights (GridTile +2, s16; gw_grid at data 0x1af86,
 * 14 bytes x 128 x 128). Good maps stay under 10000; slot 3's broken map
 * reaches 30000. Checked every poll; logs the first turn over the limit. */
static int gridwatch, gridwatch_hit;
static uint32_t gridwatch_turn;
static void grid_scan(int *mx, int *at)
{
    *mx = -32768; *at = -1;
    for (int i = 0; i < 16384; i++) {
        int a = (int16_t)D16(0x1af86 + 14 * (uint32_t)i + 2);
        if (a > *mx) { *mx = a; *at = i; }
    }
}
/* gridspy: which code writes the map grid (trap.c write sampling: the
 * grid's pages are made read-only at every poll; the first write to a page
 * records the writer and its call chain). `gridspy off` logs them. */
static int gridspy;
void trap_watch_arm(void *base, uint32_t len);
void trap_watch_stop(void);
static void gridwatch_poll(void)
{
    if (gridspy && in_level()) trap_watch_arm(DPTR(0x1af86), 14 * 16384);
    if (!gridwatch || !in_level()) return;
    int mx, at;
    grid_scan(&mx, &at);
    uint32_t t = D32(TURN);
    if (!gridwatch_hit && mx > 12000) {
        gridwatch_hit = 1;
        uint8_t *p = (uint8_t *)DPTR(0x1af86 + 14 * (uint32_t)at);
        out("gridwatch: height %d at tile %d,%d on turn %lu (last good check turn %lu); tile %02x %02x %02x %02x %02x %02x",
            mx, at % 128, at / 128, (unsigned long)t, (unsigned long)gridwatch_turn, p[0], p[1], p[2], p[3], p[4], p[5]);
    }
    if (!gridwatch_hit) gridwatch_turn = t;
    static uint32_t last;
    if (t / 1000 != last / 1000) out("gridwatch: turn %lu, highest %d", (unsigned long)t, mx);
    last = t;
}

static void cmd_turbo(int on)
{
    extern unsigned int lbFrameRateLimit;
    static unsigned base; static uint8_t target;
    if (on && !base) {
        base = lbFrameRateLimit ? lbFrameRateLimit : 60; target = D8(0x174a3);
        lbFrameRateLimit = 1000; D8(0x174a3) = 250;
    } else if (!on && base) {
        lbFrameRateLimit = base; D8(0x174a3) = target; base = 0;
    }
    out("turbo %s", on ? "on (as fast as it goes)" : "off");
}

static void help(void)
{
    out("script steps: MS:cmd (from start) or +MS:cmd (after the previous step); wait level|menu|options|net, wait turn N");
    out("kill spec|creature|plant|building I | kill KIND all [OWNER] | clear [OWNER]");
    out("list (everything on the map, names, number keys) | select spec I | peek ADDR [N] | poke ADDR B.. | strs ADDR N");
    out("help | settings | save N [name] | load N | level N | dump spec|creature|plant [all]");
    out("set KIND I FIELD V | fill spec|creature I | spawn plant|creature SPECIES|r X Y [OWNER] [N] [R] (r: random species; N: a group, one a tile, within R tiles)");
    out("centre X Y | centre KIND I | scroll DX DY | scroll left|right|up|down [N]");
    out("pclick X Y [r] (panel / menus, 640x480 GUI coordinates)");
    out("click X Y [r] | click KIND I [r] | zoom N (wheel; -5 = 0.5x) | key HEX [ms] | cheat on|off");
    out("ai on|off (the computer players' planning) | drag X1 Y1 X2 Y2 (a left-button box) | species (the numbers spawn takes)");
    out("group creature I J .. spec K .. | group clear (a box group without the box)");
    out("hotkey kp4|kp5|kp+|kp-|kp0..kp9|kp/|SCANCODE [ms] (a port hotkey as if pressed; ms > 0 holds it)");
    out("net lag MS | net loss PCT | net hang MS | net cut MS | net drop (network faults)");
    out("net [log on|off] (network play: connection, driver calls, the game's players)");
    out("net auto host [N] | join | off (start / join a network game without clicks; GWPORT_NETAUTO)");
    out("start N (a new game at level N, from the main menu) | team [nolaunch] (first of each class, the red button)");
    out("helpbox N | helpbox list (open any help topic's bubble) | helpmode on|off (help mode without the ? button) | memdiff start | memdiff (data bytes changed since)");
    out("packets on|off (log every order we send: type and words)");
    out("hold HEX MS (a set-1 key down MS ms while the next commands run: hold 2a 5000 = Shift)");
    out("queue (the Shift+click order queues: each specialist's and gene building's)");
    out("goop [P] [N] (a player's GOOP: read, or set to N)");
    out("path [on|off] (A* routes: mode, counters) | mover spec|creature I (movement state, route) | goto spec|creature I X Y | passmap spec|creature I [R]");
    out("mapact (the pointer sprite, the map action under the pointer, the hover, the panel list's state)");
    out("groupact (each box group member's own order on the thing under the pointer; modern right click)");
    out("filter [N|sharp|epx|crt|crtpro|guest] | ntsc [N|off|simple|guest] | epx [0|1] | shot [NAME] (the output -> NAME.bmp)");
    out("X Y are map tiles (fractions allowed); KIND I as listed by dump");
}

void debugcmd_settings(void);

static void run(char *line)
{
    char *a[40] = {0};   /* group takes many numbers */
    int n = 0;
    {
        char echo[512];
        snprintf(echo, sizeof echo, "%s", line);
        echo[strcspn(echo, "\r\n")] = 0;
        if (echo[0]) out("> %s", echo);
    }
    char *rest = NULL;
    for (char *t = strtok(line, " \t\r\n"); t && n < 40; t = strtok(NULL, " \t\r\n")) {
        a[n++] = t;
        if (n == 2 && !_stricmp(a[0], "save")) { rest = strtok(NULL, "\r\n"); break; }
    }
    if (!n) return;
    int k = n > 1 ? kind_of(a[1]) : -1;
    if (!_stricmp(a[0], "help")) help();
    else if (!_stricmp(a[0], "settings")) debugcmd_settings();
    else if (!_stricmp(a[0], "list")) cmd_list();
    else if (!_stricmp(a[0], "panel") && n < 3) cmd_panel();
    else if (!_stricmp(a[0], "wait")) out("wait: %s reached", n > 1 ? a[1] : "?");
    else if (!_stricmp(a[0], "save") && n >= 2) cmd_save(atoi(a[1]), rest);
    else if (!_stricmp(a[0], "load") && n >= 2) {
        int s = atoi(a[1]);
        if (s < 1 || s > 8) out("load: slot 1..8");
        else { vid_autoload_request(s - 1); switch_pending = 1; out("load: slot %d requested", s); }
    } else if (!_stricmp(a[0], "level") && n >= 2) cmd_level(atoi(a[1]));
    else if (!_stricmp(a[0], "start") && n >= 2) start_begin(atoi(a[1]), n >= 3 && !_stricmp(a[2], "brief"));
    else if (!_stricmp(a[0], "team")) cmd_team(!(n >= 2 && !_stricmp(a[1], "nolaunch")));
    else if (!_stricmp(a[0], "dump") && k >= 0) cmd_dump(k, n > 2 && !_stricmp(a[2], "all"));
    else if (!_stricmp(a[0], "set") && k >= 0 && n >= 5) cmd_set(k, atoi(a[2]), a[3], atoi(a[4]));
    else if (!_stricmp(a[0], "fill") && k >= 0 && n >= 3) cmd_fill(k, atoi(a[2]));
    else if (!_stricmp(a[0], "spawn") && (k == T_PLANT || k == T_CRE) && n >= 5) {
        if (!in_level()) { out("spawn: not in a level"); return; }
        /* SPECIES r / random: a random one for each (12 plants, 25 creatures with the
         * hybrids; the port's random numbers, not the game's: not for network games) */
        int rnd = !_stricmp(a[2], "r") || !_stricmp(a[2], "random"), kinds_n = k == T_PLANT ? 12 : 25;
        static int seeded;
        if (rnd && !seeded++) srand((unsigned)GetTickCount());
#define SPAWN_SP() (rnd ? rand() % kinds_n : atoi(a[2]))
        int sp = SPAWN_SP(), owner = n > 5 ? atoi(a[5]) : D8(CUR_PLAYER);
        uint32_t xy = xy_pack(atof(a[3]), atof(a[4])), r;
        int count = n > 6 ? atoi(a[6]) : 1;
        if (count > 1) {
            /* a group: one a tile, from the centre tile outwards (rings of
             * growing distance), within R tiles (default: enough room for N) */
            int rad = n > 7 ? atoi(a[7]) : 1;
            if (n <= 7) while ((2 * rad + 1) * (2 * rad + 1) < 3 * count / 2) rad++;
            if (rad > 40) rad = 40;
            int cx = (int)atof(a[3]), cy = (int)atof(a[4]), made = 0, refused = 0;
            for (int d = 0; d <= rad && made < count; d++)
                for (int dy = -d; dy <= d && made < count; dy++)
                    for (int dx = -d; dx <= d && made < count; dx++) {
                        if ((abs(dx) != d && abs(dy) != d) || dx * dx + dy * dy > rad * rad + rad) continue;
                        uint32_t t = xy_pack(((cx + dx) & 127) + 0.5, ((cy + dy) & 127) + 0.5);
                        sp = SPAWN_SP();
                        uint32_t got = k == T_PLANT ? GAME_CALL(F_PLANT_NEW, (uint32_t)owner, (uint32_t)sp, t, 0)
                                                    : wc_call5(CODE(F_CRE_NEW), (uint32_t)owner, (uint32_t)sp, t, 0, 0);
                        if (got) made++; else refused++;
                    }
            out("spawn: %d of %d %s (species %s, owner %d) within %d tiles of %d,%d; %d tiles refused%s", made, count,
                kinds[k].name, rnd ? "random" : a[2], owner, rad, cx, cy, refused,
                k == T_PLANT && (int16_t)D16(PLANT_NUM) >= 512 ? " (the game's 512 plants reached)" : "");
            return;
        }
        if (k == T_PLANT) r = GAME_CALL(F_PLANT_NEW, (uint32_t)owner, (uint32_t)sp, xy, 0);
        else r = wc_call5(CODE(F_CRE_NEW), (uint32_t)owner, (uint32_t)sp, xy, 0, 0);
        if (!r && k == T_PLANT) out("spawn: refused (plant count %d, the game's limit is 512; or the ground)", (int16_t)D16(PLANT_NUM));
        else if (!r) out("spawn: refused");
        else {
            int i = (int)((r - g_data_base - kinds[k].table) / kinds[k].size);
            dump_one(k, i, (uint8_t *)(uintptr_t)r);
        }
    } else if (!_stricmp(a[0], "centre") || !_stricmp(a[0], "center")) {   /* sets last_centre_x/y for click ~DX ~DY */
        double x, y;
        if (k >= 0 && n >= 3) { if (!thing_xy(k, atoi(a[2]), &x, &y)) return; }
        else if (n >= 3) { x = atof(a[1]); y = atof(a[2]); }
        else { out("centre X Y | centre KIND I"); return; }
        if (!in_level()) { out("centre: not in a level"); return; }
        GAME_CALL(F_CENTRE, g_data_base + MAP_DISPLAY, xy_pack(x, y), 0, 0);
        last_centre_x = x;
        last_centre_y = y;
        out("centre: %.2f,%.2f", x, y);
    } else if (!_stricmp(a[0], "click")) {
        double x, y;
        int r;
        if (k >= 0 && n >= 3) { if (!thing_xy(k, atoi(a[2]), &x, &y)) return; r = n > 3 && a[3][0] == 'r'; }
        else if (n >= 3) {
            /* ~DX ~DY: from the last `centre` (a spot found at run time, e.g. a
             * network game's landing), wrapped onto the 128-tile map */
            x = a[1][0] == '~' ? fmod(last_centre_x + atof(a[1] + 1) + 128.0, 128.0) : atof(a[1]);
            y = a[2][0] == '~' ? fmod(last_centre_y + atof(a[2] + 1) + 128.0, 128.0) : atof(a[2]);
            r = n > 3 && a[3][0] == 'r';
        }
        else { out("click X Y [r] | click ~DX ~DY [r] | click KIND I [r]"); return; }
        cmd_click(x, y, r);
        if (k >= 0 && n >= 3) { press_kind = k; press_idx = atoi(a[2]); }
    } else if (!_stricmp(a[0], "queue")) {
        void queue_show(void (*out)(const char *fmt, ...));
        queue_show(out);
    } else if (!_stricmp(a[0], "packets")) {
        /* log the order in our turn record each turn (input.c modern_turn) */
        extern int packet_log;
        packet_log = n < 2 || !_stricmp(a[1], "on");
        out("packets: logging %s", packet_log ? "on" : "off");
    } else if (!_stricmp(a[0], "goop")) {
        /* a player's GOOP (Player +0x4a7, u32; the cheat overlay's G0 / G1
         * pair, 0x73690), at most the stores' room (+0x5e6, vats raise it); +0x4a3
         * counts GOOP that came in (the level's start, F10's 100, a full
         * store's overflow at 0x66bb7). goop [P] reads, goop P N sets (up to
         * the room; not a network order) */
        int pl = n >= 2 ? atoi(a[1]) : (int)D8(0x17431);
        if (pl < 0 || pl > 3) { out("goop [PLAYER 0..3] [N]"); return; }
        uint32_t base = PLAYERS + PLAYER_SIZE * (uint32_t)pl;
        if (n >= 3) {
            int32_t v = atoi(a[2]), cap = (int32_t)D32(base + 0x5e6);
            if (v > cap) v = cap;   /* the stores' room: more is cut back within a turn */
            if (v < 0) v = 0;
            D32(base + 0x4a7) = (uint32_t)v;
        }
        out("goop: player %d has %ld of %ld room (+0x4a3 %ld)", pl, (long)(int32_t)D32(base + 0x4a7),
            (long)(int32_t)D32(base + 0x5e6), (long)(int32_t)D32(base + 0x4a3));
    } else if (!_stricmp(a[0], "path")) {
        /* A* routes (ER bio/src/pathfind.cpp): mode and counters */
        extern int pathfind_mode;
        extern unsigned long pathfind_plans, pathfind_expanded, pathfind_partial, pathfind_straight, pathfind_waited;
        if (n >= 2) pathfind_mode = !_stricmp(a[1], "on") || !_stricmp(a[1], "astar") || !strcmp(a[1], "1");
        out("path: %s; plans %lu (straight %lu, partial %lu), nodes %lu, waited %lu", pathfind_mode ? "A*" : "v1.1",
            pathfind_plans, pathfind_straight, pathfind_partial, pathfind_expanded, pathfind_waited);
    } else if (!_stricmp(a[0], "mover") && (k == T_SPEC || k == T_CRE) && n >= 3) {
        /* a mover's SmartMovingThing state and its A* route */
        uint8_t *p = thing(k, atoi(a[2]));
        if (!p) { out("no %s %s", kinds[k].name, a[2]); return; }
        int pathfind_describe(uint8_t *t, char *buf, int size);
        char rb[700];
        pathfind_describe(p, rb, sizeof rb);
        out("mover %s %d: at %.2f,%.2f tgt %.2f,%.2f mflags 0x%04x routeTries %d impassable 0x%02x moveTgt %d/%d tgtBuilding %d/%d avoid %.2f,%.2f speed %d",
            kinds[k].name, atoi(a[2]), *(int16_t *)(p + 7) / 256.0, *(int16_t *)(p + 9) / 256.0,
            *(int16_t *)(p + 0xb) / 256.0, *(int16_t *)(p + 0xd) / 256.0, *(uint16_t *)(p + 0x49), p[0x54], p[0x53],
            *(int16_t *)(p + 0x50), p[0x52], *(int16_t *)(p + 0x4d), p[0x4f],
            *(int16_t *)(p + 0x45) / 256.0, *(int16_t *)(p + 0x47) / 256.0, *(int16_t *)(p + 0x3d));
        out("mover %s %d: %s", kinds[k].name, atoi(a[2]), rb);
    } else if (!_stricmp(a[0], "goto") && (k == T_SPEC || k == T_CRE) && n >= 5) {
        /* SmartMovingThing::SetMoveToTgt (0x3910): walk to tile X Y (not a network order) */
        uint8_t *p = thing(k, atoi(a[2]));
        if (!p) { out("no %s %s", kinds[k].name, a[2]); return; }
        GAME_CALL(0x3910, (uint32_t)(uintptr_t)p, xy_pack(atof(a[3]), atof(a[4])), 0, 0);
        out("goto: %s %d to %.2f,%.2f", kinds[k].name, atoi(a[2]), atof(a[3]), atof(a[4]));
    } else if (!_stricmp(a[0], "passmap") && (k == T_SPEC || k == T_CRE) && n >= 3) {
        /* the tiles around a mover as its route planner sees them */
        uint8_t *p = thing(k, atoi(a[2]));
        if (!p) { out("no %s %s", kinds[k].name, a[2]); return; }
        int rad = n >= 4 ? atoi(a[3]) : 12;
        if (rad < 1) rad = 1;
        if (rad > 30) rad = 30;
        int pathfind_map(uint8_t *t, int rad, char *buf, int size);
        static char mb[64 * 64 + 64];
        pathfind_map(p, rad, mb, sizeof mb);
        out("passmap %s %d (# blocked, . free, @ mover, G target, a.. route corners), %d tiles around:", kinds[k].name, atoi(a[2]), rad);
        for (char *l = mb, *e; *l; l = e + 1) {
            e = strchr(l, '\n');
            if (!e) break;
            *e = 0;
            out("  %s", l);
        }
    } else if (!_stricmp(a[0], "groupact")) {
        void modern_group_actions(void (*)(const char *, ...));
        modern_group_actions(out);
    } else if (!_stricmp(a[0], "mapact")) {
        /* what a click on the map would do now: the map action (0x85aa4),
         * the thing under the pointer (MapDisplay +0x18), MapDisplay flags
         * (+0x1c, 0x40 = placing a building), the side panel list (0x8595f:
         * +4 mode 0 buildings / 1 plants / 2 ranger, +9 + mode the picked row, +0x50) */
        const uint8_t *l = (const uint8_t *)DPTR(0x8595f);
        uint32_t hv = D32(0x6cd88);
        char hb[64];
        snprintf(hb, sizeof hb, "%s", hv ? sel_name(hv) : "nothing");
        /* the pointer animation: 0x17450 points at a row of the table at
         * *0x8590c (10 bytes a row); null = the default arrow */
        uint32_t pa = D32(0x17450), pt = D32(0x8590c);
        int pan = pa && pt && pa >= pt ? (int)((pa - pt) / 10) : -1;
        /* a specialist's PLSInterface (PlSpec +0x7e, GWRecomp plsiface.hpp):
         * submode, then the class's part (+0x82 go) */
        const uint8_t *sp = (const uint8_t *)(uintptr_t)D32(SELECTED);
        int sub = sp && sp[6] == 3 ? (int8_t)sp[0x7e] : -99, go = sp && sp[6] == 3 ? (int8_t)sp[0x82] : -99;
        out("mapact: pointer %d (0x%x), action %d, hover %s, md flags 0x%02x, list mode %d row %d +0x50 0x%02x, selected %s (group %d) submode %d go %d",
            pan, pa, (int8_t)D8(0x85aa4), hb, D8(0x6cd8c), l[4], (int8_t)l[9 + (l[4] < 3 ? l[4] : 0)], l[0x50], sel_name(D32(SELECTED)), D16(0x85e1a), sub, go);
        if (sp && sp[6] == 3) {
            char ib[3 * 22 + 1];
            for (int i = 0; i < 22; i++) snprintf(ib + 3 * i, 4, "%02x ", sp[0x7e + i]);
            out("mapact: ifc %s", ib);
        }
    } else if (!_stricmp(a[0], "point") && n >= 3) {
        /* move the pointer to a map tile (or a thing), no click */
        double x, y;
        long cx, cy;
        if (k >= 0) { if (!thing_xy(k, atoi(a[2]), &x, &y)) return; }
        else { x = atof(a[1]); y = atof(a[2]); }
        if (!screen_of(x, y, &cx, &cy)) { out("point: not in a level"); return; }
        LbInputMouseMove(cx, cy);
        out("point: tile %.2f,%.2f = canvas %ld,%ld", x, y, cx, cy);
    } else if (!_stricmp(a[0], "group") && n >= 2) {
        cmd_group(n, a);
    } else if (!_stricmp(a[0], "species")) {
        /* the numbers `spawn` takes: creature species, plants, building types */
        char line[200];
        int len = 0;
        for (int i = 0; i < 25; i++) {
            len += snprintf(line + len, sizeof line - (size_t)len, "%d %s, ", i, txt(TXT_CREATURE, i, 25));
            if (len > 150 || i == 24) { out("creatures: %s", line); len = 0; }
        }
        for (int i = 0; i < 12; i++)
            len += snprintf(line + len, sizeof line - (size_t)len, "%d %s, ", i, plant_names[i]);
        out("plants: %s", line);
        len = 0;
        for (int i = 0; i < 42; i++) {
            len += snprintf(line + len, sizeof line - (size_t)len, "%d %s, ", i, txt(TXT_BUILDING, i, 42));
            if (len > 150 || i == 41) { out("buildings: %s", line); len = 0; }
        }
    } else if (!_stricmp(a[0], "drag") && n >= 5) {
        /* a left-button box from one map tile to another (the button is
         * released 150 ms later) */
        long x1, y1, x2, y2;
        if (!screen_of(atof(a[1]), atof(a[2]), &x1, &y1) || !screen_of(atof(a[3]), atof(a[4]), &x2, &y2)) {
            out("drag: not in a level");
            return;
        }
        LbInputMouseMove(x1, y1);
        LbInputMouseButton(0, 1);
        LbInputMouseMove((x1 + x2) / 2, (y1 + y2) / 2);
        LbInputMouseMove(x2, y2);
        rel_button = 0;
        rel_at = GetTickCount() + 150;
        out("drag: canvas %ld,%ld to %ld,%ld", x1, y1, x2, y2);
    } else if (!_stricmp(a[0], "pclick") && n >= 3) {
        /* the side panel / menus: pointer coordinates as they are */
        int r = n > 3 && a[3][0] == 'r';
        LbInputMouseMove(atol(a[1]), atol(a[2]));
        LbInputMouseButton(r, 1);
        rel_button = r;
        rel_at = GetTickCount() + 150;
        out("pclick: %s at %s,%s", r ? "right" : "left", a[1], a[2]);
    } else if (!_stricmp(a[0], "kill") && k >= 0 && n >= 3) {
        cmd_kill(k, a[2], n > 3 ? a[3] : NULL);
    } else if (!_stricmp(a[0], "gridwatch")) {
        gridwatch = 1; gridwatch_hit = 0;
        int mx, at; grid_scan(&mx, &at);
        out("gridwatch: on; highest height now %d", mx);
    } else if (!_stricmp(a[0], "gridspy")) {
        gridspy = n < 2 || _stricmp(a[1], "off");
        if (!gridspy) trap_watch_stop();
        out("gridspy %s", gridspy ? "on" : "off (writers logged as watch:)");
    } else if (!_stricmp(a[0], "turbo")) {
        cmd_turbo(n < 2 || _stricmp(a[1], "off"));
    } else if (!_stricmp(a[0], "clear")) {
        cmd_clear(n > 1 ? a[1] : NULL);
    } else if (!_stricmp(a[0], "select") && k == T_SPEC && n >= 3) {
        /* the player's own: his number key; others: a click on him */
        int i = atoi(a[2]);
        uint8_t *p = thing(T_SPEC, i);
        int key = p && p[24] == D8(CUR_PLAYER) ? spec_key(i, p[24]) : 0;
        if (!p) out("no spec %d", i);
        else if (key) {
            LbInputKey((unsigned)(key + 1), 1, (unsigned char)('0' + key));
            rel_key = key + 1;
            rel_at = GetTickCount() + 120;
            out("select: spec %d with key %d", i, key);
        } else {
            double x, y;
            thing_xy(T_SPEC, i, &x, &y);
            cmd_click(x, y, 0);
        }
    } else if (!_stricmp(a[0], "scroll") && n >= 2) {
        /* scroll DX DY (win tiles) | scroll left|right|up|down [N] (screen) */
        static const struct { const char *d; int x, y; } dirs[] = {
            {"left", -1, 1}, {"right", 1, -1}, {"up", -1, -1}, {"down", 1, 1},
        };
        int done = 0;
        for (int d = 0; d < 4; d++)
            if (!_stricmp(a[1], dirs[d].d)) {
                int k2 = n > 2 ? atoi(a[2]) : 1;
                cmd_scroll(dirs[d].x * k2, dirs[d].y * k2);
                done = 1;
            }
        if (!done && n >= 3) cmd_scroll(atoi(a[1]), atoi(a[2]));
        else if (!done) out("scroll DX DY | scroll left|right|up|down [N]");
    } else if (!_stricmp(a[0], "memdiff")) {
        /* memdiff start: snapshot the data object; memdiff: log the bytes
         * changed since (up to 300; finding a flag an action sets) */
        static uint8_t *snap;
        if (n >= 2 && !_stricmp(a[1], "start")) {
            free(snap);
            snap = malloc(g_data_size);
            if (snap) memcpy(snap, DPTR(0), g_data_size);
            out("memdiff: snapshot of %lu bytes", (unsigned long)g_data_size);
        } else if (!snap) out("memdiff: no snapshot (memdiff start)");
        else {
            const uint8_t *m = (const uint8_t *)DPTR(0);
            int shown = 0, total = 0;
            for (uint32_t i = 0; i < g_data_size; i++)
                if (m[i] != snap[i]) {
                    total++;
                    if (shown < 300) { out("memdiff: %06lx %02x -> %02x", (unsigned long)i, snap[i], m[i]); shown++; }
                }
            out("memdiff: %d bytes changed", total);
        }
    } else if (!_stricmp(a[0], "helpmode")) {
        /* helpmode on|off: help mode without the "?" button (interface 0x858f4
         * +0xc7 bit 2, toggled at 0x1162f). "on" also marks the HELP MODE
         * topic (61, seen flag 0x1aee2+0x3d) as seen, so the intro box the
         * button shows the first time doesn't take the next click. "off"
         * closes an open help bubble too (0x80bfc +0x48). */
        int on = n < 2 || _stricmp(a[1], "off");
        if (on) { D8(0x1af1f) = 1; D8(0x859bb) |= 0x04; }
        else { D8(0x859bb) &= (uint8_t)~0x04; D8(0x80bfc + 0x48) = 0; }
        out("helpmode: %s", on ? "on" : "off");
    } else if (!_stricmp(a[0], "helpbox") && n >= 2) {
        /* helpbox N: open help topic N's bubble (0x51af0 with force: shown
         * even if seen before; the topics are title / text pointer pairs
         * at 0x15148 + 8 * (N - 1)). helpbox list: the topics' titles. */
        enum { HELP_TOPICS = 83 };   /* 84.. are the mission briefings */
        if (!_stricmp(a[1], "list")) {
            for (uint32_t t = 1; t <= HELP_TOPICS; t++) {
                uint32_t tp = D32(0x15148 + 8 * (t - 1));
                if (!tp) break;   /* the texts are loaded from text.dat, off the data object */
                out("helpbox %lu: %s", (unsigned long)t, (const char *)(uintptr_t)tp);
            }
        } else {
            int t = atoi(a[1]);
            if (t < 1 || t > HELP_TOPICS || !D32(0x15148 + 8 * (uint32_t)(t - 1))) out("helpbox: no topic %d", t);
            else {
                GAME_CALL(0x51af0, g_data_base + 0x1aee2, (uint32_t)t, 1, 0);
                out("helpbox: topic %d", t);
            }
        }
    } else if (!_stricmp(a[0], "peek") && n >= 2) {
        cmd_peek((uint32_t)strtoul(a[1], NULL, 16), n > 2 ? atoi(a[2]) : 64);
    } else if (!_stricmp(a[0], "poke") && n >= 3) {
        uint32_t off = (uint32_t)strtoul(a[1], NULL, 16);
        for (int j = 2; j < n; j++) D8(off + (uint32_t)(j - 2)) = (uint8_t)strtoul(a[j], NULL, 16);
        cmd_peek(off, n - 2);
    } else if (!_stricmp(a[0], "findptr") && n >= 2) {
        /* every u32 in the data object that points at data offset OFF */
        uint32_t want = g_data_base + (uint32_t)strtoul(a[1], NULL, 16);
        int hits = 0;
        for (uint32_t o = 0; o + 4 <= 0xa8c50 && hits < 40; o++)
            if (D32(o) == want) { out("findptr: at %06lx", (unsigned long)o); hits++; }
        out("findptr: %d found", hits);
    } else if (!_stricmp(a[0], "strs") && n >= 2) {
        cmd_strs((uint32_t)strtoul(a[1], NULL, 16), n > 2 ? atoi(a[2]) : 16);
    } else if (!_stricmp(a[0], "sidepanel")) {
        /* v1.1's Tab: hide (0x684b0, leftEdge 0) or show (0x685c0) the side panel */
        int hide = n >= 2 ? !_stricmp(a[1], "off") : (int16_t)D16(MD_LEFT_EDGE) > 0;
        GAME_CALL(hide ? 0x684b0 : 0x685c0, g_data_base + MAP_DISPLAY, 0, 0, 0);
        out("sidepanel: %s (leftEdge %d)", hide ? "hidden" : "shown", (int16_t)D16(MD_LEFT_EDGE));
    } else if (!_stricmp(a[0], "zoom") && n >= 2) {
        /* the mouse wheel: +1 zooms in a step, -1 out (0.5x = 5 steps out from 1x) */
        zoom_left = atoi(a[1]);
        zoom_at = 0;
        out("zoom: wheel %+d (a notch every 150 ms)", zoom_left);
    } else if (!_stricmp(a[0], "key") && n >= 2) {
        unsigned sc = (unsigned)strtoul(a[1], NULL, 16);
        LbInputKey(sc, 1, 0);
        rel_key = (int)sc;
        rel_at = GetTickCount() + (n > 2 ? (DWORD)atoi(a[2]) : 120);
    } else if (!_stricmp(a[0], "win")) {
        /* SALMONAXE's W in a level (key handler 0x117c2, case 0x11 at
         * 0x1279b): plugs in the win interface 0x85ed4, as a won level does
         * (Shift+W: 0x17464 |= 0x80 instead). `clear` loses the level. */
        D8(RUN_FLAGS_1) |= 0x10;
        LbInputKey(0x11, 1, 'w');
        rel_key = 0x11;
        rel_at = GetTickCount() + 120;
        out("win: cheat mode on, W pressed");
    } else if (!_stricmp(a[0], "hold") && n >= 3) {
        /* a set-1 key held MS ms while the next commands run (key waits) */
        if (hold_key >= 0) LbInputKey((unsigned)hold_key, 0, 0);
        hold_key = (int)strtoul(a[1], NULL, 16);
        hold_at = GetTickCount() + (DWORD)atoi(a[2]);
        LbInputKey((unsigned)hold_key, 1, 0);
        out("hold: key %02x down for %s ms", hold_key, a[2]);
    } else if (!_stricmp(a[0], "hotkey") && n >= 2) {   /* a port hotkey (hotkeys.c) by its SDL scancode */
        static const struct { const char *name; int sc; } hk[] = {
            {"kp/", 84}, {"kp*", 85}, {"kp-", 86}, {"kp+", 87}, {"kp1", 89}, {"kp2", 90}, {"kp3", 91}, {"kp4", 92},
            {"kp5", 93}, {"kp6", 94}, {"kp7", 95}, {"kp8", 96}, {"kp9", 97}, {"kp0", 98}};
        int sc = -1;
        for (unsigned i = 0; i < sizeof hk / sizeof hk[0]; i++)
            if (!_stricmp(a[1], hk[i].name)) sc = hk[i].sc;
        if (sc < 0 && a[1][0] >= '0' && a[1][0] <= '9') sc = atoi(a[1]);
        if (sc < 0) { out("hotkey kp0..kp9|kp+|kp-|kp/|kp*|SCANCODE [ms]"); return; }
        extern int hotkeys_as_ctrl;   /* hotkeys.c: the numpad keys need Ctrl (v0.9.78) */
        hotkeys_as_ctrl = 1;
        if (rel_hotkey >= 0) lbKeyHook(rel_hotkey, 0, 0);
        int taken = lbKeyHook(sc, 1, 0);
        int ms = n > 2 ? atoi(a[2]) : 0;
        if (ms > 0) { rel_hotkey = sc; rel_hotkey_at = GetTickCount() + (DWORD)ms; }
        else lbKeyHook(sc, 0, 0);
        hotkeys_as_ctrl = 0;
        out("hotkey %s (scancode %d) %s%s", a[1], sc, taken ? "taken by the port" : "not a port hotkey",
            ms > 0 ? ", held" : "");
    } else if (!_stricmp(a[0], "lab") && n >= 2) {
        /* the gene buildings' side panel (LabPad 0x859d6) */
        int buildkeys_lab(int id);
        const uint8_t *p = DPTR(0x859d6);
        if (!_stricmp(a[1], "state")) {
            out("lab: %s, building %08x, makeStatus %d, listPosition %d, scroll %d/%d",
                D32(0x859bc) == g_data_base + 0x859d6 + 0x8d ? "shown" : "not shown",
                *(const uint32_t *)(p + 4), p[8], (int8_t)p[0x62], (int8_t)p[0x63], (int8_t)p[0x64]);
        } else {
            int id = !_stricmp(a[1], "make") ? 8 : !_stricmp(a[1], "left") ? 9 : !_stricmp(a[1], "right") ? 10 : atoi(a[1]);
            if (!id) out("lab make|left|right|state");
            else out(buildkeys_lab(id) ? "lab: %s pressed" : "lab: no gene building's panel shown (%s)", a[1]);
        }
    } else if (!_stricmp(a[0], "panel") && n >= 3 && !_stricmp(a[1], "click")) {
        int buildkeys_row(int row);
        int r = atoi(a[2]);
        out(buildkeys_row(r) ? "panel: row %d clicked" : "panel: no open list or no row %d (own specialist selected, list open)", r);
    } else if (!_stricmp(a[0], "shot")) {   /* shot [NAME]: the output as shown -> NAME.bmp */
        snprintf(lbScreenShotName, sizeof lbScreenShotName, "%s.bmp", n >= 2 ? a[1] : "shot");
        out("shot: %s at the next picture", lbScreenShotName);
    } else if (!_stricmp(a[0], "fx")) {   /* fx [on|off|HEX] */
        int fx_debug(const char *arg, char *buf, int n);
        char m[160];
        fx_debug(n >= 2 ? a[1] : NULL, m, sizeof m);
        out("%s", m);
    } else if (!_stricmp(a[0], "fxdump")) {   /* fxdump [NAME]: fx.c's classes and foam band -> NAME.bmp */
        int fx_dump(const char *name, char *msg, int n);
        char m[160];
        fx_dump(n >= 2 ? a[1] : "fxdump", m, sizeof m);
        out("%s", m);
    } else if (!_stricmp(a[0], "ntsc")) {   /* ntsc [N|off|simple|guest] */
        if (n >= 2) {
            int f = -1;
            for (int i = 0; i < LB_SCREEN_NTSC; i++)
                if (!_stricmp(a[1], ntsc_key(i))) f = i;
            if (f < 0 && a[1][0] >= '0' && a[1][0] <= '9') f = atoi(a[1]);
            if (f >= 0 && f < LB_SCREEN_NTSC) lbScreenNtsc = f;
        }
        out("ntsc: %d %s%s", lbScreenNtsc, ntsc_name(lbScreenNtsc), lbScreenNtsc && !LbScreenShaders() ? " (no GPU: off)" : "");
    } else if (!_stricmp(a[0], "epx")) {   /* epx [0|1]: EPX apart from the filter */
        if (n >= 2) lbScreenEpx = atoi(a[1]) != 0;
        out("epx: %s (filter %s)", lbScreenEpx ? "on" : "off", filter_name(lbScreenFilter));
    } else if (!_stricmp(a[0], "filter")) {   /* filter [N|name]: the screen filter */
        if (n >= 2) {
            int f = -1;
            for (int i = 0; i < LB_SCREEN_FILTERS; i++)
                if (!_stricmp(a[1], filter_key(i))) f = i;
            if (f < 0 && a[1][0] >= '0' && a[1][0] <= '9') f = atoi(a[1]);
            if (f >= 0 && f < LB_SCREEN_FILTERS) lbScreenFilter = f;
        }
        out("filter: %d %s%s (renderer %s)", lbScreenFilter, filter_name(lbScreenFilter),
            lbScreenFilter >= 2 && !LbScreenShaders() ? ", no GPU: shown as Sharp" : "", lbScreenRendererName);
    } else if (!_stricmp(a[0], "tech") && n >= 2) {
        int techlevel_set(int n);
        int t = atoi(a[1]);
        out(techlevel_set(t) ? "tech: tech level %d" : "tech: tech level %d when the next level starts", t < 1 ? 1 : t > 25 ? 25 : t);
    } else if (!_stricmp(a[0], "ai")) {
        if (n >= 2 && !ai_set(_stricmp(a[1], "off") != 0)) { out("ai: the call is not where v1.1 has it"); return; }
        out("ai: computer players %s", ai_state() ? "on" : "off (they make no new plans)");
    } else if (!_stricmp(a[0], "net")) {   /* net [log on|off]: network play (net.c) */
        void net_status(void (*o)(const char *, ...));
        void net_log(int on);
        void net_sim(const char *what, int v, void (*o)(const char *, ...));
        if (n >= 3 && !_stricmp(a[1], "auto")) { net_auto_set(a[2], n >= 4 ? atoi(a[3]) : 2); return; }
        if (n >= 3 && !_stricmp(a[1], "log")) net_log(_stricmp(a[2], "off") != 0);
        else if (n >= 2 && _stricmp(a[1], "log")) { net_sim(a[1], n >= 3 ? atoi(a[2]) : 0, out); return; }
        net_status(out);
    } else if (!_stricmp(a[0], "cheat")) {   /* no argument: show the state */
        if (n >= 2 && !_stricmp(a[1], "on")) D8(RUN_FLAGS_1) |= 0x10;
        else if (n >= 2) { D8(RUN_FLAGS_1) &= (uint8_t)~0x10; memset(DPTR(0x7fadc), 0, 9); }   /* and the typed SALMONAXE */
        out("cheat mode %s", D8(RUN_FLAGS_1) & 0x10 ? "on" : "off");
    } else out("unknown or incomplete: %s (try help)", a[0]);
}

/* The computer players: the turn's loop at 0x4aedd calls Computer::Update
 * (0x1c8a0, eax = &computers[i], data 0x82c8c, 0x6be bytes each) for each
 * player whose byte +2 is set (players 0x17a3c, 0x70d each). "ai off" turns
 * that call at 0x4af0b into a 5-byte nop, so the enemies stop planning (their
 * specialists and creatures finish what they were doing, and creatures still
 * act on their own instincts); "ai on" puts it back. GWPORT_AI=0 (run-test
 * -NoAI) starts with it off. */
#define AI_CALL 0x4af0b
static int ai_state(void)
{
    return *(const uint8_t *)(uintptr_t)(g_code_base + AI_CALL) == 0xE8;
}
static int ai_set(int on)
{
    static const uint8_t nop5[5] = {0x0f, 0x1f, 0x44, 0x00, 0x00};
    static uint8_t orig[5];
    uint8_t *p = (uint8_t *)(uintptr_t)(g_code_base + AI_CALL);
    if (!orig[0]) {
        int32_t rel;
        memcpy(&rel, p + 1, 4);
        if (p[0] != 0xE8 || AI_CALL + 5 + (uint32_t)rel != 0x1c8a0) return 0;   /* not v1.1 */
        memcpy(orig, p, 5);
    }
    memcpy(p, on ? orig : nop5, 5);
    return 1;
}

/* "group creature I J ... spec K L ...": your things as a box group, as
 * GroupSelect::GroupSelectThings (0xe1e0) builds it: GroupSelect at data
 * 0x85bb6 (GWRecomp grouppad.hpp; v1.1 offsets): +4 the creatures' thing
 * indices (Thing +0xf, s16 x 300), +0x264 their count, +0x266 the number of
 * specialists, +0x26d a bit per specialist (bit i = the player's slot i,
 * player +4 + i = the spec number); then the level's GroupPad (data 0x85b93)
 * is opened as after a box (0x1145d: 0x5bca0, edx 0). "group clear" empties it. */
#define GROUP        0x85bb6
#define GROUP_PAD    0x85b93
#define F_OPEN_PAD   0x5bca0
static void cmd_group(int n, char **a)
{
    uint8_t *g = (uint8_t *)DPTR(GROUP);
    uint8_t me = D8(CUR_PLAYER);
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + PLAYER_SIZE * (uint32_t)me);
    if (!in_level()) { out("group: not in a level"); return; }
    *(uint16_t *)(g + 0x264) = 0;
    g[0x266] = 0;
    g[0x26d] = 0;
    if (!_stricmp(a[1], "clear")) { out("group: cleared"); return; }
    int kind = -1, nc = 0, ns = 0;
    for (int i = 1; i < n; i++) {
        if (!_stricmp(a[i], "creature")) { kind = T_CRE; continue; }
        if (!_stricmp(a[i], "spec")) { kind = T_SPEC; continue; }
        int k = atoi(a[i]);
        if (kind == T_CRE && k >= 0 && k < CRE_COUNT) {
            const uint8_t *c = (const uint8_t *)DPTR(CRE_TABLE + CRE_SIZE * (uint32_t)k);
            if (c[6] != 1 || c[24] != me || nc >= 300) { out("group: creature %d is not yours", k); continue; }
            ((int16_t *)(g + 4))[nc++] = *(const int16_t *)(c + 0xf);
        } else if (kind == T_SPEC) {
            int slot = -1;
            for (int j = 0; j < (int8_t)pl[3] && j < 8; j++)
                if ((int8_t)pl[4 + j] == k) slot = j;
            if (slot < 0) { out("group: spec %d is not yours", k); continue; }
            if (!(g[0x26d] & (1 << slot))) { g[0x26d] |= (uint8_t)(1 << slot); ns++; }
        } else out("group: creature|spec, then numbers");
    }
    *(uint16_t *)(g + 0x264) = (uint16_t)nc;
    g[0x266] = (uint8_t)ns;
    if (nc + ns) GAME_CALL(F_OPEN_PAD, g_data_base + GROUP_PAD, 0, 0, 0);
    out("group: %d creatures, %d specialists (mask 0x%02x)", nc, ns, g[0x26d]);
}

static const char *screen_name(uint32_t ifc)
{
    static char buf[24];
    if (!ifc) return "switching";
    uint32_t o = ifc - g_data_base;
    if (o == IFC_LEVEL) return "level";
    if (o == IFC_MAIN_MENU) return "menu";
    if (o == IFC_OPTIONS) return "options";
    snprintf(buf, sizeof buf, "screen %06lx", (unsigned long)o);
    return buf;
}

/* Screen changes, logged with the game clock (SDL ms, the clock of
 * GWPORT_KEYS / GWPORT_SHOTS / GWPORT_CMDS), so scripts can be timed from
 * the log; a level's first turn is logged once it runs. */
static uint32_t cur_ifc, level_turn0;
static uint64_t ifc_since;
static int level_reported;
static void watch_screen(void)
{
    uint32_t ifc = D32(IFC_CURRENT);
    uint64_t t = SDL_GetTicks();
    if (ifc != cur_ifc) {
        gw_log("screen: %s -> %s at %llu ms", screen_name(cur_ifc), screen_name(ifc),
               (unsigned long long)t);
        cur_ifc = ifc;
        ifc_since = t;
        level_reported = 0;
        switch_pending = 0;
        level_turn0 = D32(TURN);
    }
    if (ifc == g_data_base + IFC_LEVEL && !level_reported && !switch_pending && D32(TURN) != level_turn0) {
        level_reported = 1;
        uint32_t pl = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
        gw_log("screen: level running at %llu ms (%llu ms after the switch), turn %lu, player %d level byte %d",
               (unsigned long long)t, (unsigned long long)(t - ifc_since), (unsigned long)D32(TURN),
               D8(CUR_PLAYER), (int8_t)D8(pl + PLAYER_LEVEL));
    }
}

/* "wait level|menu|options|net", "wait turn N": the script waits there; for level until its
 * turns run */
static int auto_mode, auto_state, auto_players = 2;   /* net auto (below) */
static uint64_t auto_at;
static int wait_done(const char *what, unsigned long n)
{
    if (!_stricmp(what, "level")) return level_reported && !switch_pending;
    if (!_stricmp(what, "turn")) return level_reported && D32(TURN) >= n;
    if (!_stricmp(what, "net")) return !auto_mode || auto_state >= 9;
    if (!_stricmp(what, "menu")) return cur_ifc == g_data_base + IFC_MAIN_MENU;
    if (!_stricmp(what, "options")) return cur_ifc == g_data_base + IFC_OPTIONS;
    return 1;
}

/* net auto host [N] | join | off (or GWPORT_NETAUTO=host [N] | join): a
 * network game without clicking. It drives the Multiplay screen by its
 * state, not by time: the main menu's MULTIPLAY, then the host's NEW and,
 * once N players are in the library's list (0xa25a1), OK; the client waits
 * for a session announcement, picks the first row and JOINs (again after
 * 4 s if it is not in the list). Done when the level runs. */
#define IFC_MULTIPLAY 0x858e9
#define NET_COUNT     0xa25a1
unsigned long net_sessions_heard(void);
static void auto_click(int x, int y, const char *what)
{
    LbInputMouseMove(x, y);
    LbInputMouseButton(0, 1);
    rel_button = 0;
    rel_at = GetTickCount() + 150;
    gw_log("auto click: %s (%d,%d) at %llu ms", what, x, y, (unsigned long long)SDL_GetTicks());
}
static void net_auto_set(const char *how, int n)
{
    auto_mode = !_stricmp(how, "host") ? 1 : !_stricmp(how, "join") ? 2 : 0;
    auto_players = n >= 2 && n <= 4 ? n : 2;
    auto_state = 0;
    auto_at = 0;
    if (auto_mode == 1) gw_log("net auto: host, starts with %d players", auto_players);
    else if (auto_mode == 2) gw_log("net auto: join the first session");
}
static void net_auto_poll(void)
{
    uint64_t now = SDL_GetTicks();
    if (!auto_mode || auto_state >= 9 || now < auto_at || rel_at) return;
    int in_menu = cur_ifc == g_data_base + IFC_MAIN_MENU;
    int in_multi = cur_ifc == g_data_base + IFC_MULTIPLAY;
    int settled = now - ifc_since >= 500;
    switch (auto_state) {
    case 0:   /* the main menu */
        if (in_menu && settled) { auto_click(313, 193, "MULTIPLAY"); auto_state = 1; auto_at = now + 3000; }
        break;
    case 1:   /* the Multiplay screen */
        if (in_multi && settled) {
            if (auto_mode == 1) { auto_click(430, 151, "NEW"); auto_state = 2; auto_at = now + 500; }
            else auto_state = 4;
        } else if (in_menu) auto_state = 0;   /* the click got lost: again */
        break;
    case 2:   /* host: the players */
        if (D8(NET_COUNT) >= auto_players) { gw_log("net auto: %d players in", D8(NET_COUNT)); auto_state = 3; auto_at = now + 1000; }
        break;
    case 3:
        auto_click(272, 437, "OK, start");
        auto_state = 8;
        break;
    case 4:   /* client: a session announced */
        if (in_multi && net_sessions_heard() >= 2) { auto_click(200, 230, "the first session"); auto_state = 5; auto_at = now + 300; }
        break;
    case 5:
        auto_click(430, 168, "JOIN");
        auto_state = 6;
        auto_at = now + 4000;
        break;
    case 6:
        if (D8(NET_COUNT) >= 2) { gw_log("net auto: joined, %d players", D8(NET_COUNT)); auto_state = 8; }
        else if (in_multi) auto_state = 4;   /* not taken: again */
        break;
    case 8:   /* until the level runs */
        if (level_reported) { gw_log("net auto: in the game at %llu ms", (unsigned long long)now); auto_state = 9; }
        break;
    }
}

/* start N: a new single-player game at level N, with no briefing to click
 * through. From the main menu: SINGLE PLAYER (320, 100). The briefing
 * screen (interface 0x86a11, the subobject at +0x9d1 of the briefing
 * object 0x86040; no planet to choose) sets the level up in its first
 * animation stages (object +0x9a9: 0, 1, 2, 3, then 7 = the text typing,
 * ~2 s); a click at stage 9 starts the level (0x7b11: +0x9b7 = 1,
 * IFCBase::plugIn 0x157ec = 0x85eb0, the level loader, pullOut 0x157f0 =
 * the briefing). Once the stage is back at 7 the level byte (player +0x6e7)
 * is set to N - 1 and that switch is made at once. Done when the level
 * runs (`wait level`). */
#define IFC_BRIEFING 0x86a11
#define IFC_PLUG_IN  0x157ec
#define IFC_PULL_OUT 0x157f0
#define IFC_LOADER   0x85eb0
#define BRIEF_OBJ    0x86040     /* the briefing object; its interface is +0x9d1 */
#define BRIEF_STAGE  0x9a9
#define BRIEF_GO     0x9b7
static int start_state, start_level, start_brief;   /* start_brief: stay on the briefing */

/* The main menu's SINGLE PLAYER, as its Update (0x60eb0, IFCTitle; hit
 * test 0x98ed0, ids 0..3 through the table at 0x60e9c) does it for id 0
 * (0x60ed9) with the mouse released (0x9f49c bit 3): when the game is
 * installed (0x17662 bit 0; else it quits with a message, as the options'
 * Load) the local player is cleared (0x86c10, memset: eax, dl, ebx) and set
 * up (0x659f0: eax the player, edx 0, ebx 0x96), 0x96 bytes at 0x1aee2
 * cleared, the click sound played (0x268b0, left out here), and the
 * briefing plugged in (0x157ec = 0x86a11, 0x157f0 = the menu). Without
 * moving the pointer or clicking (user, 2026-12-20). 0: not done. */
#define F_MEMSET      0x86c10
#define F_PLAYER_NEW  0x659f0
#define TITLE_CLEARED 0x1aee2
#define GAME_FLAGS    0x17662   /* bit 0: installed (SINGLE PLAYER and Load test it) */
static int title_single_player(void)
{
    if (cur_ifc != g_data_base + IFC_MAIN_MENU || !(D8(GAME_FLAGS) & 1)) return 0;
    uint32_t pl = g_data_base + PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
    GAME_CALL(F_MEMSET, pl, 0, PLAYER_SIZE, 0);
    GAME_CALL(F_PLAYER_NEW, pl, 0, 0x96, 0);
    GAME_CALL(F_MEMSET, g_data_base + TITLE_CLEARED, 0, 0x96, 0);
    D32(IFC_PLUG_IN) = g_data_base + IFC_BRIEFING;
    D32(IFC_PULL_OUT) = cur_ifc;
    return 1;
}
static uint64_t start_at;
static void start_poll(void)
{
    uint64_t now = SDL_GetTicks();
    if (!start_state) return;
    int in_menu = cur_ifc == g_data_base + IFC_MAIN_MENU;
    int in_brief = cur_ifc == g_data_base + IFC_BRIEFING;
    if (start_state == 1 && !in_brief) {   /* the level byte, every frame until the briefing reads it */
        uint32_t pl = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
        D8(pl + PLAYER_LEVEL) = (uint8_t)(start_level - 1);
    }
    if (now < start_at || rel_at) return;
    switch (start_state) {
    case 1:   /* the main menu */
        if (in_brief) start_state = 2;
        else if (in_menu && title_single_player()) {
            uint32_t pl = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
            D8(pl + PLAYER_LEVEL) = (uint8_t)(start_level - 1);   /* the clear took it */
            gw_log("start: SINGLE PLAYER called at %llu ms", (unsigned long long)now);
            start_at = now + 2000;
        } else if (in_menu && now - ifc_since >= 1500) { auto_click(320, 100, "start: SINGLE PLAYER (game flag 0x17662 not set)"); start_at = now + 2000; }
        break;
    case 2:   /* the briefing: its stage is reset to 0 when it opens */
        if (in_brief && D8(BRIEF_OBJ + BRIEF_STAGE) < 7) {
            /* the level byte before the briefing sets the level up */
            uint32_t pl = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
            D8(pl + PLAYER_LEVEL) = (uint8_t)(start_level - 1);
            gw_log("start: level %d set at briefing stage %d", start_level, D8(BRIEF_OBJ + BRIEF_STAGE));
            start_state = start_brief ? 0 : 3;
        }
        break;
    case 3: { /* stage 7: set up, the text typing; straight on */
        if (!in_brief || D8(BRIEF_OBJ + BRIEF_STAGE) < 7) break;
        uint32_t pl = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER);
        D8(pl + PLAYER_LEVEL) = (uint8_t)(start_level - 1);
        D8(BRIEF_OBJ + BRIEF_GO) = 1;
        D32(IFC_PLUG_IN) = g_data_base + IFC_LOADER;
        D32(IFC_PULL_OUT) = g_data_base + IFC_BRIEFING;
        gw_log("start: briefing skipped at %llu ms, level %d", (unsigned long long)now, start_level);
        start_state = 4;
        break;
    }
    case 4:
        if (level_reported) {
            gw_log("start: level %d running at %llu ms", start_level, (unsigned long long)now);
            start_state = 0;
        }
        break;
    }
}

static void start_begin(int level, int brief)
{
    start_brief = brief;
    if (level < 1 || level > 24) { out("start: level 1..24"); return; }
    if (cur_ifc != g_data_base + IFC_MAIN_MENU && cur_ifc != g_data_base + IFC_BRIEFING) {
        out("start: from the main menu or the briefing screen");
        return;
    }
    start_level = level;
    /* on a briefing already set up: straight on */
    start_state = cur_ifc == g_data_base + IFC_BRIEFING && D8(BRIEF_OBJ + BRIEF_STAGE) >= 7 ? 3 : 1;
    start_at = 0;
    out("start: level %d", level);
}

/* team [nolaunch]: on a level's SELECT TEAM panel (the landing pad panel,
 * from level 3 on), one specialist of each class into the team, then the
 * big red button lands the rocket. The crew grid has a cell per class
 * (engineer top left, botanist top right, geneticist bottom left, ranger
 * bottom right); a click on a cell adds that class's next specialist
 * (GWRecomp ClonePad::FindBestSpecialist). An empty class has no figure
 * and the click does nothing. The ship's crew (player +0x15, TheShip:
 * numCrew, crew[32] of 36 bytes: name[20], sex, race +21, class +22,
 * ability +23, flags +32, bit 0 = landed) is logged. */
#define SHIP_OFF   0x15
#define CUR_PAD_PTR 0x859bc   /* the side panel's open pad */
#define CLONE_PAD  0x85b89    /* the landing pad panel (GWRecomp ClonePad) */
#define CREW_SIZE  36
static int team_step = -1, team_launch;
static uint64_t team_at;
static void cmd_team(int launch)
{
    static const char *cls[4] = {"engineer", "botanist", "geneticist", "ranger"};
    uint32_t ship = PLAYERS + PLAYER_SIZE * D8(CUR_PLAYER) + SHIP_OFF;
    int n = D8(ship);
    if (D32(CUR_PAD_PTR) != g_data_base + CLONE_PAD) {
        out("team: no SELECT TEAM panel (levels 1..3 land their team by themselves)");
        return;
    }
    if (n < 1 || n > 32) { out("team: no crew (%d)", n); return; }
    int per[4] = {0};
    for (int i = 0; i < n; i++) {
        uint32_t s = ship + 1 + CREW_SIZE * (uint32_t)i;
        if (D8(s + 22) < 4 && !(D8(s + 32) & 1)) per[D8(s + 22)]++;
    }
    out("team: crew %d: %d %s, %d %s, %d %s, %d %s (the game picks the best of each)", n,
        per[0], cls[0], per[1], cls[1], per[2], cls[2], per[3], cls[3]);
    D8(0x80bfc + 0x48) = 0;   /* the SELECT TEAM help bubble */
    team_launch = launch;
    team_step = 0;
    team_at = 0;
}
static void team_poll(void)
{
    static const short cell[5][2] = {{31, 204}, {75, 206}, {31, 240}, {75, 242}, {40, 357}};
    uint64_t now = SDL_GetTicks();
    if (team_step < 0 || now < team_at || rel_at) return;
    if (team_step == 4 && !team_launch) { team_step = -1; return; }
    auto_click(cell[team_step][0], cell[team_step][1], team_step < 4 ? "team: crew cell" : "team: the red button");
    team_at = now + 400;
    if (++team_step > 4) team_step = -1;
}

/* GWPORT_CMDS: "ms:command;+ms:command;..." (ms from the start, +ms after
 * the previous step) */
static char *script;
static char *script_pos;
static uint64_t step_ms;      /* when the previous step ran */

void debugcmd_poll(void);
void debugcmd_poll(void)
{
    static int init;
    static DWORD file_at;
    DWORD now = GetTickCount();
    if (!init) {
        init = 1;
        debugcmd_settings();
        const char *e = getenv("GWPORT_CMDS");
        if (e && *e) script = script_pos = _strdup(e);
        e = getenv("GWPORT_NETAUTO");   /* "host [N]" or "join" */
        if (e && *e) {
            char how[8] = "";
            int pn = 2;
            sscanf(e, "%7s %d", how, &pn);
            net_auto_set(how, pn);
        }
        e = getenv("GWPORT_START");   /* "N" or "N brief": the launcher's Play from level */
        if (e && *e) {
            int lv = atoi(e);
            if (lv >= 1 && lv <= 25) {
                start_level = lv;
                start_brief = strstr(e, "brief") != NULL;
                start_state = 1;   /* waits for the main menu */
                start_at = 0;
                gw_log("start: level %d from GWPORT_START%s", lv, start_brief ? ", to its briefing" : "");
            }
        }
        e = getenv("GWPORT_AI");
        if (e && *e == '0' && ai_set(0)) gw_log("ai: computer players off (GWPORT_AI=0)");
    }
    if (press_button >= 0 && (int32_t)(now - press_at) >= 0) {
        double px, py;
        long cx, cy;
        if (press_kind >= 0 && thing_xy(press_kind, press_idx, &px, &py) && screen_of(px, py, &cx, &cy))
            LbInputMouseMove(cx, cy);
        press_kind = -1;
        LbInputMouseButton(press_button, 1);
        rel_button = press_button;
        rel_at = now + 150;
        press_button = -1;
    }
    if (rel_at && (int32_t)(now - rel_at) >= 0) {
        if (rel_button >= 0) LbInputMouseButton(rel_button, 0);
        if (rel_key >= 0) LbInputKey((unsigned)rel_key, 0, 0);
        if (rel_key >= 0) out("key %02x released", rel_key);
        rel_button = rel_key = -1;
        rel_at = 0;
    }
    if (hold_key >= 0 && (int32_t)(now - hold_at) >= 0) {
        LbInputKey((unsigned)hold_key, 0, 0);
        out("hold: key %02x released", hold_key);
        hold_key = -1;
    }
    if (rel_hotkey >= 0 && (int32_t)(now - rel_hotkey_at) >= 0) {
        lbKeyHook(rel_hotkey, 0, 0);
        out("hotkey %d released", rel_hotkey);
        rel_hotkey = -1;
    }
    watch_screen();
    net_auto_poll();
    start_poll();
    team_poll();
    gridwatch_poll();
    if (zoom_left && SDL_GetTicks() >= zoom_at) {
        int d = zoom_left > 0 ? 1 : -1;
        if (lbMouseWheel) lbMouseWheel((float)d);
        zoom_left -= d;
        zoom_at = SDL_GetTicks() + 150;
    }
    while (script_pos && *script_pos && !rel_at) {
        /* "MS:cmd", "+MS:cmd", or a bare "cmd" (= "+0:cmd") */
        char *q = script_pos + (script_pos[0] == '+');
        while (*q >= '0' && *q <= '9') q++;
        int timed = *q == ':' && q > script_pos + (script_pos[0] == '+');
        char *colon = timed ? q : script_pos - 1;
        uint64_t at = !timed ? step_ms
                    : script_pos[0] == '+' ? step_ms + strtoul(script_pos + 1, NULL, 10)
                                           : strtoul(script_pos, NULL, 10);
        if (SDL_GetTicks() < at) break;
        const char *c = colon + 1;
        while (*c == ' ') c++;
        if (!_strnicmp(c, "wait ", 5)) {
            char what[16] = "";
            unsigned long wn = 0;
            sscanf(c + 5, "%15[a-z] %lu", what, &wn);
            if (!wait_done(what, wn)) break;
        }
        step_ms = SDL_GetTicks();
        char *end = strchr(colon + 1, ';');
        char line[512];
        size_t len = end ? (size_t)(end - colon - 1) : strlen(colon + 1);
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, colon + 1, len);
        line[len] = 0;
        script_pos = end ? end + 1 : NULL;
        run(line);
    }
    /* GWPORT_CMDS_EXIT=MS (run-test.ps1 unless -Linger): quit MS after the
     * script's last step (and its key / button release) */
    static uint64_t quit_at;
    if (script && (!script_pos || !*script_pos) && !rel_at && !quit_at) {
        const char *e = getenv("GWPORT_CMDS_EXIT");
        if (e && *e) {
            quit_at = SDL_GetTicks() + strtoul(e, NULL, 10) + 1;
            gw_log("cmd: script done, quitting in %s ms", e);
        } else quit_at = (uint64_t)-1;
    }
    if (quit_at && quit_at != (uint64_t)-1 && SDL_GetTicks() >= quit_at) {
        gw_log("cmd: script done, quit");
        gw_exit(0);
    }
    if (now - file_at >= 200 && !rel_at) {
        file_at = now;
        FILE *f = fopen("gwcmd.txt", "r");
        if (f) {
            char lines[64][512];
            int n = 0;
            while (n < 64 && fgets(lines[n], sizeof lines[n], f)) n++;
            fclose(f);
            DeleteFileA("gwcmd.txt");
            for (int i = 0; i < n; i++) run(lines[i]);
        }
    }
}

/* The options the game runs with, so a test knows which controls and views
 * are on: the GWPORT_* variables (the launcher sets them from gwport.ini;
 * an unset one means the port default shown) and the live values. */
void debugcmd_settings(void)
{
    struct { const char *var, *unset; } s[] = {
        {"GWPORT_MODE", "classic 640x480 view"},
        {"GWPORT_CONTROLS", "classic v1.1: left selects / moves / orders on a target, right deselects"},
        {"GWPORT_PANEL", "original panel size"},
        {"GWPORT_FULLSCREEN", "window"},
        {"GWPORT_FILTER", "sharp"},
        {"GWPORT_EPX", "off"},
        {"GWPORT_BLUEPRINT_ALPHA", "120 (queued buildings' blue, 1..255 opacity)"},
        {"GWPORT_CONSOLE", "no console; the log is gwport.log in the game folder (1: console + logs\\ beside gwport.exe)"},
        {"GWPORT_NTSC", "off"},
        {"GWPORT_FPS_LIMIT", "game default"},
        {"GWPORT_VSYNC", "on"},
        {"GWPORT_WATER_FX", "effects on"},
        {"GWPORT_WATER_LAYERS", "all layers"},
        {"GWPORT_WASD", "WASD scrolls"},
        {"GWPORT_SCROLL_SPEED", "port default"},
        {"GWPORT_EDGE_SCROLL", "the pointer on an edge scrolls"},
        {"GWPORT_AI", "computer players on (0: off, debug)"},
        {"GWPORT_PRESENT_FPS", "in-between pictures on (Modern wide)"},
        {"GWPORT_GLIDE", "smooth glide on"},
        {"GWPORT_GPU", "GPU renderer (Direct3D 12) with the shader filters (0: SDL's default renderer)"},
        {"GWPORT_GPU_DEBUG", "off (1: Direct3D 12 debug layer, SDL messages on stderr; slow)"},
        {"GWPORT_PLANT_BALANCE", "plants spread more slowly from 256 plants (0: as v1.1)"},
        {"GWPORT_DEBUG", "cheat mode off at start"},
        {"GWPORT_NO_FIX", "original-game fixes on"},
        {"GWPORT_LOAD", "no autoload"},
        {"GWPORT_START", "no new game at a level (N or \"N brief\": the launcher's Play from level)"},
    };
    gw_log("settings:");
    for (unsigned i = 0; i < sizeof s / sizeof s[0]; i++) {
        const char *v = getenv(s[i].var);
        if (v && *v) gw_log("  %-20s = %s", s[i].var, v);
        else gw_log("  %-20s   (unset: %s)", s[i].var, s[i].unset);
    }
    extern unsigned int lbFrameRateLimit;
    extern int lbScreenFilter, lbScreenVSync;
    gw_log("  live: turns/s %u, vsync %d, filter %s, epx %d, ntsc %s, renderer %s", lbFrameRateLimit, lbScreenVSync,
           filter_name(lbScreenFilter), lbScreenEpx, ntsc_name(lbScreenNtsc), lbScreenRendererName);
    const char *c = getenv("GWPORT_CONTROLS");
    gw_log("  => %s controls", c && !_stricmp(c, "modern") ? "MODERN (map: right click moves/orders, left on ground deselects)"
                                                       : "CLASSIC v1.1 (map: left selects / moves / orders on a target, right deselects)");
    for (char **e = _environ; e && *e; e++)
        if (!strncmp(*e, "GWPORT_", 7)) {
            int known = 0;
            for (unsigned i = 0; i < sizeof s / sizeof s[0]; i++)
                if (!strncmp(*e, s[i].var, strlen(s[i].var)) && (*e)[strlen(s[i].var)] == '=') known = 1;
            if (!known) gw_log("  also %s", *e);
        }
}
