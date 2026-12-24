/******************************************************************************/
// Free implementation of Bullfrog's GeneWars strategy game.
/******************************************************************************/
/** @file cd_mp3.c
 *     CD audio tracks played from MP3 files.
 * @par Purpose:
 *     The game's music is CD audio. The CD control layer (cd_ctrl) is
 *     replaced by the platform; it asks this player for the track lengths
 *     (for the table of contents) and routes play/stop/resume/volume here.
 *     Decoding uses dr_mp3 (public domain); the output is mixed into the AIL
 *     replacement's SDL3 stream (ail_sdl.c).
 * @par Comment:
 *     Audio track N (0-based) is the N-th MP3 file of the music folder in name
 *     order; on the original disc it is track N+2 (track 1 is data).
 */
/******************************************************************************/
#include "ail_sdl.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

#define MAX_TRACKS 98
#define CD_FPS 75

#define LOG(...) do { if (AILSDL_log) AILSDL_log(__VA_ARGS__); } while (0)

static struct {
    char *path;
    uint64_t pcm_frames;
    uint32_t rate;
} tracks[MAX_TRACKS];
static int num_tracks;

static SDL_Mutex *mlock;
static drmp3 mp3;
static int open_track = -1;
static int playing;
static uint64_t remain;                 /* source frames left to play */
static float volume = 1.0f;
static float cur[2], nxt[2];
static double frac;
static float dec[2 * 2048];
static int dec_n, dec_i;

static int cmp_names(const void *a, const void *b)
{
    return SDL_strcasecmp(*(char *const *)a, *(char *const *)b);
}

int cdmp3_scan(const char *dir)
{
    if (!mlock)
        mlock = SDL_CreateMutex();
    int count = 0;
    char **names = SDL_GlobDirectory(dir, "*.mp3", SDL_GLOB_CASEINSENSITIVE, &count);
    if (!names) {
        LOG("music: no MP3 files in %s", dir);
        return 0;
    }
    qsort(names, count, sizeof *names, cmp_names);
    num_tracks = 0;
    for (int i = 0; i < count && num_tracks < MAX_TRACKS; i++) {
        size_t n = strlen(dir) + strlen(names[i]) + 2;
        char *path = (char *)SDL_malloc(n);
        SDL_snprintf(path, n, "%s/%s", dir, names[i]);
        drmp3 m;
        if (!drmp3_init_file(&m, path, NULL)) {
            LOG("music: cannot decode %s", path);
            SDL_free(path);
            continue;
        }
        tracks[num_tracks].path = path;
        tracks[num_tracks].rate = m.sampleRate;
        tracks[num_tracks].pcm_frames = drmp3_get_pcm_frame_count(&m);
        drmp3_uninit(&m);
        LOG("music: track %d = %s, %.1f s", num_tracks + 2, names[i],
            (double)tracks[num_tracks].pcm_frames / tracks[num_tracks].rate);
        num_tracks++;
    }
    SDL_free(names);
    return num_tracks;
}

uint32_t cdmp3_track_frames(int track)
{
    if (track < 0 || track >= num_tracks || !tracks[track].rate)
        return 0;
    return (uint32_t)(tracks[track].pcm_frames * CD_FPS / tracks[track].rate);
}

/* next source frame; 0 at the end of the requested range */
static int next_frame(float *lr)
{
    if (!remain)
        return 0;
    if (dec_i >= dec_n) {
        uint64_t want = 2048;      /* MP3 has at most 2 channels */
        if (want > remain) want = remain;
        float tmp[2 * 2048];
        dec_n = (int)drmp3_read_pcm_frames_f32(&mp3, want, tmp);
        dec_i = 0;
        if (!dec_n) { remain = 0; return 0; }
        for (int i = 0; i < dec_n; i++) {
            if (mp3.channels == 1) {
                dec[2 * i] = dec[2 * i + 1] = tmp[i];
            } else {
                dec[2 * i] = tmp[mp3.channels * i];
                dec[2 * i + 1] = tmp[mp3.channels * i + 1];
            }
        }
    }
    lr[0] = dec[2 * dec_i];
    lr[1] = dec[2 * dec_i + 1];
    dec_i++;
    remain--;
    return 1;
}

void cdmp3_play(int track, uint32_t offset_frames, uint32_t length_frames)
{
    if (!mlock || track < 0 || track >= num_tracks) {
        LOG("music: no track %d", track + 2);
        return;
    }
    SDL_LockMutex(mlock);
    playing = 0;
    if (open_track != track) {
        if (open_track >= 0)
            drmp3_uninit(&mp3);
        open_track = -1;
        if (drmp3_init_file(&mp3, tracks[track].path, NULL))
            open_track = track;
    }
    if (open_track == track) {
        uint32_t rate = tracks[track].rate;
        uint64_t start = (uint64_t)offset_frames * rate / CD_FPS;
        uint64_t total = tracks[track].pcm_frames;
        if (start > total) start = total;
        drmp3_seek_to_pcm_frame(&mp3, start);
        remain = total - start;
        if (length_frames) {
            uint64_t len = (uint64_t)length_frames * rate / CD_FPS;
            if (len < remain) remain = len;
        }
        dec_n = dec_i = 0;
        frac = 0;
        if (next_frame(cur) && next_frame(nxt))
            playing = 1;
    }
    SDL_UnlockMutex(mlock);
}

void cdmp3_stop(void)
{
    if (!mlock) return;
    SDL_LockMutex(mlock);
    playing = 0;
    SDL_UnlockMutex(mlock);
}

void cdmp3_resume(void)
{
    if (!mlock) return;
    SDL_LockMutex(mlock);
    if (open_track >= 0 && remain)
        playing = 1;
    SDL_UnlockMutex(mlock);
}

void cdmp3_set_volume(int v)
{
    volume = (v < 0 ? 0 : v > 255 ? 255 : v) / 255.0f;
}

void cdmp3_mix(float *out, int frames, int rate)
{
    if (!mlock || !playing)
        return;
    SDL_LockMutex(mlock);
    if (playing && open_track >= 0) {
        double step = (double)tracks[open_track].rate / rate;
        float v = volume;
        for (int i = 0; i < frames; i++) {
            float f = (float)frac;
            out[2 * i]     += (cur[0] + (nxt[0] - cur[0]) * f) * v;
            out[2 * i + 1] += (cur[1] + (nxt[1] - cur[1]) * f) * v;
            frac += step;
            while (frac >= 1.0) {
                frac -= 1.0;
                cur[0] = nxt[0];
                cur[1] = nxt[1];
                if (!next_frame(nxt)) {
                    playing = 0;
                    break;
                }
            }
            if (!playing) break;
        }
    }
    SDL_UnlockMutex(mlock);
}
/******************************************************************************/
