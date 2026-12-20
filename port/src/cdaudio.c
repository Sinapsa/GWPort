/* CD audio replacement.
 *
 * The game plays its music as CD audio tracks through the sound library's
 * cd_ctrl module (MSCDEX). We replace that module:
 *   - cd_init fills the library's table of contents (track starts, lengths,
 *     audio flags, drive) from the music files in the game's MUSIC folder,
 *     so the game's own track queries keep working unchanged;
 *   - play/stop/resume/volume are routed to our music player.
 *
 * The CD itself becomes a virtual drive (see dos.c), which also satisfies the
 * game's "CD present" check without patching it out. */
#include "trap.h"

#include <stdio.h>
#include <string.h>

#include "hook.h"
#include "ail_sdl.h"

extern uint32_t g_data_base;

/* S.EXE (s_exe.c) links the same cd_ctrl module: its code is GW.EXE's
 * address - 0x7c9a0 (cd_init 0x2cb80, play 0x2c910), its data GW.EXE's +
 * 0xc81d8 in S.EXE's object 2 (0xa1288 -> 0x169460). It plays track 5
 * (0x1bfb0) in the credits and the game. */
#define S_CD_CODE_SHIFT 0x7c9a0
#define S_CD_DATA_SHIFT 0xc81d8
static uint32_t data_shift;

#define D8(off)  (*(uint8_t *)(uintptr_t)(g_data_base + data_shift + (off)))
#define D16(off) (*(uint16_t *)(uintptr_t)(g_data_base + data_shift + (off)))
#define D32(off) (*(uint32_t *)(uintptr_t)(g_data_base + data_shift + (off)))

/* cd_ctrl data in GW.EXE v1.1 (object 3) */
#define CD_TRACK_START   0xa0f08  /* uint32[track], in 1/75 s frames */
#define CD_TRACK_LENGTH  0xa1094  /* uint32[track], frames */
#define CD_TRACK_AUDIO   0xa1220  /* uint8[track], non-zero for audio */
#define CD_FIRST_TRACK   0xa1283  /* uint8 */
#define CD_LAST_TRACK    0xa1284  /* uint8 */
#define CD_DRIVE         0xa1292  /* uint16, 0 = A: */
#define CD_NUM_TRACKS    0xa12a6  /* uint8 */

#define FRAMES_PER_SEC 75
#define MAX_TRACKS 99

/* virtual CD drive letter, shared with the DOS layer */
char g_cd_letter = 'Q';

static int num_tracks;
static int volume = 255;

/* Track 1 is the data track. Audio tracks 2..N+1 are the music files in
 * the game folder's MUSIC\, in name order (Track01*.mp3 = CD track 2, ...);
 * the MP3 player in EngineRewrite (cd_mp3.c) scans them and knows their
 * lengths. */
uint32_t cd_hook_init(void)
{
    int audio = cdmp3_scan("MUSIC");
    num_tracks = 1 + audio;
    if (num_tracks > MAX_TRACKS) num_tracks = MAX_TRACKS;
    uint32_t pos = 2 * FRAMES_PER_SEC;          /* 2 s lead-in, like a real disc */
    for (int t = 1; t <= num_tracks; t++) {
        uint32_t len = t == 1 ? 60 * FRAMES_PER_SEC : cdmp3_track_frames(t - 2);
        D32(CD_TRACK_START + 4 * t) = pos;
        D32(CD_TRACK_LENGTH + 4 * t) = len;
        D8(CD_TRACK_AUDIO + t) = t > 1;
        pos += len + 2 * FRAMES_PER_SEC;        /* gap between tracks */
    }
    D8(CD_FIRST_TRACK) = 1;
    D8(CD_LAST_TRACK) = (uint8_t)num_tracks;
    D8(CD_NUM_TRACKS) = (uint8_t)num_tracks;
    D16(CD_DRIVE) = (uint16_t)(g_cd_letter - 'A');
    gw_log("cd: virtual CD %c: with %d audio tracks", g_cd_letter, audio);
    return 1;
}

static int track_at(uint32_t start)
{
    for (int t = 1; t <= num_tracks; t++)
        if (D32(CD_TRACK_START + 4 * t) <= start &&
            start < D32(CD_TRACK_START + 4 * t) + D32(CD_TRACK_LENGTH + 4 * t))
            return t;
    return 0;
}

uint32_t cd_hook_play(uint32_t drive, uint32_t start, uint32_t length)
{
    int t = track_at(start);
    gw_log("cd: play track %d (start %u, %u frames)", t, start, length);
    if (t >= 2)
        cdmp3_play(t - 2, start - D32(CD_TRACK_START + 4 * t), length);
    return 1;
}

uint32_t cd_hook_stop(uint32_t drive)
{
    gw_log("cd: stop");
    cdmp3_stop();
    return 1;
}

uint32_t cd_hook_resume(uint32_t drive)
{
    gw_log("cd: resume");
    cdmp3_resume();
    return 1;
}

uint32_t cd_hook_set_volume(uint32_t v)
{
    volume = v & 0xFF;
    cdmp3_set_volume(volume);
    return 1;
}

uint32_t cd_hook_get_volume(void)
{
    /* the game's scale is 0..127 (it doubles it when setting); it reads the
     * result as a signed char and takes -1 as "no volume control" */
    return (uint32_t)(volume >> 1);
}

uint32_t cd_hook_mscdex_version(void)
{
    return 0x0215;   /* MSCDEX 2.21 */
}

/* thunks from hookthunk.S */
extern char wct_cd_hook_init[], wct_cd_hook_play[], wct_cd_hook_stop[], wct_cd_hook_resume[],
    wct_cd_hook_set_volume[], wct_cd_hook_get_volume[], wct_cd_hook_mscdex_version[];

static void install(uint32_t code_shift)
{
    static const uint8_t push6[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55};
    static const uint8_t play[] = {0x51, 0x56, 0x57, 0x55, 0x83, 0x3d};
    static const uint8_t ver[] = {0x53, 0x51, 0x52, 0x56, 0x55, 0xbb};
    hook_jump(0xa9520 - code_shift, wct_cd_hook_init, push6, 6);
    hook_jump(0xa92b0 - code_shift, wct_cd_hook_play, play, 6);
    hook_jump(0xa93a0 - code_shift, wct_cd_hook_stop, push6, 6);
    hook_jump(0xa9460 - code_shift, wct_cd_hook_resume, push6, 6);
    hook_jump(0xa9a40 - code_shift, wct_cd_hook_set_volume, push6, 6);
    hook_jump(0xa9b90 - code_shift, wct_cd_hook_get_volume, push6, 6);
    hook_jump(0xa9090 - code_shift, wct_cd_hook_mscdex_version, ver, 6);
}

void cd_hooks_install(void)
{
    install(0);
}

void cd_hooks_install_s(void);
void cd_hooks_install_s(void)
{
    data_shift = S_CD_DATA_SHIFT;
    install(S_CD_CODE_SHIFT);
}
