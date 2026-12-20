/* Sound: the game's Miles AIL 3.03 is replaced by the SDL3 backend in
 * EngineRewrite (bfsoundlib/src/x86-win-sdl/ail_sdl.c).
 *
 * Every AIL entry point the game uses is redirected (cdecl thunks in
 * hookthunk.S). AIL callbacks - end-of-sample and AIL timers - are game code;
 * on DOS they ran in the timer interrupt. Here a service thread runs them the
 * same way the IRQ0 emulation does: with the game thread stopped in game code
 * (irq_call_in_game). */
#include "trap.h"

#include <mmsystem.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hook.h"
#include "game.h"
#include "ail_sdl.h"

int irq_call_in_game(void (*fn)(void));

extern char wcs_AILSDL_active_sample_count[],
    wcs_AILSDL_allocate_sample_handle[],
    wcs_AILSDL_allocate_sequence_handle[],
    wcs_AILSDL_digital_master_volume[],
    wcs_AILSDL_end_sample[],
    wcs_AILSDL_init_sample[],
    wcs_AILSDL_init_sequence[],
    wcs_AILSDL_install_DIG_INI[],
    wcs_AILSDL_install_DIG_driver_file[],
    wcs_AILSDL_install_MDI_INI[],
    wcs_AILSDL_install_MDI_driver_file[],
    wcs_AILSDL_interrupt_divisor[],
    wcs_AILSDL_load_sample_buffer[],
    wcs_AILSDL_minimum_sample_buffer_size[],
    wcs_AILSDL_read_INI[],
    wcs_AILSDL_register_EOB_callback[],
    wcs_AILSDL_register_EOF_callback[],
    wcs_AILSDL_register_EOS_callback[],
    wcs_AILSDL_register_SOB_callback[],
    wcs_AILSDL_register_timer[],
    wcs_AILSDL_release_all_timers[],
    wcs_AILSDL_release_sample_handle[],
    wcs_AILSDL_release_timer_handle[],
    wcs_AILSDL_resume_sample[],
    wcs_AILSDL_sample_buffer_ready[],
    wcs_AILSDL_sample_loop_count[],
    wcs_AILSDL_sample_pan[],
    wcs_AILSDL_sample_playback_rate[],
    wcs_AILSDL_sample_position[],
    wcs_AILSDL_sample_status[],
    wcs_AILSDL_sample_user_data[],
    wcs_AILSDL_sample_volume[],
    wcs_AILSDL_sequence_noop[],
    wcs_AILSDL_sequence_noop2[],
    wcs_AILSDL_sequence_noop3[],
    wcs_AILSDL_sequence_status[],
    wcs_AILSDL_set_digital_master_volume[],
    wcs_AILSDL_set_preference[],
    wcs_AILSDL_set_sample_address[],
    wcs_AILSDL_set_sample_file[],
    wcs_AILSDL_set_sample_loop_count[],
    wcs_AILSDL_set_sample_pan[],
    wcs_AILSDL_set_sample_playback_rate[],
    wcs_AILSDL_set_sample_position[],
    wcs_AILSDL_set_sample_type[],
    wcs_AILSDL_set_sample_user_data[],
    wcs_AILSDL_set_sample_volume[],
    wcs_AILSDL_set_timer_divisor[],
    wcs_AILSDL_set_timer_frequency[],
    wcs_AILSDL_set_timer_period[],
    wcs_AILSDL_set_timer_user[],
    wcs_AILSDL_shutdown[],
    wcs_AILSDL_start_all_timers[],
    wcs_AILSDL_start_sample[],
    wcs_AILSDL_start_timer[],
    wcs_AILSDL_startup[],
    wcs_AILSDL_stop_all_timers[],
    wcs_AILSDL_stop_sample[],
    wcs_AILSDL_stop_timer[],
    wcs_AILSDL_uninstall_DIG_driver[],
    wcs_AILSDL_uninstall_MDI_driver[];

