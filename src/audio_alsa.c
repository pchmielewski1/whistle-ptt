/*
 * ALSA capture for CardputerZero ES8389 (card 1).
 * Delivers ~1 s float32 mono @ 16 kHz chunks to the callback.
 */
#include "whistle_ptt/audio.h"

#include <alsa/asoundlib.h>

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    WPTT_AUDIO_RATE_HZ = 16000,
    WPTT_AUDIO_CHANNELS = 1,
    /* 0.5 s chunks → faster first partial on CM0 (was 1.0 s / 16000). */
    WPTT_AUDIO_CHUNK_SAMPLES = 8000
};

struct wptt_audio {
    wptt_audio_chunk_cb cb;
    void *user;
    snd_pcm_t *pcm;
    pthread_t thread;
    atomic_int thread_running;
    atomic_int stop_flag;
    int16_t *s16_buf;
    float *f32_buf;
};

/* --- unit-testable helpers --- */

void wptt_audio_s16le_mono_to_f32(const int16_t *in, size_t n, float *out)
{
    size_t i;
    if (!out)
        return;
    if (!in) {
        for (i = 0; i < n; i++)
            out[i] = 0.0f;
        return;
    }
    for (i = 0; i < n; i++)
        out[i] = (float)in[i] / 32768.0f;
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
            if (got == -EPIPE) {
                snd_pcm_prepare(a->pcm);
                continue;
            }
            if (got < 0) {
                atomic_store(&a->stop_flag, 1);
                break;
            }
            filled += (size_t)got;
        }

        if (filled == 0)
            break;
        if (filled < (size_t)WPTT_AUDIO_CHUNK_SAMPLES) {
            memset(a->s16_buf + filled, 0,
                   (WPTT_AUDIO_CHUNK_SAMPLES - filled) * sizeof(int16_t));
            filled = WPTT_AUDIO_CHUNK_SAMPLES;
        }

        wptt_audio_s16le_mono_to_f32(a->s16_buf, filled, a->f32_buf);
        if (a->cb && !atomic_load(&a->stop_flag))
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
    err = snd_pcm_prepare(audio->pcm);
    if (err < 0)
        return -1;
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
    atomic_store(&audio->stop_flag, 1);
    if (audio->pcm)
        snd_pcm_drop(audio->pcm);
    pthread_join(audio->thread, NULL);
    atomic_store(&audio->thread_running, 0);
    if (audio->pcm)
        snd_pcm_prepare(audio->pcm);
    return 0;
}
