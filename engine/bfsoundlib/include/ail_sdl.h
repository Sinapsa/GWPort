/******************************************************************************/
// Free implementation of Bullfrog's GeneWars strategy game.
/******************************************************************************/
/** @file ail_sdl.h
 *     Miles Audio Interface Library (AIL 3.03) replacement on SDL3.
 * @par Purpose:
 *     GW.EXE v1.1 links Miles AIL 3.03 for its digital sound. The SDL backend
 *     implements the subset of the AIL API the game uses on top of an SDL3
 *     audio stream: sample handles, WAV sample files, double-buffered
 *     streaming, volume/pan/rate/loop, EOS callbacks and AIL timers.
 *     The structures keep the v1.1 (AIL 3.03) layout, since game code passes
 *     them around and may read their fields.
 * @par Comment:
 *     All AIL entry points are cdecl, as in the original. Callbacks (EOS and
 *     timers) are game functions; the platform layer decides in which thread
 *     context AILSDL_service() runs them (see AILSDL_service_due()).
 */
/******************************************************************************/
#ifndef BFSOUNDLIB_AIL_SDL_H_
#define BFSOUNDLIB_AIL_SDL_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* sample status (AIL 3) */
#define SMP_FREE      0x0001
#define SMP_DONE      0x0002
#define SMP_PLAYING   0x0004
#define SMP_STOPPED   0x0008

/* sample formats and flags */
#define DIG_F_MONO_8      0
#define DIG_F_MONO_16     1
#define DIG_F_STEREO_8    2
#define DIG_F_STEREO_16   3
#define DIG_PCM_SIGN      0x0001

/* AIL_install_*_INI results */
#define AIL_INIT_SUCCESS  0
#define AIL_NO_INI_FILE   1
#define AIL_INIT_FAILURE  2

typedef struct AilIoParms {         /* IO_PARMS, 24 bytes */
    uint16_t IO;
    uint16_t IRQ;
    uint16_t DMA_8_bit;
    uint16_t DMA_16_bit;
    int32_t IO_reserved[4];
} AilIoParms;

typedef struct AilIni {             /* AIL_INI, 280 bytes */
    char device_name[128];
    char driver_name[128];
    AilIoParms IO;
} AilIni;

typedef struct AilSample {          /* SAMPLE, 148 bytes */
    void *driver;                   /*  0 HDIGDRIVER */
    uint32_t status;                /*  4 SMP_* */
    void *start[2];                 /*  8 buffer start */
    uint32_t len[2];                /* 16 buffer length, bytes */
    uint32_t pos[2];                /* 24 play position, bytes */
    uint32_t done[2];               /* 32 buffer consumed */
    int32_t current_buffer;         /* 40 */
    int32_t last_buffer;            /* 44 */
    int32_t loop_count;             /* 48 0 = forever */
    int32_t format;                 /* 52 DIG_F_* */
    uint32_t flags;                 /* 56 DIG_PCM_* */
    int32_t playback_rate;          /* 60 Hz */
    int32_t volume;                 /* 64 0..127 */
    int32_t pan;                    /* 68 0..127, 64 = centre */
    uint32_t SOB;                   /* 72 callbacks (game code) */
    uint32_t EOB;                   /* 76 */
    uint32_t EOS;                   /* 80 */
    int32_t user_data[8];           /* 84 */
    int32_t system_data[8];         /* 116 */
} AilSample;

typedef void *HDIGDRIVER;
typedef void *HMDIDRIVER;
typedef AilSample *HSAMPLE;
typedef int32_t HTIMER;

void AILSDL_startup(void);
void AILSDL_shutdown(void);
int32_t AILSDL_set_preference(uint32_t number, int32_t value);
int32_t AILSDL_read_INI(AilIni *ini, const char *filename);

HTIMER AILSDL_register_timer(uint32_t callback);
uint32_t AILSDL_set_timer_user(HTIMER timer, uint32_t user);
void AILSDL_set_timer_period(HTIMER timer, uint32_t microseconds);
void AILSDL_set_timer_frequency(HTIMER timer, uint32_t hertz);
void AILSDL_set_timer_divisor(HTIMER timer, uint32_t PIT_divisor);
int32_t AILSDL_interrupt_divisor(void);
void AILSDL_start_timer(HTIMER timer);
void AILSDL_start_all_timers(void);
void AILSDL_stop_timer(HTIMER timer);
void AILSDL_stop_all_timers(void);
void AILSDL_release_timer_handle(HTIMER timer);
void AILSDL_release_all_timers(void);

int32_t AILSDL_install_DIG_INI(HDIGDRIVER *dig);
HDIGDRIVER AILSDL_install_DIG_driver_file(const char *filename, AilIoParms *io);
void AILSDL_uninstall_DIG_driver(HDIGDRIVER dig);