static const struct {
    uint32_t off;
    void *target;
    uint8_t expect[4];
    const char *name;
} ail_hooks[] = {
    {0xa0110, wcs_AILSDL_startup, {0x53, 0x56, 0x57, 0x55}, "AIL_startup"},
    {0xa02b0, wcs_AILSDL_shutdown, {0x53, 0x57, 0x8b, 0x15}, "AIL_shutdown"},
    {0xa0350, wcs_AILSDL_set_preference, {0x53, 0x56, 0x57, 0x55}, "AIL_set_preference"},
    {0xa0930, wcs_AILSDL_read_INI, {0x53, 0x56, 0x57, 0x55}, "AIL_read_INI"},
    {0xa0d00, wcs_AILSDL_register_timer, {0x53, 0x56, 0x55, 0x8b}, "AIL_register_timer"},
    {0xa0e10, wcs_AILSDL_set_timer_user, {0x53, 0x56, 0x57, 0x55}, "AIL_set_timer_user"},
    {0xa0f30, wcs_AILSDL_set_timer_period, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_timer_period"},
    {0xa0fc0, wcs_AILSDL_set_timer_frequency, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_timer_frequency"},
    {0xa1050, wcs_AILSDL_set_timer_divisor, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_timer_divisor"},
    {0xa10e0, wcs_AILSDL_interrupt_divisor, {0x53, 0x57, 0x55, 0x8b}, "AIL_interrupt_divisor"},
    {0xa11f0, wcs_AILSDL_start_timer, {0x53, 0x57, 0x55, 0x8b}, "AIL_start_timer"},
    {0xa1270, wcs_AILSDL_start_all_timers, {0x53, 0x57, 0x8b, 0x15}, "AIL_start_all_timers"},
    {0xa12e0, wcs_AILSDL_stop_timer, {0x53, 0x57, 0x55, 0x8b}, "AIL_stop_timer"},
    {0xa1360, wcs_AILSDL_stop_all_timers, {0x53, 0x57, 0x8b, 0x15}, "AIL_stop_all_timers"},
    {0xa13d0, wcs_AILSDL_release_timer_handle, {0x53, 0x57, 0x55, 0x8b}, "AIL_release_timer_handle"},
    {0xa1450, wcs_AILSDL_release_all_timers, {0x53, 0x57, 0x8b, 0x15}, "AIL_release_all_timers"},
    {0xa1770, wcs_AILSDL_install_DIG_INI, {0x53, 0x56, 0x55, 0x8b}, "AIL_install_DIG_INI"},
    {0xa1880, wcs_AILSDL_install_DIG_driver_file, {0x53, 0x56, 0x57, 0x55}, "AIL_install_DIG_driver_file"},
    {0xa19a0, wcs_AILSDL_uninstall_DIG_driver, {0x53, 0x57, 0x55, 0x8b}, "AIL_uninstall_DIG_driver"},
    {0xa1a20, wcs_AILSDL_allocate_sample_handle, {0x53, 0x56, 0x55, 0x8b}, "AIL_allocate_sample_handle"},
    {0xa1c50, wcs_AILSDL_release_sample_handle, {0x53, 0x57, 0x55, 0x8b}, "AIL_release_sample_handle"},
    {0xa1cd0, wcs_AILSDL_init_sample, {0x53, 0x57, 0x55, 0x8b}, "AIL_init_sample"},
    {0xa1d50, wcs_AILSDL_set_sample_file, {0x53, 0x56, 0x57, 0x55}, "AIL_set_sample_file"},
    {0xa1e70, wcs_AILSDL_set_sample_address, {0x53, 0x56, 0x57, 0x55}, "AIL_set_sample_address"},
    {0xa1f10, wcs_AILSDL_set_sample_type, {0x53, 0x56, 0x57, 0x55}, "AIL_set_sample_type"},
    {0xa1fb0, wcs_AILSDL_start_sample, {0x53, 0x57, 0x55, 0x8b}, "AIL_start_sample"},
    {0xa2030, wcs_AILSDL_stop_sample, {0x53, 0x57, 0x55, 0x8b}, "AIL_stop_sample"},
    {0xa20b0, wcs_AILSDL_resume_sample, {0x53, 0x57, 0x55, 0x8b}, "AIL_resume_sample"},
    {0xa2130, wcs_AILSDL_end_sample, {0x53, 0x57, 0x55, 0x8b}, "AIL_end_sample"},
    {0xa21b0, wcs_AILSDL_set_sample_playback_rate, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_sample_playback_rate"},
    {0xa2240, wcs_AILSDL_set_sample_volume, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_sample_volume"},
    {0xa22d0, wcs_AILSDL_set_sample_pan, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_sample_pan"},
    {0xa2360, wcs_AILSDL_set_sample_loop_count, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_sample_loop_count"},
    {0xa23f0, wcs_AILSDL_sample_status, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_status"},
    {0xa2500, wcs_AILSDL_sample_playback_rate, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_playback_rate"},
    {0xa2610, wcs_AILSDL_sample_volume, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_volume"},
    {0xa2720, wcs_AILSDL_sample_pan, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_pan"},
    {0xa2830, wcs_AILSDL_sample_loop_count, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_loop_count"},
    {0xa2940, wcs_AILSDL_set_digital_master_volume, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_digital_master_volume"},
    {0xa29d0, wcs_AILSDL_digital_master_volume, {0x53, 0x56, 0x55, 0x8b}, "AIL_digital_master_volume"},
    {0xa2c00, wcs_AILSDL_minimum_sample_buffer_size, {0x53, 0x56, 0x57, 0x55}, "AIL_minimum_sample_buffer_size"},
    {0xa2d20, wcs_AILSDL_sample_buffer_ready, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_buffer_ready"},
    {0xa2e30, wcs_AILSDL_load_sample_buffer, {0x53, 0x56, 0x57, 0x55}, "AIL_load_sample_buffer"},
    {0xa2ed0, wcs_AILSDL_set_sample_position, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_sample_position"},
    {0xa2f60, wcs_AILSDL_sample_position, {0x53, 0x56, 0x55, 0x8b}, "AIL_sample_position"},
    {0xa3070, wcs_AILSDL_register_SOB_callback, {0x53, 0x56, 0x57, 0x55}, "AIL_register_SOB_callback"},
    {0xa3190, wcs_AILSDL_register_EOB_callback, {0x53, 0x56, 0x57, 0x55}, "AIL_register_EOB_callback"},
    {0xa32b0, wcs_AILSDL_register_EOS_callback, {0x53, 0x56, 0x57, 0x55}, "AIL_register_EOS_callback"},
    {0xa33d0, wcs_AILSDL_register_EOF_callback, {0x53, 0x56, 0x57, 0x55}, "AIL_register_EOF_callback"},
    {0xa34f0, wcs_AILSDL_set_sample_user_data, {0x53, 0x56, 0x57, 0x55}, "AIL_set_sample_user_data"},
    {0xa3590, wcs_AILSDL_sample_user_data, {0x53, 0x56, 0x57, 0x55}, "AIL_sample_user_data"},
    {0xa36b0, wcs_AILSDL_active_sample_count, {0x53, 0x56, 0x55, 0x8b}, "AIL_active_sample_count"},
    {0xa37c0, wcs_AILSDL_install_MDI_INI, {0x53, 0x56, 0x55, 0x8b}, "AIL_install_MDI_INI"},
    {0xa38d0, wcs_AILSDL_install_MDI_driver_file, {0x53, 0x56, 0x57, 0x55}, "AIL_install_MDI_driver_file"},
    {0xa39f0, wcs_AILSDL_uninstall_MDI_driver, {0x53, 0x57, 0x55, 0x8b}, "AIL_uninstall_MDI_driver"},
    {0xa3a70, wcs_AILSDL_allocate_sequence_handle, {0x53, 0x56, 0x55, 0x8b}, "AIL_allocate_sequence_handle"},
    {0xa3b80, wcs_AILSDL_sequence_noop, {0x53, 0x57, 0x55, 0x8b}, "AIL_release_sequence_handle"},
    {0xa3c00, wcs_AILSDL_init_sequence, {0x53, 0x56, 0x57, 0x55}, "AIL_init_sequence"},
    {0xa3d20, wcs_AILSDL_sequence_noop, {0x53, 0x57, 0x55, 0x8b}, "AIL_start_sequence"},
    {0xa3da0, wcs_AILSDL_sequence_noop, {0x53, 0x57, 0x55, 0x8b}, "AIL_stop_sequence"},
    {0xa3e20, wcs_AILSDL_sequence_noop, {0x53, 0x57, 0x55, 0x8b}, "AIL_resume_sequence"},
    {0xa3ea0, wcs_AILSDL_sequence_noop, {0x53, 0x57, 0x55, 0x8b}, "AIL_end_sequence"},
    {0xa3f20, wcs_AILSDL_sequence_noop3, {0x53, 0x56, 0x57, 0x55}, "AIL_set_sequence_tempo"},
    {0xa3fc0, wcs_AILSDL_sequence_noop3, {0x53, 0x56, 0x57, 0x55}, "AIL_set_sequence_volume"},
    {0xa4060, wcs_AILSDL_sequence_noop2, {0x53, 0x57, 0x55, 0x8b}, "AIL_set_sequence_loop_count"},
    {0xa40f0, wcs_AILSDL_sequence_status, {0x53, 0x56, 0x55, 0x8b}, "AIL_sequence_status"},
};

static void ail_log(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    gw_log("%s", buf);
}

/* the sound library's debug print (empty in the release build): eax = text */
uint32_t snd_debug_print(const char *text)
{
    if (text)
        gw_log("snd: %s", text);
    return 0;
}

/* Pitch variation (GOALS "Sound polish", as GWRecomp's enhanced_audio in
 * gw_vsb16.c): each start of a sound effect plays at a random 0.955..1.045
 * of its rate. Speech (SampleNumber 99, the SPEECH banks), samples without
 * a name and streams keep their rate. The game's SampleInfo table (data
 * 0xa03a4, 32 entries of 25 bytes: +0 HSAMPLE, +18 SampleNumber) says which
 * sound a handle plays; the play code (0x9a1b0) writes SampleNumber just
 * after AIL_start_sample (0x9a3db), so the mixer asks at the first mix.
 * Names: 32-byte entries at the pointer in 0xa06cc (1..98 are sounds).
 * GWPORT_SFX_PITCH=0 turns it off.
 *
 * Reversed ambience (GOALS "Sound polish"): the background loops of the
 * landscapes, 1 WAVES, 2 LUSH, 3 DESERT, 4 BARREN2 (MapDisplay's
 * SelectAmbientSound), play backwards on half of their starts. */
#define SAMPLE_INFO     0xa03a4
#define SAMPLE_INFO_N   32
#define SAMPLE_NAMES    0xa06cc
#define SPEECH_SAMPLE   99

static float pitch_for(HSAMPLE S)
{
    static uint32_t rng;
    if (S->system_data[0]) return 1.0f;
    for (int i = 0; i < SAMPLE_INFO_N; i++) {
        uint32_t e = SAMPLE_INFO + (uint32_t)i * 25;
        if (D32(e) != (uint32_t)(uintptr_t)S) continue;
        int id = (int16_t)D16(e + 18);
        uint32_t names = D32(SAMPLE_NAMES);
        const char *name = names && id > 0 ? (const char *)(uintptr_t)(names + (uint32_t)id * 32) : "";
        float f = 1.0f;
        if (id > 0 && id != SPEECH_SAMPLE && name[0]) {
            if (!rng) rng = (uint32_t)GetTickCount() | 1u;
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            f = 0.955f + (float)(rng % 1001u) * (0.09f / 1000.0f);
            static const char *const ambience[] = {"WAVES.WAV", "LUSH.WAV", "DESERT.WAV", "BARREN2.WAV"};
            for (int k = 0; k < 4; k++)
                if (!strncmp(name, ambience[k], 16) && (rng >> 16) & 1) f = -f;
        }
        if (AILSDL_trace) gw_log("snd: pitch slot %d id %d '%.16s' x%.3f", i, id, name, f);
        return f;
    }
    return 1.0f;
}

/* The shield's pass-through (LASDOWN2.WAV, sample 14, at the game's pitch
 * 75; see SHIELD_PASS_VOL) plays only a part (the user: "play it with fade
 * in at around 40% from start and fade out on 60 to 75%"): from 40%, faded
 * in by 45%, out from 60% to 75%, where it stops; about 0.45 s instead of
 * 1.5. Laser shots play the same sample at pitch 100 and stay whole. */
static int window_for(HSAMPLE S, float w[4])
{
    for (int i = 0; i < SAMPLE_INFO_N; i++) {
        uint32_t e = SAMPLE_INFO + (uint32_t)i * 25;
        if (D32(e) != (uint32_t)(uintptr_t)S) continue;
        int id = (int16_t)D16(e + 18), pitch = (int16_t)D16(e + 8);
        if (AILSDL_trace) gw_log("snd: window? slot %d id %d pitch %d rate %d", i, id, pitch, (int)S->playback_rate);
        if (id != 14 || pitch >= 100 || pitch <= 0) return 0;
        w[0] = 0.40f; w[1] = 0.45f; w[2] = 0.60f; w[3] = 0.75f;
        return 1;
    }
    return 0;
}

/* Distant sounds (the user: far sounds were cut off or came in short bits).
 * The sound manager (code 0x25300..0x268b0) turns a thing's distance from
 * the view centre (0x4ed60, map units, Euclidean) into a volume in three
 * places: ComputeVolume (0x25a60), Sound(Thing*) when it submits a request
 * (0x26780; none below 1) and ProcessSounds every turn while one plays
 * (0x262d8). All three: the request's volume up to 0xc00, then linear down
 * to 0 at 0x1a00. ProcessSounds then stopped any sound at volume 10 or less
 * (0x2635c), while a new request is taken from 1 up: a far sound started,
 * played until the next turn and was stopped, and its next request did the
 * same - the bits. A request also started at its full volume (0x26513 for
 * a thing's, 0x26089 others: the request's own volume) until the first
 * update a turn later.
 *
 * Now: one curve for all three (snd_vol): full up to NEAR, then falling as
 * (NEAR/d)^1.5, fading out between FADE and FAR; nothing is stopped for
 * being quiet (the 10 becomes 0), so a sound plays to its end; a start uses
 * the distance volume; and far sounds get a low-pass (the mixer's
 * AILSDL_set_sample_lowpass), from no filter at NEAR down to LP_FAR_HZ. */
#define SND_NEAR   0xc00
#define SND_FADE   0x2200
#define SND_FAR    0x2800
#define LP_FAR_HZ  1800.0f
#define SND_POS_FLAG 0x6df47      /* the managers' distance volume is in use */
#define SND_START_THING 0x26513   /* ProcessSounds: start a request of a thing */
#define SND_START_OTHER 0x26089   /* ...and of no thing */
#define SND_PLAY     0x90fe0

void *snd_play_fn;
static float start_lp;

static float dist_gain(uint32_t d)
{
    if (d <= SND_NEAR) return 1.0f;
    if (d >= SND_FAR) return 0.0f;
    float r = (float)SND_NEAR / (float)d;
    float g = r * sqrtf(r);
    if (d > SND_FADE) g *= (float)(SND_FAR - d) / (SND_FAR - SND_FADE);
    return g;
}

static float dist_lowpass(uint32_t d)
{
    if (d <= SND_NEAR) return 0;
    float t = d >= SND_FAR ? 1.0f : (float)(d - SND_NEAR) / (SND_FAR - SND_NEAR);
    return 16000.0f * powf(LP_FAR_HZ / 16000.0f, t);   /* even steps in pitch */
}

/* the distance volume for a request volume `base` (0..127) */
uint32_t snd_vol(uint32_t d, uint32_t base);
uint32_t snd_vol(uint32_t d, uint32_t base)
{
    base &= 0xff;
    float g = dist_gain(d);
    if (g <= 0) return 0;
    int v = (int)(base * g + 0.5f);
    return v < 1 ? 1 : v;   /* still in range: quiet, never stopped */
}

static void set_lowpass(uint32_t entry, float hz)
{
    if (entry) AILSDL_set_sample_lowpass((HSAMPLE)(uintptr_t)*(uint32_t *)(uintptr_t)entry, hz);
}

/* ProcessSounds' update: d, the request's volume, the request (+0 the
 * playing SampleInfo entry, whose +0 is the AIL handle) */
uint32_t snd_vol_update(uint32_t d, uint32_t base, uint32_t req);
uint32_t snd_vol_update(uint32_t d, uint32_t base, uint32_t req)
{
    set_lowpass(*(uint32_t *)(uintptr_t)req, dist_lowpass(d));
    if (AILSDL_trace >= 2) gw_log("snd: update at distance %u: volume %u -> %u", d, base & 0xff, snd_vol(d, base));
    return snd_vol(d, base);
}

/* the distance from the view centre (as 0x4ed60: 15-bit wrapped steps) */
static uint32_t thing_dist(uint32_t mgr, uint32_t thing)
{
    const int16_t *c = (const int16_t *)(uintptr_t)*(uint32_t *)(uintptr_t)mgr;
    const uint8_t *p = (const uint8_t *)(uintptr_t)thing + 7;
    int16_t px = (int16_t)(p[0] | p[1] << 8), py = (int16_t)(p[2] | p[3] << 8);
    int dx = (int16_t)(uint16_t)(2 * (px - c[0])) >> 1, dy = (int16_t)(uint16_t)(2 * (py - c[1])) >> 1;
    return (uint32_t)sqrtf((float)dx * dx + (float)dy * dy);
}

uint32_t snd_start_vol(uint32_t vol, uint32_t req, uint32_t mgr);
uint32_t snd_start_vol(uint32_t vol, uint32_t req, uint32_t mgr)
{
    start_lp = 0;
    uint32_t thing = *(uint32_t *)(uintptr_t)(req + 4);
    if (!thing || !mgr || !*(uint32_t *)(uintptr_t)mgr || !D8(SND_POS_FLAG)) return vol;
    uint32_t d = thing_dist(mgr, thing);
    start_lp = dist_lowpass(d);
    uint32_t v = snd_vol(d, vol);
    if (AILSDL_trace) gw_log("snd: start at distance %u: volume %u -> %u, low-pass %.0f Hz", d, vol & 0xff, v, start_lp);
    return v ? v : 1;
}

void snd_started(uint32_t req, uint32_t entry);
void snd_started(uint32_t req, uint32_t entry)
{
    if (start_lp > 0) set_lowpass(entry, start_lp);
}

/* overwrite `n` bytes of code at `off`, which must hold `expect` */
static void patch(uint32_t off, const uint8_t *expect, const uint8_t *with, int n)
{
    uint8_t *p = CODE(off);
    if (memcmp(p, expect, n)) gw_fatal("sound patch at %06x: unexpected code - wrong GW.EXE version?", off);
    memcpy(p, with, n);
}

/* `pre` bytes, then call `fn`, then a short jump to `to` (all at `off`) */
static void patch_call_jmp(uint32_t off, const uint8_t *expect, const uint8_t *pre, int npre, void *fn, uint32_t to)
{
    uint8_t b[16];
    if (npre + 7 > (int)sizeof b) gw_fatal("sound patch at %06x: too long", off);
    memcpy(b, pre, npre);
    uint8_t *p = CODE(off);
    int32_t rel = (int32_t)((uintptr_t)fn - (uintptr_t)(p + npre + 5));
    b[npre] = 0xe8;
    memcpy(b + npre + 1, &rel, 4);
    int32_t j = (int32_t)to - (int32_t)(off + npre + 7);
    if (j < -128 || j > 127) gw_fatal("sound patch at %06x: jump too far", off);
    b[npre + 5] = 0xeb;
    b[npre + 6] = (uint8_t)j;
    patch(off, expect, b, npre + 7);
}

/* The shield's pass-through sound (the user: "too loud and obnoxious"):
 * the shield's scan of the things in its range (0x27480; ShieldScan, ER
 * scanadv.hpp) lets an allowed thing through with effect 0x41 and
 * Thing::Sound (vtable +0x44) LASDOWN2.WAV (sample 14) at pitch 75 and
 * volume 0x7f, the loudest, from four places, whenever your own or an
 * ally's thing crosses the shield's edge. Now SHIELD_PASS_VOL. (Every
 * laser shot, EF_LASER in 0x73bf0, plays the same sample.) The bounce off
 * a shield (an enemy's thing, BounceThingOffShield 0x271e0) plays
 * LASHIELD.WAV at 0x27442, also at 0x7f: the same volume now. */
static const uint32_t shield_pass_push[] = {0x275af, 0x27643, 0x276bb, 0x27852, 0x27442};   /* push $0x7f */
#define SHIELD_PASS_VOL 0x40

static void distant_sound_install(void)
{
    for (int i = 0; i < 5; i++) {
        static const uint8_t px[] = {0x6a, 0x7f}, pp[] = {0x6a, SHIELD_PASS_VOL};
        patch(shield_pass_push[i], px, pp, 2);
    }
    extern char wct_snd_vol[], wct_snd_vol_update[], wct_snd_start[];
    /* ComputeVolume, after the distance: movzx edx, byte [esp+4] (the volume) */
    static const uint8_t cv_x[] = {0x3d, 0x00, 0x1a, 0x00, 0x00, 0x7d, 0x49, 0x3d, 0x00, 0x0c, 0x00, 0x00};
    static const uint8_t cv_p[] = {0x0f, 0xb6, 0x54, 0x24, 0x04};
    patch_call_jmp(0x25a7f, cv_x, cv_p, sizeof cv_p, wct_snd_vol, 0x25aca);
    /* Sound(Thing*): movzx edx, byte [esp+0x34] */
    static const uint8_t sb_x[] = {0x3d, 0x00, 0x1a, 0x00, 0x00, 0x7d, 0x45, 0x3d, 0x00, 0x0c, 0x00, 0x00};
    static const uint8_t sb_p[] = {0x0f, 0xb6, 0x54, 0x24, 0x34};
    patch_call_jmp(0x26816, sb_x, sb_p, sizeof sb_p, wct_snd_vol, 0x26864);
    /* ProcessSounds: movzx edx, byte [esi+0x11]; mov ebx, esi */
    static const uint8_t ps_x[] = {0x3d, 0x00, 0x1a, 0x00, 0x00, 0x7d, 0x4b, 0x3d, 0x00, 0x0c, 0x00, 0x00, 0x7f};
    static const uint8_t ps_p[] = {0x0f, 0xb6, 0x56, 0x11, 0x89, 0xf3};
    patch_call_jmp(0x262ed, ps_x, ps_p, sizeof ps_p, wct_snd_vol_update, 0x26341);
    /* ...and stop a sound only at volume 0 (was 10) */
    static const uint8_t th_x[] = {0x83, 0xf8, 0x0a, 0x7e}, th_p[] = {0x83, 0xf8, 0x00, 0x7e};
    patch(0x2635c, th_x, th_p, 4);
    /* the start of a request */
    snd_play_fn = CODE(SND_PLAY);
    hook_call(SND_START_THING, wct_snd_start, SND_PLAY);
    hook_call(SND_START_OTHER, wct_snd_start, SND_PLAY);
}

static DWORD WINAPI service_thread(LPVOID arg)
{
    timeBeginPeriod(1);
    for (;;) {
        Sleep(1);
        if (AILSDL_service_due())
            irq_call_in_game(AILSDL_service);
    }
    return 0;
}

extern char wct_snd_debug_print[], wct_AILSDL_ms_clock[];

/* S.EXE (s_exe.c) links the same Miles AIL 3.03 build, 0x7d930 lower in its
 * code (checked: every entry point's first bytes, and the wrappers' own
 * "AIL_...(" trace strings). Only the AIL redirection; the rest of this file
 * is GW.EXE's. */
#define S_AIL_SHIFT 0x7d930
#define AIL_START_SAMPLE 0xa1fb0

/* S.EXE updates a sound that plays (the falling rocket's whistle in the
 * credits, its pitch lower each frame) by setting its rate and starting it
 * again, every frame. Miles starts it from the beginning, under the DMA
 * buffer's latency; here that's a stutter. A sample still playing keeps on
 * at its new rate and volume (the mixer reads the rate live, so the pitch
 * slides down). The whistle starts at 7x its rate (154 kHz): its 2.35 s
 * run out within a third of a second and it starts again, lower each time.
 * Waiting for the next frame's call (73 ms apart in the credits) left a
 * gap, the skip the user heard. While the rate keeps changing from call to
 * call (a sweep: the same sound, calls < 250 ms apart) the sample loops, so
 * it restarts at its end at once; s_sound_tick lets the pass end once the
 * calls stop. A sound started again at its own rate (a shot) is a one-shot. */
#define S_SWEEP_SLOTS 16
static struct { HSAMPLE s; const void *data; int32_t rate; uint64_t at; int looped; } s_sweep[S_SWEEP_SLOTS];

void s_start_sample(HSAMPLE S);
void s_start_sample(HSAMPLE S)
{
    int32_t rate = AILSDL_sample_playback_rate(S);
    int k, free_k = -1;
    for (k = 0; k < S_SWEEP_SLOTS && s_sweep[k].s != S; k++)
        if (free_k < 0 && !s_sweep[k].s) free_k = k;
    if (rate <= 0) {   /* the sweep's end: silent */
        if (k < S_SWEEP_SLOTS) s_sweep[k].s = NULL;
        AILSDL_end_sample(S);
        return;
    }
    uint64_t now = GetTickCount64();
    int sweep = 0;
    if (k < S_SWEEP_SLOTS)
        sweep = now - s_sweep[k].at < 250 && s_sweep[k].rate != rate && s_sweep[k].data == S->start[0];
    else if (free_k >= 0)
        k = free_k;
    else
        k = 0;
    s_sweep[k].s = S;
    s_sweep[k].data = S->start[0];
    s_sweep[k].rate = rate;
    s_sweep[k].at = now;
    if (sweep) {
        AILSDL_set_sample_loop_count(S, 0);   /* again from the start at its end */
        s_sweep[k].looped = 1;
    } else if (s_sweep[k].looped) {
        AILSDL_set_sample_loop_count(S, 1);
        s_sweep[k].looped = 0;
    }
    if (AILSDL_sample_status(S) == SMP_PLAYING) return;
    AILSDL_start_sample(S);
}

/* from s_present (s_exe.c): a looping sweep whose calls stopped, or whose
 * channel got another sound, plays its pass to the end */
void s_sound_tick(void);
void s_sound_tick(void)
{
    uint64_t now = GetTickCount64();
    for (int k = 0; k < S_SWEEP_SLOTS; k++) {
        if (!s_sweep[k].s) continue;
        HSAMPLE S = s_sweep[k].s;
        if (s_sweep[k].looped && (now - s_sweep[k].at > 150 || S->start[0] != s_sweep[k].data)) {
            if (S->start[0] == s_sweep[k].data) AILSDL_set_sample_loop_count(S, 1);
            s_sweep[k].looped = 0;
        }
        if (now - s_sweep[k].at > 1000) s_sweep[k].s = NULL;
    }
}

void sound_hooks_install_s(void)
{
    AILSDL_log = ail_log;
    const char *tr = getenv("GWPORT_AILTRACE");
    AILSDL_trace = tr ? atoi(tr) : 0;
    for (unsigned i = 0; i < sizeof ail_hooks / sizeof ail_hooks[0]; i++)
        hook_jump(ail_hooks[i].off - S_AIL_SHIFT, ail_hooks[i].target, ail_hooks[i].expect, 4);
    extern char wcs_s_start_sample[];
    hook_jump(AIL_START_SAMPLE - S_AIL_SHIFT, wcs_s_start_sample, NULL, 0);
    HANDLE t = CreateThread(NULL, 1 << 20, service_thread, NULL, 0, NULL);
    SetThreadPriority(t, THREAD_PRIORITY_HIGHEST);
}

void sound_hooks_install(void)
{
    AILSDL_log = ail_log;
    const char *tr = getenv("GWPORT_AILTRACE");
    AILSDL_trace = tr ? atoi(tr) : 0;
    const char *pv = getenv("GWPORT_SFX_PITCH");
    if (!(pv && pv[0] == '0')) AILSDL_pitch_for = pitch_for;
    AILSDL_window_for = window_for;
    for (unsigned i = 0; i < sizeof ail_hooks / sizeof ail_hooks[0]; i++)
        hook_jump(ail_hooks[i].off, ail_hooks[i].target, ail_hooks[i].expect, 4);
    /* Smacker's MSS sound clock (via pointer 0xc82c): ms from AIL timer ticks
     * plus a PIT counter read; jitters and drifts under emulation */
    static const uint8_t clk[] = {0x56, 0x57, 0x8b, 0x15};
    hook_jump(0xb4270, wct_AILSDL_ms_clock, clk, 4);
    static const uint8_t dbg[] = {0x80, 0x3d};
    hook_jump(0x83bb0, wct_snd_debug_print, dbg, 2);
    const char *ds = getenv("GWPORT_DISTANT_SOUND");
    if (!(ds && ds[0] == '0')) distant_sound_install();
    HANDLE t = CreateThread(NULL, 1 << 20, service_thread, NULL, 0, NULL);
    SetThreadPriority(t, THREAD_PRIORITY_HIGHEST);
}
