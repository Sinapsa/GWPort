/******************************************************************************/
// Free implementation of Bullfrog's GeneWars strategy game.
/******************************************************************************/
/** @file ail_sdl.c
 *     Miles AIL 3.03 digital audio API on SDL3.
 * @par Purpose:
 *     Replaces the sound hardware drivers: samples are mixed in float, with
 *     linear interpolation, into one SDL3 stereo stream, together with the
 *     CD music player (cd_mp3.c).
 * @par Comment:
 *     Threads: AIL calls come from the game (or from callbacks run by
 *     AILSDL_service); the SDL audio thread mixes. Sample state is shared
 *     under mix_lock. Callbacks are never run with mix_lock held, since they
 *     call back into the AIL API.
 */
/******************************************************************************/
#include "ail_sdl.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(AilSample) == 148, "SAMPLE layout (AIL 3.03)");
_Static_assert(sizeof(AilIni) == 280, "AIL_INI layout");

#define MIX_RATE     44100
#define MAX_SAMPLES  64
#define MAX_TIMERS   16

void (*AILSDL_log)(const char *fmt, ...);
int AILSDL_trace;
#define LOG(...) do { if (AILSDL_log) AILSDL_log(__VA_ARGS__); } while (0)

/* the one "digital driver": 140 bytes like DIG_DRIVER, never read by us */
static uint8_t dig_driver[140];

static AilSample samples[MAX_SAMPLES];
static double sample_frac[MAX_SAMPLES];     /* position within the frame */
static volatile int32_t eos_pending[MAX_SAMPLES];

/* Against clicks: a sample fades in over RAMP output frames (~3 ms) when it
 * starts or resumes and fades out over its last RAMP frames; one cut while
 * playing (stop, end, a restart, init) leaves a RAMP-frame fade-out tail,
 * rendered at the cut and mixed afterwards. */
#define RAMP 128
static uint32_t ramp_in[MAX_SAMPLES];        /* frames mixed since the (re)start, up to RAMP */
static float tail[MAX_SAMPLES][2 * RAMP];
static int tail_len[MAX_SAMPLES], tail_pos[MAX_SAMPLES];
/* the playback rate factor (pitch variation), asked for at the first mix;
 * a negative factor plays the sample backwards (the game still sees the
 * position run forwards: only the frames read are mirrored) */
float (*AILSDL_pitch_for)(HSAMPLE S);
static float pitch[MAX_SAMPLES];
static uint8_t reverse[MAX_SAMPLES];
static uint8_t pitch_pending[MAX_SAMPLES];
/* the part of a one-shot to play (AILSDL_window_for), in frames: start,
 * fade-in end, fade-out start, end */
int (*AILSDL_window_for)(HSAMPLE S, float w[4]);
static uint32_t win[MAX_SAMPLES][4];
static uint8_t win_on[MAX_SAMPLES];
/* a low-pass (one pole) per sample, for distant sounds: lp_want is the
 * coefficient asked for (1 = off), lp_a the one in use, gliding to it over
 * each mixed block; lp_y the filter's state */
static float lp_want[MAX_SAMPLES], lp_a[MAX_SAMPLES], lp_y[MAX_SAMPLES][2];

static SDL_AudioStream *stream;
static SDL_Mutex *mix_lock;
static int master_volume = 127;
static int32_t preferences[32];

static void lock(void)   { if (mix_lock) SDL_LockMutex(mix_lock); }
static void unlock(void) { if (mix_lock) SDL_UnlockMutex(mix_lock); }

static int valid(HSAMPLE S)
{
    return S >= samples && S < samples + MAX_SAMPLES;
}

/******************************************************************************/
/* mixing */

static int bytes_per_frame(int32_t format)
{
    return (format & 1 ? 2 : 1) * (format & 2 ? 2 : 1);
}

