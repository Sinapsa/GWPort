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

void sound_hooks_install(void)
{
    AILSDL_log = ail_log;
    const char *tr = getenv("GWPORT_AILTRACE");
    AILSDL_trace = tr ? atoi(tr) : 0;
    const char *pv = getenv("GWPORT_SFX_PITCH");
    if (!(pv && pv[0] == '0')) AILSDL_pitch_for = pitch_for;
    for (unsigned i = 0; i < sizeof ail_hooks / sizeof ail_hooks[0]; i++)
        hook_jump(ail_hooks[i].off, ail_hooks[i].target, ail_hooks[i].expect, 4);
    /* Smacker's MSS sound clock (via pointer 0xc82c): ms from AIL timer ticks
     * plus a PIT counter read; jitters and drifts under emulation */
    static const uint8_t clk[] = {0x56, 0x57, 0x8b, 0x15};
    hook_jump(0xb4270, wct_AILSDL_ms_clock, clk, 4);
    static const uint8_t dbg[] = {0x80, 0x3d};
    hook_jump(0x83bb0, wct_snd_debug_print, dbg, 2);
    HANDLE t = CreateThread(NULL, 1 << 20, service_thread, NULL, 0, NULL);
    SetThreadPriority(t, THREAD_PRIORITY_HIGHEST);
}
