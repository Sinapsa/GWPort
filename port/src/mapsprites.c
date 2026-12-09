/* Map sprites on screens other than 640x480 (grid sizing step 4).
 *
 * MapDisplay::PutThingInBucket (0x68b30) sorts the things in view into
 * buckets by screen row: MapDisplay::buckets[480] (+0xa3b), with things
 * above the screen in bucket 0 and below it in bucket 479. StaticSetZones
 * (0x69100) and DrawMapSprites (0x69320) walk the buckets from +0xa3b up to
 * +0x11bb (numBucketThings, the field after the array). A taller screen
 * would index past the array, so:
 *
 *  - the buckets move to map_buckets[] here: the mapDisplay object is the
 *    global at data 0x6cd70 (every caller passes it), so its md-relative
 *    displacements +0xa3b / +0x11bb can point at this array instead;
 *  - the "below the screen" bucket 479 becomes height - 1;
 *  - the clip-window resets 0x5ee60(0, 0, 640, 480) at the end of
 *    StaticSetZones and DrawMapSprites use the screen size.
 *
 * At 640x480 this behaves exactly as the original. GWPORT_NO_ER=1 leaves
 * these patches out too (original code for A/B runs). */
#include <stdint.h>
#include <stdlib.h>

#include "game.h"
#include "trap.h"

#define MAP_DISPLAY       0x6cd70   /* data offset of the mapDisplay object */
#define MD_BUCKETS        0xa3b     /* MapBucketThing *buckets[480] */
#define MD_BUCKETS_END    0x11bb    /* numBucketThings, right after the array */
#define MAX_BUCKETS       2048

static uint32_t map_buckets[MAX_BUCKETS];   /* MapBucketThing * */

static void patch32(uint32_t off, uint32_t expect, uint32_t value)
{
    uint32_t *p = (uint32_t *)CODE(off);
    if (*p != expect)
        gw_fatal("map sprites: patch at %06x: expected %08x, found %08x - wrong GW.EXE version?",
                 off, expect, *p);
    *p = value;
}

static void patch16_data(uint32_t off, uint16_t expect, uint16_t value)
{
    if (D16(off) != expect)
        gw_fatal("map sprites: data at %06x: expected %04x, found %04x - wrong GW.EXE version?",
                 off, expect, D16(off));
    D16(off) = value;
}

void map_sprites_install(int width, int height)
{
    const char *off = getenv("GWPORT_NO_ER");
    if (off && *off && *off != '0')
        return;
    int buckets = height < 480 ? 480 : height;
    if (buckets > MAX_BUCKETS)
        gw_fatal("map sprites: screen height %d over %d", height, MAX_BUCKETS);
    uint32_t md = g_data_base + MAP_DISPLAY;

    /* md-relative displacements of buckets[]: PutThingInBucket (5),
     * StaticSetZones and DrawMapSprites (start of their walk) */
    static const uint32_t base_sites[] = {0x68c7f, 0x68cc8, 0x68d19, 0x68d4d, 0x68d7f, 0x6919b, 0x6936b};
    for (unsigned i = 0; i < sizeof base_sites / sizeof base_sites[0]; i++)
        patch32(base_sites[i], MD_BUCKETS, (uint32_t)(uintptr_t)map_buckets - md);
    /* end of the walk in StaticSetZones (lea) and DrawMapSprites (add) */
    static const uint32_t end_sites[] = {0x691af, 0x6937e};
    for (unsigned i = 0; i < sizeof end_sites / sizeof end_sites[0]; i++)
        patch32(end_sites[i], MD_BUCKETS_END, (uint32_t)(uintptr_t)(map_buckets + buckets) - md);
    /* PutThingInBucket: bucket for things below the screen */
    patch32(0x68c3d, 479, (uint32_t)(buckets - 1));
    /* clip window reset to the whole screen */
    patch32(0x692f7, 480, (uint32_t)height);
    patch32(0x692fc, 640, (uint32_t)width);
    patch32(0x694e7, 480, (uint32_t)height);
    patch32(0x694ec, 640, (uint32_t)width);

    /* Inlined MapDisplay::IsOnScreen(x, y) (out of line at 0x154e0, never
     * called): 0 <= x < 640 - leftEdge && 0 <= y < 480. Map overlays use it
     * to skip things off screen: the selection arrow over people, the range
     * markers of ProjectLine (0x6bf1e) / ProjectCircle (0x6c157), ...
     * Pairs: imm32 of `mov $640, reg`, imm32 of `cmp $480, eax`. */
    static const uint32_t on_screen[][2] = {
        {0xe802, 0xe825}, {0xe880, 0xe89b}, {0x12e6d, 0x12e88}, {0x154ef, 0x15507},
        {0x46ee5, 0x46f00}, {0x54739, 0x54754}, {0x5ba3a, 0x5ba55}, {0x5c644, 0x5c65e},
        {0x6bf1e, 0x6bf32}, {0x6c157, 0x6c16b},
    };
    for (unsigned i = 0; i < sizeof on_screen / sizeof on_screen[0]; i++) {
        patch32(on_screen[i][0], 640, (uint32_t)width);
        patch32(on_screen[i][1], 480, (uint32_t)height);
    }
    /* The planetside gadget table (data 0x65b8, the creature circles of the
     * panel follow it) starts with a full-screen gadget, id 5: the map.
     * Clicks, the building ghost and the walk-target flag need the pointer
     * inside it. */
    patch16_data(0x65c0, 640, (uint16_t)width);
    patch16_data(0x65c2, 480, (uint16_t)height);

    /* the overlay drawer after 0x54739: clip window (640 - leftEdge) x 480
     * while drawing, then reset to 640 x 480 */
    patch32(0x54769, 640, (uint32_t)width);
    patch32(0x54770, 480, (uint32_t)height);
    patch32(0x54813, 640, (uint32_t)width);
    patch32(0x5480e, 480, (uint32_t)height);
}

/* The patches assume the map display is the global object. */
void map_sprites_check(const void *md)
{
    if ((uintptr_t)md != g_data_base + MAP_DISPLAY)
        gw_fatal("map sprites: MapDisplay at %p, expected the global at data %06x", md, MAP_DISPLAY);
}