/* one frame of buffer b as floats in -1..1 */
static void read_frame(const AilSample *S, int b, uint32_t i, float *l, float *r)
{
    const uint8_t *p = (const uint8_t *)S->start[b];
    switch (S->format & 3) {
    case DIG_F_MONO_8: {
        int v = S->flags & DIG_PCM_SIGN ? (int8_t)p[i] : p[i] - 128;
        *l = *r = v / 128.0f;
        break;
    }
    case DIG_F_STEREO_8:
        if (S->flags & DIG_PCM_SIGN) {
            *l = (int8_t)p[2 * i] / 128.0f;
            *r = (int8_t)p[2 * i + 1] / 128.0f;
        } else {
            *l = (p[2 * i] - 128) / 128.0f;
            *r = (p[2 * i + 1] - 128) / 128.0f;
        }
        break;
    case DIG_F_MONO_16:
        *l = *r = ((const int16_t *)p)[i] / 32768.0f;
        break;
    default:
        *l = ((const int16_t *)p)[2 * i] / 32768.0f;
        *r = ((const int16_t *)p)[2 * i + 1] / 32768.0f;
        break;
    }
}

/* the current buffer has run out: loop, switch buffers or finish.
 * Returns 0 when the sample stopped. */
static int buffer_end(int n)
{
    AilSample *S = &samples[n];
    int b = S->current_buffer;
    if (S->system_data[0]) {                /* double-buffered stream */
        S->done[b] = 1;
        S->pos[b] = S->len[b];
        int o = b ^ 1;
        if (!S->done[o] && S->len[o]) {
            S->current_buffer = o;
            S->pos[o] = 0;
            return 1;
        }
        S->status = SMP_DONE;               /* starved or ended */
        eos_pending[n] = 1;
        return 0;
    }
    if (S->loop_count != 1) {
        if (S->loop_count > 1)
            S->loop_count--;
        S->pos[b] = 0;
        return 1;
    }
    S->pos[b] = S->len[b];
    S->status = SMP_DONE;
    eos_pending[n] = 1;
    return 0;
}

static void mix_sample(int n, float *out, int frames)
{
    AilSample *S = &samples[n];
    float vol = S->volume / 127.0f * master_volume / 127.0f;
    int pan = S->pan;
    float gl = vol * (pan <= 64 ? 1.0f : (127 - pan) / 63.0f);
    float gr = vol * (pan >= 64 ? 1.0f : pan / 64.0f);
    if (pitch_pending[n]) {
        pitch_pending[n] = 0;
        pitch[n] = AILSDL_pitch_for ? AILSDL_pitch_for(S) : 1.0f;
        reverse[n] = pitch[n] < 0 && !S->system_data[0];
        if (pitch[n] < 0) pitch[n] = -pitch[n];
        if (!(pitch[n] > 0.5f && pitch[n] < 2.0f)) pitch[n] = 1.0f;
        win_on[n] = 0;
        float w[4];
        if (AILSDL_window_for && !S->system_data[0] && !reverse[n] && S->loop_count == 1
            && AILSDL_window_for(S, w)) {
            int wb = S->current_buffer, wbpf = bytes_per_frame(S->format);
            uint32_t nfr = S->len[wb] / wbpf;
            for (int k = 0; k < 4; k++) {
                float f = w[k] < 0 ? 0 : w[k] > 1 ? 1 : w[k];
                win[n][k] = (uint32_t)(f * nfr);
            }
            if (win[n][3] > win[n][0]) {
                win_on[n] = 1;
                if (S->pos[wb] / wbpf < win[n][0]) S->pos[wb] = win[n][0] * wbpf;
            }
        }
    }
    double step = (double)S->playback_rate / MIX_RATE * (pitch[n] > 0 ? pitch[n] : 1.0f);
    if (step <= 0) step = 1;
    int bpf = bytes_per_frame(S->format);
    double frac = sample_frac[n];
    float a0 = lp_a[n], a1 = lp_want[n], da = frames > 0 ? (a1 - a0) / frames : 0;
    int filt = a0 < 1.0f || a1 < 1.0f;
    float yl = lp_y[n][0], yr = lp_y[n][1];
    int fade_end = !S->system_data[0] && S->loop_count == 1;   /* a one-shot ends here */

    for (int i = 0; i < frames; i++) {
        int b = S->current_buffer;
        uint32_t nfr = S->len[b] / bpf;
        uint32_t idx = S->pos[b] / bpf;
        if (idx >= nfr) {
            if (!buffer_end(n)) break;
            b = S->current_buffer;
            nfr = S->len[b] / bpf;
            idx = S->pos[b] / bpf;
            if (idx >= nfr) { S->status = SMP_DONE; eos_pending[n] = 1; break; }
        }
        float l0, r0, l1, r1;
        if (reverse[n]) {
            uint32_t ri = nfr - 1 - idx;
            read_frame(S, b, ri, &l0, &r0);
            if (ri > 0) read_frame(S, b, ri - 1, &l1, &r1);
            else { l1 = l0; r1 = r0; }
        } else {
            read_frame(S, b, idx, &l0, &r0);
            if (idx + 1 < nfr) read_frame(S, b, idx + 1, &l1, &r1);
            else { l1 = l0; r1 = r0; }
        }
        float f = (float)frac, g = 1.0f;
        if (win_on[n]) {
            const uint32_t *w = win[n];
            if (idx >= w[3]) {
                S->pos[b] = S->len[b];
                S->status = SMP_DONE;
                eos_pending[n] = 1;
                break;
            }
            double x = idx + frac;
            if (idx < w[1] && w[1] > w[0]) g *= (float)((x - w[0]) / (w[1] - w[0]));
            if (idx >= w[2] && w[3] > w[2]) g *= (float)((w[3] - x) / (w[3] - w[2]));
            if (g < 0) g = 0;
        }
        if (ramp_in[n] < RAMP) g *= (float)ramp_in[n]++ / RAMP;
        if (fade_end) {
            double left = ((double)(nfr - idx) - frac) / step;
            if (left < RAMP) g *= (float)(left > 0 ? left / RAMP : 0);
        }
        float xl = l0 + (l1 - l0) * f, xr = r0 + (r1 - r0) * f;
        if (filt) {
            float a = a0 + da * (float)i;
            yl += a * (xl - yl);
            yr += a * (xr - yr);
            xl = yl;
            xr = yr;
        }
        out[2 * i]     += xl * gl * g;
        out[2 * i + 1] += xr * gr * g;
        frac += step;
        uint32_t adv = (uint32_t)frac;
        frac -= adv;
        S->pos[b] = (idx + adv) * bpf;
    }
    sample_frac[n] = frac;
    lp_a[n] = a1;
    lp_y[n][0] = yl;
    lp_y[n][1] = yr;
}