HSAMPLE AILSDL_allocate_sample_handle(HDIGDRIVER dig);
void AILSDL_release_sample_handle(HSAMPLE S);
void AILSDL_init_sample(HSAMPLE S);
int32_t AILSDL_set_sample_file(HSAMPLE S, const void *file_image, int32_t block);
void AILSDL_set_sample_address(HSAMPLE S, const void *start, uint32_t len);
void AILSDL_set_sample_type(HSAMPLE S, int32_t format, uint32_t flags);
void AILSDL_start_sample(HSAMPLE S);
void AILSDL_stop_sample(HSAMPLE S);
void AILSDL_resume_sample(HSAMPLE S);
void AILSDL_end_sample(HSAMPLE S);
void AILSDL_set_sample_playback_rate(HSAMPLE S, int32_t rate);
void AILSDL_set_sample_volume(HSAMPLE S, int32_t volume);
void AILSDL_set_sample_pan(HSAMPLE S, int32_t pan);
void AILSDL_set_sample_loop_count(HSAMPLE S, int32_t count);
uint32_t AILSDL_sample_status(HSAMPLE S);
int32_t AILSDL_sample_playback_rate(HSAMPLE S);
int32_t AILSDL_sample_volume(HSAMPLE S);
int32_t AILSDL_sample_pan(HSAMPLE S);
int32_t AILSDL_sample_loop_count(HSAMPLE S);
void AILSDL_set_digital_master_volume(HDIGDRIVER dig, int32_t volume);
int32_t AILSDL_digital_master_volume(HDIGDRIVER dig);
int32_t AILSDL_minimum_sample_buffer_size(HDIGDRIVER dig, int32_t rate, int32_t format);
int32_t AILSDL_sample_buffer_ready(HSAMPLE S);
void AILSDL_load_sample_buffer(HSAMPLE S, uint32_t buff_num, void *buffer, uint32_t len);
void AILSDL_set_sample_position(HSAMPLE S, uint32_t pos);
uint32_t AILSDL_sample_position(HSAMPLE S);
uint32_t AILSDL_register_SOB_callback(HSAMPLE S, uint32_t cb);
uint32_t AILSDL_register_EOB_callback(HSAMPLE S, uint32_t cb);
uint32_t AILSDL_register_EOS_callback(HSAMPLE S, uint32_t cb);
uint32_t AILSDL_register_EOF_callback(HSAMPLE S, uint32_t cb);
void AILSDL_set_sample_user_data(HSAMPLE S, uint32_t index, int32_t value);
int32_t AILSDL_sample_user_data(HSAMPLE S, uint32_t index);
int32_t AILSDL_active_sample_count(HDIGDRIVER dig);

/* XMIDI: no MIDI driver is offered (the game plays CD music instead) */
int32_t AILSDL_install_MDI_INI(HMDIDRIVER *mdi);
HMDIDRIVER AILSDL_install_MDI_driver_file(const char *filename, AilIoParms *io);
void AILSDL_uninstall_MDI_driver(HMDIDRIVER mdi);
void *AILSDL_allocate_sequence_handle(HMDIDRIVER mdi);
void AILSDL_sequence_noop(void *S);
int32_t AILSDL_init_sequence(void *S, const void *start, int32_t num);
void AILSDL_sequence_noop2(void *S, int32_t a);
void AILSDL_sequence_noop3(void *S, int32_t a, int32_t b);
uint32_t AILSDL_sequence_status(void *S);

/* Platform side: callbacks (EOS, timers) are game code. AILSDL_service_due()
 * is cheap and thread-safe; when it returns non-zero the platform runs
 * AILSDL_service() in a context where game code may run. */
int AILSDL_service_due(void);

/* Monotonic millisecond clock. Replaces the Smacker sound driver's clock,
 * which counted AIL timer ticks and refined them with a PIT read. */
uint32_t AILSDL_ms_clock(void);
void AILSDL_service(void);

/* Log sink, set by the platform (printf-style); may be NULL */
extern void (*AILSDL_log)(const char *fmt, ...);
extern int AILSDL_trace;
/* the playback rate factor for a sample (pitch variation, 1 = none; below
 * 0: backwards at -factor, not for streams), asked from the audio thread
 * with the mixer locked at its first mix after a start: quick, and no
 * AILSDL calls */
extern float (*AILSDL_pitch_for)(HSAMPLE S);
/* Optional: play only part of a one-shot sample. Asked at its first mix;
 * returns 1 and w = {start, fade-in end, fade-out start, end} as fractions
 * of its length: it plays from start, fading in, and stops at end. */
extern int (*AILSDL_window_for)(HSAMPLE S, float w[4]);
/* low-pass a sample at hz (0 = off), for distant sounds; reset when it starts */
void AILSDL_set_sample_lowpass(HSAMPLE S, float hz);          /* 1: log sample starts and files, 2: also stream buffers */

/* the whole output (samples and CD music) held (1) or going again (0) */
void AILSDL_pause_output(int pause);

/* CD music player (cd_mp3.c), mixed into the same output stream */
int cdmp3_scan(const char *dir);                /* returns number of tracks */
uint32_t cdmp3_track_frames(int track);         /* track 0..n-1, length in 1/75 s */
void cdmp3_play(int track, uint32_t offset_frames, uint32_t length_frames);
void cdmp3_stop(void);
void cdmp3_resume(void);
void cdmp3_set_volume(int volume);              /* 0..255 */
void cdmp3_mix(float *out, int frames, int rate);   /* adds into interleaved stereo */

#ifdef __cplusplus
};
#endif

#endif // BFSOUNDLIB_AIL_SDL_H_
/******************************************************************************/
