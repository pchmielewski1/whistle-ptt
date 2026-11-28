/*
 * ALSA capture for CardputerZero ES8389 (card 1).
 * Delivers ~1 s float32 mono @ 16 kHz chunks to the callback.
 */
#include "whistle_ptt/audio.h"

#include <alsa/asoundlib.h>

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum {
    WPTT_AUDIO_RATE_HZ = 16000,
    WPTT_AUDIO_CHANNELS = 1,
    /* ~1 s — Cactus docs: feed about one second; 100 ms chunks commit wrong. */
    WPTT_AUDIO_CHUNK_SAMPLES = 16000
};

/* Soft gain. Default 1.0 (unit tests); device unit sets WPTT_MIC_GAIN. */
static float mic_gain(void)
{
    const char *e = getenv("WPTT_MIC_GAIN");
    float g = 1.0f;
    if (e && e[0]) {
        g = (float)atof(e);
        if (g < 0.5f)
            g = 0.5f;
        if (g > 24.0f)
            g = 24.0f;
    }
    return g;
}

/*
 * Cabin/boom cut. WPTT_HPF_HZ (default 120). Set 0 to disable.
 */
static float hpf_hz(void)
{
    const char *e = getenv("WPTT_HPF_HZ");
    float hz = 120.0f;
    if (e && e[0])
        hz = (float)atof(e);
    if (hz < 0.0f)
        hz = 0.0f;
    if (hz > 400.0f)
        hz = 400.0f;
    return hz;
}

struct wptt_audio {
    wptt_audio_chunk_cb cb;
    void *user;
    snd_pcm_t *pcm;
    pthread_t thread;
    atomic_int thread_running;
    atomic_int stop_flag;
    int16_t *s16_buf;
    float *f32_buf;
    float hpf_r; /* exp(-2π fc/fs); 0 = bypass */
    float hpf_x1;
    float hpf_y1;
};

/* --- unit-testable helpers --- */

void wptt_audio_s16le_mono_to_f32(const int16_t *in, size_t n, float *out)
{
    size_t i;
    float g = mic_gain();
    if (!out)
        return;
    if (!in) {
        for (i = 0; i < n; i++)
            out[i] = 0.0f;
        return;
    }
    for (i = 0; i < n; i++) {
        float v = ((float)in[i] / 32768.0f) * g;
        if (v > 1.0f)
            v = 1.0f;
        else if (v < -1.0f)
            v = -1.0f;
        out[i] = v;
    }
}

int wptt_audio_format_is_16k_mono_f32(int rate_hz, int channels, int sample_bytes)
{
    return rate_hz == WPTT_AUDIO_RATE_HZ && channels == WPTT_AUDIO_CHANNELS &&
           sample_bytes == (int)sizeof(float);
}

static int configure_pcm(snd_pcm_t *pcm);

/*
 * Open + configure. Prefer plughw so ES8389 (S24/S32-only hw) can be
 * converted to S16_LE @ 16 kHz for the STT path.
 */
static int open_capture_device(snd_pcm_t **pcm_out)
{
    static const char *candidates[] = {
        "plughw:1,0", /* ES8389-Audio card 1 + format/rate plug */
        "hw:1,0",
        "default",
        "plughw:0,0",
        NULL
    };
    const char **name;
    int err = -ENODEV;

    for (name = candidates; *name; name++) {
        err = snd_pcm_open(pcm_out, *name, SND_PCM_STREAM_CAPTURE, 0);
        if (err < 0)
            continue;
        err = configure_pcm(*pcm_out);
        if (err >= 0)
            return 0;
        snd_pcm_close(*pcm_out);
        *pcm_out = NULL;
    }
    return err < 0 ? err : -ENODEV;
}

static int configure_pcm(snd_pcm_t *pcm)
{
    snd_pcm_hw_params_t *hw = NULL;
    int err;
    unsigned int rate = WPTT_AUDIO_RATE_HZ;
    snd_pcm_uframes_t period = WPTT_AUDIO_CHUNK_SAMPLES;

    err = snd_pcm_hw_params_malloc(&hw);
    if (err < 0)
        return err;
    err = snd_pcm_hw_params_any(pcm, hw);
    if (err < 0)
        goto out;
    err = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    if (err < 0)
        goto out;
    err = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE);
    if (err < 0)
        goto out;
    err = snd_pcm_hw_params_set_channels(pcm, hw, WPTT_AUDIO_CHANNELS);
    if (err < 0)
        goto out;
    err = snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, 0);
    if (err < 0)
        goto out;
    if (rate != WPTT_AUDIO_RATE_HZ) {
        err = -EINVAL;
        goto out;
    }
    err = snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, 0);
    if (err < 0)
        goto out;
    err = snd_pcm_hw_params(pcm, hw);
out:
    snd_pcm_hw_params_free(hw);
    return err;
}

static void apply_hpf(wptt_audio *a, float *x, size_t n)
{
    size_t i;
    float r, x1, y1;

    if (!a || a->hpf_r <= 0.0f || !x)
        return;
    r = a->hpf_r;
    x1 = a->hpf_x1;
    y1 = a->hpf_y1;
    for (i = 0; i < n; i++) {
        float xi = x[i];
        float yi = xi - x1 + r * y1;
        x[i] = yi;
        x1 = xi;
        y1 = yi;
    }
    a->hpf_x1 = x1;
    a->hpf_y1 = y1;
}