/* a playing sample is cut: render its next RAMP frames, fading out, as a
 * tail (mix_lock held). The sample's state is put back afterwards. */
static void cut_locked(int n)
{
    if (samples[n].status != SMP_PLAYING) return;
    AilSample keep = samples[n];
    double frac = sample_frac[n];
    int32_t eos = eos_pending[n];
    uint32_t r = ramp_in[n];
    float la = lp_a[n], ly0 = lp_y[n][0], ly1 = lp_y[n][1];
    float t[2 * RAMP];
    memset(t, 0, sizeof t);
    mix_sample(n, t, RAMP);
    samples[n] = keep;
    sample_frac[n] = frac;
    eos_pending[n] = eos;
    ramp_in[n] = r;
    lp_a[n] = la;
    lp_y[n][0] = ly0;
    lp_y[n][1] = ly1;
    /* what is left of an older tail goes on under the new one */
    int old = tail_len[n] - tail_pos[n];
    for (int i = 0; i < RAMP; i++) {
        float g = 1.0f - (float)i / RAMP;
        t[2 * i] *= g;
        t[2 * i + 1] *= g;
        if (i < old) {
            t[2 * i] += tail[n][2 * (tail_pos[n] + i)];
            t[2 * i + 1] += tail[n][2 * (tail_pos[n] + i) + 1];
        }
    }
    memcpy(tail[n], t, sizeof t);
    tail_len[n] = RAMP;
    tail_pos[n] = 0;
}

/* a sample (re)starts: fade in, choose the pitch again */
static void restart_locked(int n)
{
    ramp_in[n] = 0;
    pitch_pending[n] = 1;
    lp_want[n] = lp_a[n] = 1.0f;
    lp_y[n][0] = lp_y[n][1] = 0;
}

