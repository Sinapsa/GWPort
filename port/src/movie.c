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

/* the original player (stub from docs/gw_v11_symbols.md) */
uint32_t play_smacker_file(const char *path, uint32_t edx, uint32_t flags, uint32_t ecx);

static int skip_intro, skip_all;

uint32_t movie_play(const char *path, uint32_t edx, uint32_t flags, uint32_t ecx)
{
    if (skip_all) {
        gw_log("movie skipped: %s", path);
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
    return play_smacker_file(path, edx, flags, ecx);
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