/* Reset PCM into a clean PREPARED state for the next capture. */
static int pcm_rearm(snd_pcm_t *pcm)
{
    int err;

    if (!pcm)
        return -EINVAL;
    (void)snd_pcm_drop(pcm);
    err = snd_pcm_prepare(pcm);
    if (err < 0) {
        err = snd_pcm_recover(pcm, err, 1);
        if (err < 0)
            return err;
        err = snd_pcm_prepare(pcm);
    }
    return err;
}

static void *capture_thread(void *arg)
{
    wptt_audio *a = (wptt_audio *)arg;

    while (!atomic_load(&a->stop_flag)) {
        snd_pcm_sframes_t got;
        size_t filled = 0;

        while (filled < (size_t)WPTT_AUDIO_CHUNK_SAMPLES &&
               !atomic_load(&a->stop_flag)) {
            got = snd_pcm_readi(a->pcm, a->s16_buf + filled,
                                WPTT_AUDIO_CHUNK_SAMPLES - filled);
            if (got == -EPIPE || got == -ESTRPIPE) {
                if (snd_pcm_recover(a->pcm, (int)got, 1) < 0)
                    (void)pcm_rearm(a->pcm);
                continue;
            }
            if (got < 0) {
                /* abort() on PTT-up is expected — don't treat as fatal noise. */
                if (!atomic_load(&a->stop_flag)) {
                    fprintf(stderr, "whistle-ptt: alsa readi %s\n",
                            snd_strerror((int)got));
                    fflush(stderr);
                    if (snd_pcm_recover(a->pcm, (int)got, 1) >= 0)
                        continue;
                }
                break;
            }
            filled += (size_t)got;
        }

        if (filled == 0)
            break;
        /*
         * Never zero-pad: silence padding makes Whistle hallucinate
         * "Thank you" / "Dziękuję bardzo" (Cactus llms.txt). Deliver the
         * samples we actually captured (full ~1 s, or final short chunk).
         */
        wptt_audio_s16le_mono_to_f32(a->s16_buf, filled, a->f32_buf);
        apply_hpf(a, a->f32_buf, filled);
        if (a->cb)
            a->cb(a->f32_buf, filled, a->user);
    }
    return NULL;
}

int wptt_audio_open(wptt_audio **out, wptt_audio_chunk_cb cb, void *user)
{
    wptt_audio *a;
    int err;

    if (!out || !cb)
        return -1;

    a = (wptt_audio *)calloc(1, sizeof(*a));
    if (!a)
        return -1;
    a->cb = cb;
    a->user = user;
    a->s16_buf = (int16_t *)calloc(WPTT_AUDIO_CHUNK_SAMPLES, sizeof(int16_t));
    a->f32_buf = (float *)calloc(WPTT_AUDIO_CHUNK_SAMPLES, sizeof(float));
    if (!a->s16_buf || !a->f32_buf) {
        free(a->s16_buf);
        free(a->f32_buf);
        free(a);
        return -1;
    }
    {
        float hz = hpf_hz();
        if (hz > 0.0f)
            a->hpf_r = expf(-2.0f * (float)M_PI * hz /
                            (float)WPTT_AUDIO_RATE_HZ);
        else
            a->hpf_r = 0.0f;
        a->hpf_x1 = 0.0f;
        a->hpf_y1 = 0.0f;
    }

    err = open_capture_device(&a->pcm);
    if (err < 0) {
        /* Allow unit tests / hosts without ES8389: keep object, pcm=NULL. */
        a->pcm = NULL;
    }

    *out = a;
    return 0;
}

void wptt_audio_close(wptt_audio *audio)
{
    if (!audio)
        return;
    (void)wptt_audio_stop(audio);
    if (audio->pcm) {
        snd_pcm_close(audio->pcm);
        audio->pcm = NULL;
    }
    free(audio->s16_buf);
    free(audio->f32_buf);
    free(audio);
}

int wptt_audio_start(wptt_audio *audio)
{
    int err;

    if (!audio || !audio->cb)
        return -1;
    if (atomic_load(&audio->thread_running))
        return 0;
    if (!audio->pcm)
        return -1;

    atomic_store(&audio->stop_flag, 0);
    audio->hpf_x1 = 0.0f;
    audio->hpf_y1 = 0.0f;
    /* Full rearm: after abort()+drop() the stream must be prepared again. */
    err = pcm_rearm(audio->pcm);
    if (err < 0) {
        fprintf(stderr, "whistle-ptt: alsa rearm failed: %s\n",
                snd_strerror(err));
        fflush(stderr);
        return -1;
    }
    if (pthread_create(&audio->thread, NULL, capture_thread, audio) != 0)
        return -1;
    atomic_store(&audio->thread_running, 1);
    return 0;
}

int wptt_audio_stop(wptt_audio *audio)
{
    if (!audio)
        return -1;
    if (!atomic_load(&audio->thread_running))
        return 0;
    /*
     * Signal stop and let the capture thread deliver its last partial
     * period before we tear the PCM down. Immediate drop() was discarding
     * up to ~1 s still sitting in the ALSA buffer on PTT release.
     */
    atomic_store(&audio->stop_flag, 1);
    if (audio->pcm)
        (void)snd_pcm_abort(audio->pcm);
    pthread_join(audio->thread, NULL);
    atomic_store(&audio->thread_running, 0);
    if (audio->pcm)
        (void)pcm_rearm(audio->pcm);
    return 0;
}