static void SDLCALL audio_callback(void *userdata, SDL_AudioStream *st, int additional, int total)
{
    static float buf[2 * 1024];
    int frames = additional / (int)(2 * sizeof(float));
    while (frames > 0) {
        int n = frames > 1024 ? 1024 : frames;
        memset(buf, 0, sizeof(float) * 2 * n);
        lock();
        for (int s = 0; s < MAX_SAMPLES; s++) {
            if (samples[s].status == SMP_PLAYING)
                mix_sample(s, buf, n);
            if (tail_pos[s] < tail_len[s]) {
                int k = tail_len[s] - tail_pos[s];
                if (k > n) k = n;
                for (int i = 0; i < 2 * k; i++)
                    buf[i] += tail[s][2 * tail_pos[s] + i];
                tail_pos[s] += k;
            }
        }
        unlock();
        cdmp3_mix(buf, n, MIX_RATE);
        for (int i = 0; i < 2 * n; i++) {
            float v = buf[i];
            buf[i] = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
        }
        SDL_PutAudioStreamData(st, buf, (int)(sizeof(float) * 2 * n));
        frames -= n;
    }
}

static int open_device(void)
{
    if (stream)
        return 1;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LOG("ail: SDL audio init failed: %s", SDL_GetError());
        return 0;
    }
    if (!mix_lock)
        mix_lock = SDL_CreateMutex();
    SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, MIX_RATE };
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, NULL);
    if (!stream) {
        LOG("ail: cannot open audio device: %s", SDL_GetError());
        return 0;
    }
    SDL_ResumeAudioStreamDevice(stream);
    LOG("ail: SDL3 audio open (%s, %d Hz stereo)", SDL_GetCurrentAudioDriver(), MIX_RATE);
    return 1;
}

void AILSDL_pause_output(int pause)
{
    if (!stream) return;
    if (pause) SDL_PauseAudioStreamDevice(stream);
    else SDL_ResumeAudioStreamDevice(stream);
}

/******************************************************************************/
/* startup, preferences, drivers */

static void timers_reset(void);

void AILSDL_startup(void)
{
    LOG("ail: startup");
}

void AILSDL_shutdown(void)
{
    LOG("ail: shutdown");
    lock();
    for (int i = 0; i < MAX_SAMPLES; i++) {
        samples[i].status = SMP_FREE;
        eos_pending[i] = 0;
    }
    unlock();
    timers_reset();
}

int32_t AILSDL_set_preference(uint32_t number, int32_t value)
{
    if (number >= 32) return 0;
    int32_t old = preferences[number];
    preferences[number] = value;
    return old;
}

int32_t AILSDL_read_INI(AilIni *ini, const char *filename)
{
    /* only the digital driver exists; there is no MIDI driver */
    if (!filename || !(strstr(filename, "DIG") || strstr(filename, "dig")))
        return 0;
    memset(ini, 0, sizeof *ini);
    strcpy(ini->device_name, "Windows audio (SDL3)");
    strcpy(ini->driver_name, "SDL3.DIG");
    ini->IO.IO = 0x220;
    ini->IO.IRQ = 5;
    ini->IO.DMA_8_bit = 1;
    ini->IO.DMA_16_bit = 5;
    return 1;
}

int32_t AILSDL_install_DIG_INI(HDIGDRIVER *dig)
{
    if (!open_device()) {
        *dig = 0;
        return AIL_INIT_FAILURE;
    }
    *dig = dig_driver;
    return AIL_INIT_SUCCESS;
}

HDIGDRIVER AILSDL_install_DIG_driver_file(const char *filename, AilIoParms *io)
{
    return open_device() ? dig_driver : 0;
}

void AILSDL_uninstall_DIG_driver(HDIGDRIVER dig)
{
    lock();
    for (int i = 0; i < MAX_SAMPLES; i++)
        if (samples[i].status != SMP_FREE)
            samples[i].status = SMP_DONE;
    unlock();
}

/******************************************************************************/
/* samples */

static void init_locked(HSAMPLE S)
{
    cut_locked((int)(S - samples));
    void *drv = S->driver;
    memset(S, 0, sizeof *S);
    S->driver = drv;
    S->status = SMP_DONE;
    S->done[0] = S->done[1] = 1;
    S->loop_count = 1;
    S->format = DIG_F_MONO_8;
    S->playback_rate = 11025;
    S->volume = preferences[3] > 0 && preferences[3] <= 127 ? preferences[3] : 127;
    S->pan = 64;
    sample_frac[S - samples] = 0;
    eos_pending[S - samples] = 0;
    lp_want[S - samples] = lp_a[S - samples] = 1.0f;
}

