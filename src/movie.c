/* Movie options.
 *
 * GWPORT_NOINTRO=1 skips the movies under intro\ (Bullfrog logo, intro,
 * title and the single-player intro). GWPORT_NOMOVIES=1 skips every movie
 * (also the briefings and level movies), e.g. while the sound is worked on. The game plays every movie through one
 * call to the Smacker player at 0x82add (inside 0x829d0, which also switches
 * the screen mode around the movie); that call is redirected here, so the
 * mode switches still happen. */
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "hook.h"
#include "trap.h"
#include "game.h"

int LbPaletteSet(const unsigned char *palette);   /* bflibrary (TbResult) */

/* the original player (stub from docs/gw_v11_symbols.md) */
uint32_t play_smacker_file(const char *path, uint32_t edx, uint32_t flags, uint32_t ecx);

static int skip_intro, skip_all;

/* The end of a level (PlugIn 0x62240 / 0x62530) loads data\\winscr.pal or
 * losescr.pal (its pointer at 0x85ed6 / 0x85efa) but leaves putting it on
 * the screen to the biowin / biolose film, which ends on the same picture.
 * A skipped film left the screen black (palette faded out with the level):
 * after these two films the palette is set here. */
static void end_palette(const char *path)
{
    char low[128];
    size_t i;
    for (i = 0; path[i] && i < sizeof(low) - 1; i++)
        low[i] = (char)tolower((unsigned char)path[i]);
    low[i] = 0;
    uint32_t at = strstr(low, "biowin") ? 0x85ed6 : strstr(low, "biolose") ? 0x85efa : 0;
    if (at && D32(at)) LbPaletteSet((const unsigned char *)(uintptr_t)D32(at));
}

uint32_t movie_play(const char *path, uint32_t edx, uint32_t flags, uint32_t ecx)
{
    if (skip_all) {
        gw_log("movie skipped: %s", path);
        end_palette(path);
        return 1;
    }
    if (skip_intro) {
        char low[128];
        size_t i;
        for (i = 0; path[i] && i < sizeof(low) - 1; i++)
            low[i] = (char)tolower((unsigned char)path[i]);
        low[i] = 0;
        if (strstr(low, "intro\\")) {
            gw_log("movie skipped: %s", path);
            return 1;
        }
    }
    uint32_t r = play_smacker_file(path, edx, flags, ecx);
    end_palette(path);
    return r;
}

/* thunk from hookthunk.S */
extern char wct_movie_play[];

void movie_hooks_install(void)
{
    const char *e = getenv("GWPORT_NOINTRO");
    skip_intro = e && *e && *e != '0';
    e = getenv("GWPORT_NOMOVIES");
    skip_all = e && *e && *e != '0';
    if (skip_intro || skip_all)
        hook_call(0x82add, wct_movie_play, 0x9e2d0);
}