HSAMPLE AILSDL_allocate_sample_handle(HDIGDRIVER dig)
{
    HSAMPLE S = 0;
    lock();
    for (int i = 0; i < MAX_SAMPLES; i++)
        if (samples[i].status == SMP_FREE || samples[i].status == 0) {
            S = &samples[i];
            S->driver = dig;
            init_locked(S);
            break;
        }
    unlock();
    if (!S) LOG("ail: out of sample handles");
    return S;
}

void AILSDL_release_sample_handle(HSAMPLE S)
{
    if (!valid(S)) return;
    lock();
    cut_locked((int)(S - samples));
    S->status = SMP_FREE;
    eos_pending[S - samples] = 0;
    unlock();
}

void AILSDL_init_sample(HSAMPLE S)
{
    if (!valid(S)) return;
    lock();
    init_locked(S);
    unlock();
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int32_t AILSDL_set_sample_file(HSAMPLE S, const void *file_image, int32_t block)
{
    const uint8_t *p = (const uint8_t *)file_image;
    if (!valid(S) || !p) return 0;
    if (memcmp(p, "RIFF", 4) != 0 || memcmp(p + 8, "WAVE", 4) != 0) {
        static int warned;
        if (warned++ < 5) LOG("ail: sample file is not a WAV (%02x %02x %02x %02x)", p[0], p[1], p[2], p[3]);
        return 0;
    }
    uint32_t riff_end = 8 + rd32(p + 4);
    uint32_t off = 12;
    int channels = 0, bits = 0, tag = 0;
    uint32_t rate = 0;
    const uint8_t *data = 0;
    uint32_t data_len = 0;
    while (off + 8 <= riff_end) {
        uint32_t clen = rd32(p + off + 4);
        if (!memcmp(p + off, "fmt ", 4)) {
            tag = rd16(p + off + 8);
            channels = rd16(p + off + 10);
            rate = rd32(p + off + 12);
            bits = rd16(p + off + 22);
        } else if (!memcmp(p + off, "data", 4)) {
            data = p + off + 8;
            data_len = clen;
            break;
        }
        off += 8 + clen + (clen & 1);
    }
    if (AILSDL_trace)
        LOG("ail: set_sample_file %d: tag %d, %d bit, %d ch, %u Hz, %u bytes", (int)(S - samples),
            tag, bits, channels, rate, data_len);
    if (!data || tag != 1 || (bits != 8 && bits != 16) || channels < 1 || channels > 2) {
        static int warned;
        if (warned++ < 5) LOG("ail: unsupported WAV (tag %d, %d bit, %d ch)", tag, bits, channels);
        return 0;
    }
    lock();
    S->format = (bits == 16 ? 1 : 0) | (channels == 2 ? 2 : 0);
    S->flags = bits == 16 ? DIG_PCM_SIGN : 0;
    S->playback_rate = (int32_t)rate;
    S->start[0] = (void *)data;
    S->len[0] = data_len;
    S->pos[0] = 0;
    S->current_buffer = 0;
    S->system_data[0] = 0;
    sample_frac[S - samples] = 0;
    unlock();
    return 1;
}

void AILSDL_set_sample_address(HSAMPLE S, const void *start, uint32_t len)
{
    if (!valid(S)) return;
    lock();
    S->start[0] = (void *)start;
    S->len[0] = len;
    S->pos[0] = 0;
    S->current_buffer = 0;
    S->system_data[0] = 0;
    sample_frac[S - samples] = 0;
    unlock();
}

void AILSDL_set_sample_type(HSAMPLE S, int32_t format, uint32_t flags)
{
    if (!valid(S)) return;
    lock();
    S->format = format & 3;
    S->flags = flags;
    unlock();
}

void AILSDL_start_sample(HSAMPLE S)
{
    if (!valid(S)) return;
    lock();
    if (S->status != SMP_FREE && S->len[S->current_buffer]) {
        cut_locked((int)(S - samples));
        restart_locked((int)(S - samples));
        S->pos[S->current_buffer] = 0;
        sample_frac[S - samples] = 0;
        eos_pending[S - samples] = 0;
        S->status = SMP_PLAYING;
    }
    unlock();
    if (AILSDL_trace)
        LOG("ail: start %d: format %d, %d Hz, %u bytes, vol %d, pan %d, loops %d", (int)(S - samples),
            S->format, S->playback_rate, S->len[S->current_buffer], S->volume, S->pan, S->loop_count);
}

void AILSDL_stop_sample(HSAMPLE S)
{
    if (!valid(S)) return;
    lock();
    cut_locked((int)(S - samples));
    if (S->status == SMP_PLAYING)
        S->status = SMP_STOPPED;
    unlock();
}

void AILSDL_resume_sample(HSAMPLE S)
{
    if (!valid(S)) return;
    lock();
    if (S->status == SMP_STOPPED) {
        ramp_in[S - samples] = 0;
        S->status = SMP_PLAYING;
    }
    unlock();
}

void AILSDL_end_sample(HSAMPLE S)
{
    if (!valid(S)) return;
    uint32_t cb = 0;
    lock();
    if (S->status == SMP_PLAYING || S->status == SMP_STOPPED) {
        cut_locked((int)(S - samples));
        S->status = SMP_DONE;
        cb = S->EOS;
    }
    eos_pending[S - samples] = 0;
    unlock();
    /* like AIL, ending a sample reports its end at once */
    if (cb)
        ((void (*)(HSAMPLE))(uintptr_t)cb)(S);
}

void AILSDL_set_sample_playback_rate(HSAMPLE S, int32_t rate)
{
    if (valid(S)) S->playback_rate = rate;
}

void AILSDL_set_sample_volume(HSAMPLE S, int32_t volume)
{
    if (valid(S)) S->volume = volume < 0 ? 0 : volume > 127 ? 127 : volume;
}

void AILSDL_set_sample_lowpass(HSAMPLE S, float hz)
{
    if (!valid(S)) return;
    float a = hz > 0 && hz < MIX_RATE / 2 ? 1.0f - expf(-2.0f * 3.14159265f * hz / MIX_RATE) : 1.0f;
    lock();
    lp_want[S - samples] = a;
    unlock();
}

void AILSDL_set_sample_pan(HSAMPLE S, int32_t pan)
{
    if (valid(S)) S->pan = pan < 0 ? 0 : pan > 127 ? 127 : pan;
}

void AILSDL_set_sample_loop_count(HSAMPLE S, int32_t count)
{
    if (valid(S)) S->loop_count = count;
}

uint32_t AILSDL_sample_status(HSAMPLE S)        { return valid(S) ? S->status : SMP_FREE; }
int32_t AILSDL_sample_playback_rate(HSAMPLE S)  { return valid(S) ? S->playback_rate : 0; }
int32_t AILSDL_sample_volume(HSAMPLE S)         { return valid(S) ? S->volume : 0; }
int32_t AILSDL_sample_pan(HSAMPLE S)            { return valid(S) ? S->pan : 64; }
int32_t AILSDL_sample_loop_count(HSAMPLE S)     { return valid(S) ? S->loop_count : 0; }

void AILSDL_set_digital_master_volume(HDIGDRIVER dig, int32_t volume)
{
    master_volume = volume < 0 ? 0 : volume > 127 ? 127 : volume;
}

int32_t AILSDL_digital_master_volume(HDIGDRIVER dig)
{
    return master_volume;
}

/* double-buffered streaming */

int32_t AILSDL_minimum_sample_buffer_size(HDIGDRIVER dig, int32_t rate, int32_t format)
{
    /* about 1/10 s of data, 16-byte multiple */
    int32_t n = rate * bytes_per_frame(format) / 10;
    n = (n + 15) & ~15;
    return n < 2048 ? 2048 : n;
}

int32_t AILSDL_sample_buffer_ready(HSAMPLE S)
{
    if (!valid(S)) return -1;
    int32_t r = -1;
    lock();
    if (S->done[0] && S->done[1]) {
        r = S->last_buffer ^ 1;
        S->last_buffer = r;
    } else if (S->done[0]) {
        r = 0;
    } else if (S->done[1]) {
        r = 1;
    }
    if (r >= 0) S->last_buffer = r;
    unlock();
    return r;
}

void AILSDL_load_sample_buffer(HSAMPLE S, uint32_t buff_num, void *buffer, uint32_t len)
{
    if (!valid(S) || buff_num > 1) return;
    if (AILSDL_trace > 1)
        LOG("ail: load_buffer %d[%u] %u bytes, status %u", (int)(S - samples), buff_num, len, S->status);
    lock();
    S->system_data[0] = 1;                  /* streaming mode */
    S->start[buff_num] = buffer;
    S->len[buff_num] = len;
    S->pos[buff_num] = 0;
    S->done[buff_num] = len == 0;
    if (len && S->status != SMP_PLAYING && S->status != SMP_STOPPED && S->status != SMP_FREE) {
        S->current_buffer = (int32_t)buff_num;
        sample_frac[S - samples] = 0;
        eos_pending[S - samples] = 0;
        restart_locked((int)(S - samples));
        S->status = SMP_PLAYING;
    }
    unlock();
}

void AILSDL_set_sample_position(HSAMPLE S, uint32_t pos)
{
    if (!valid(S)) return;
    lock();
    int bpf = bytes_per_frame(S->format);
    pos -= pos % bpf;
    S->pos[S->current_buffer] = pos > S->len[S->current_buffer] ? S->len[S->current_buffer] : pos;
    sample_frac[S - samples] = 0;
    unlock();
}

uint32_t AILSDL_sample_position(HSAMPLE S)
{
    return valid(S) ? S->pos[S->current_buffer] : 0;
}

static uint32_t swap_cb(uint32_t *slot, uint32_t cb, const char *name)
{
    uint32_t old = *slot;
    *slot = cb;
    static int warned;
    if (cb && name && warned++ < 3) LOG("ail: %s callback %08x registered but not supported", name, cb);
    return old;
}

uint32_t AILSDL_register_SOB_callback(HSAMPLE S, uint32_t cb) { return valid(S) ? swap_cb(&S->SOB, cb, "SOB") : 0; }
uint32_t AILSDL_register_EOB_callback(HSAMPLE S, uint32_t cb) { return valid(S) ? swap_cb(&S->EOB, cb, "EOB") : 0; }
uint32_t AILSDL_register_EOS_callback(HSAMPLE S, uint32_t cb) { return valid(S) ? swap_cb(&S->EOS, cb, NULL) : 0; }
uint32_t AILSDL_register_EOF_callback(HSAMPLE S, uint32_t cb) { return 0; }

void AILSDL_set_sample_user_data(HSAMPLE S, uint32_t index, int32_t value)
{
    if (valid(S) && index < 8) S->user_data[index] = value;
}

int32_t AILSDL_sample_user_data(HSAMPLE S, uint32_t index)
{
    return valid(S) && index < 8 ? S->user_data[index] : 0;
}

int32_t AILSDL_active_sample_count(HDIGDRIVER dig)
{
    int n = 0;
    for (int i = 0; i < MAX_SAMPLES; i++)
        n += samples[i].status == SMP_PLAYING;
    return n;
}

/******************************************************************************/
/* XMIDI: not offered */

int32_t AILSDL_install_MDI_INI(HMDIDRIVER *mdi) { *mdi = 0; return AIL_NO_INI_FILE; }
HMDIDRIVER AILSDL_install_MDI_driver_file(const char *filename, AilIoParms *io) { return 0; }
void AILSDL_uninstall_MDI_driver(HMDIDRIVER mdi) {}
void *AILSDL_allocate_sequence_handle(HMDIDRIVER mdi) { return 0; }
void AILSDL_sequence_noop(void *S) {}
int32_t AILSDL_init_sequence(void *S, const void *start, int32_t num) { return 0; }
void AILSDL_sequence_noop2(void *S, int32_t a) {}
void AILSDL_sequence_noop3(void *S, int32_t a, int32_t b) {}
uint32_t AILSDL_sequence_status(void *S) { return 2; /* SEQ_DONE */ }

/******************************************************************************/
/* timers */

typedef struct {
    int state;              /* 0 free, 1 stopped, 2 running */
    uint32_t callback;
    uint32_t user;
    uint64_t period_ns;
    uint64_t next_ns;
} AilTimer;

static AilTimer timers[MAX_TIMERS];

static void timers_reset(void)
{
    memset(timers, 0, sizeof timers);
}

static int timer_ok(HTIMER t) { return t >= 0 && t < MAX_TIMERS && timers[t].state; }

HTIMER AILSDL_register_timer(uint32_t callback)
{
    for (int i = 0; i < MAX_TIMERS; i++)
        if (!timers[i].state) {
            timers[i].callback = callback;
            timers[i].user = 0;
            timers[i].period_ns = 10000000;     /* 100 Hz until set */
            timers[i].state = 1;
            return i;
        }
    LOG("ail: out of timers");
    return -1;
}

uint32_t AILSDL_set_timer_user(HTIMER t, uint32_t user)
{
    if (!timer_ok(t)) return 0;
    uint32_t old = timers[t].user;
    timers[t].user = user;
    return old;
}

static void set_period(HTIMER t, uint64_t ns)
{
    if (!timer_ok(t)) return;
    if (ns < 1000000) ns = 1000000;             /* at most 1 kHz */
    timers[t].period_ns = ns;
    timers[t].next_ns = SDL_GetTicksNS() + ns;
}

void AILSDL_set_timer_period(HTIMER t, uint32_t us)     { set_period(t, (uint64_t)us * 1000); }
void AILSDL_set_timer_frequency(HTIMER t, uint32_t hz)  { set_period(t, hz ? 1000000000ull / hz : 1000000000ull); }
void AILSDL_set_timer_divisor(HTIMER t, uint32_t d)     { set_period(t, (uint64_t)(d ? d : 65536) * 1000000000ull / 1193182); }
int32_t AILSDL_interrupt_divisor(void)                  { return 65536; }

void AILSDL_start_timer(HTIMER t)
{
    if (!timer_ok(t)) return;
    if (timers[t].state != 2)
        timers[t].next_ns = SDL_GetTicksNS() + timers[t].period_ns;
    timers[t].state = 2;
}

void AILSDL_stop_timer(HTIMER t)
{
    if (timer_ok(t)) timers[t].state = 1;
}

void AILSDL_start_all_timers(void)  { for (int i = 0; i < MAX_TIMERS; i++) AILSDL_start_timer(i); }
void AILSDL_stop_all_timers(void)   { for (int i = 0; i < MAX_TIMERS; i++) AILSDL_stop_timer(i); }
void AILSDL_release_timer_handle(HTIMER t) { if (t >= 0 && t < MAX_TIMERS) timers[t].state = 0; }
void AILSDL_release_all_timers(void) { timers_reset(); }

/******************************************************************************/
/* callbacks */

uint32_t AILSDL_ms_clock(void)
{
    return (uint32_t)(SDL_GetTicksNS() / 1000000);
}

int AILSDL_service_due(void)
{
    uint64_t now = SDL_GetTicksNS();
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].state == 2 && now >= timers[i].next_ns)
            return 1;
    for (int i = 0; i < MAX_SAMPLES; i++)
        if (eos_pending[i])
            return 1;
    return 0;
}

void AILSDL_service(void)
{
    for (int i = 0; i < MAX_SAMPLES; i++) {
        if (!eos_pending[i]) continue;
        uint32_t cb = 0;
        lock();
        if (eos_pending[i] && samples[i].status == SMP_DONE)
            cb = samples[i].EOS;
        eos_pending[i] = 0;
        unlock();
        if (cb)
            ((void (*)(HSAMPLE))(uintptr_t)cb)(&samples[i]);
    }
    uint64_t now = SDL_GetTicksNS();
    for (int i = 0; i < MAX_TIMERS; i++) {
        AilTimer *t = &timers[i];
        if (t->state != 2 || now < t->next_ns) continue;
        /* one call per elapsed period, so tick-counting clocks keep time;
         * after a long stall, only a few are made up */
        int calls = 0;
        while (t->state == 2 && now >= t->next_ns && calls < 8) {
            t->next_ns += t->period_ns;
            calls++;
            if (t->callback)
                ((void (*)(uint32_t))(uintptr_t)t->callback)(t->user);
        }
        if (t->state == 2 && t->next_ns <= now)
            t->next_ns = now + t->period_ns;
    }
}
/******************************************************************************/
