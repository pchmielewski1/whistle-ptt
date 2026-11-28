#include "whistle_ptt/audio.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Helpers exported by audio_alsa.c for unit tests. */
enum {
    WPTT_AUDIO_RATE_HZ = 16000,
    WPTT_AUDIO_CHANNELS = 1,
    WPTT_AUDIO_CHUNK_SAMPLES = 16000 /* ~1.0 s @ 16 kHz (Cactus default) */
};

void wptt_audio_s16le_mono_to_f32(const int16_t *in, size_t n, float *out);
int wptt_audio_format_is_16k_mono_f32(int rate_hz, int channels, int sample_bytes);

static int test_audio_format_is_16k_mono_f32(void)
{
    int16_t s16[4] = {0, 16384, -16384, -32768};
    float f32[4];
    size_t i;

    if (!wptt_audio_format_is_16k_mono_f32(WPTT_AUDIO_RATE_HZ, WPTT_AUDIO_CHANNELS, 4)) {
        fprintf(stderr, "FAIL: expected 16k mono f32 accepted\n");
        return 1;
    }
    if (wptt_audio_format_is_16k_mono_f32(48000, 1, 4) ||
        wptt_audio_format_is_16k_mono_f32(16000, 2, 4) ||
        wptt_audio_format_is_16k_mono_f32(16000, 1, 2)) {
        fprintf(stderr, "FAIL: rejected formats should fail check\n");
        return 1;
    }

    if (WPTT_AUDIO_CHUNK_SAMPLES != 16000) {
        fprintf(stderr, "FAIL: chunk samples want 16000 got %d\n",
                WPTT_AUDIO_CHUNK_SAMPLES);
        return 1;
    }

    wptt_audio_s16le_mono_to_f32(s16, 4, f32);
    if (f32[0] != 0.0f) {
        fprintf(stderr, "FAIL: zero sample\n");
        return 1;
    }
    if (f32[1] < 0.49f || f32[1] > 0.51f) {
        fprintf(stderr, "FAIL: +0.5 scale got %f\n", (double)f32[1]);
        return 1;
    }
    if (f32[2] > -0.49f || f32[2] < -0.51f) {
        fprintf(stderr, "FAIL: -0.5 scale got %f\n", (double)f32[2]);
        return 1;
    }
    /* -32768 / 32768.0f == -1.0f */
    if (f32[3] != -1.0f) {
        fprintf(stderr, "FAIL: full-scale negative got %f\n", (double)f32[3]);
        return 1;
    }

    for (i = 0; i < 4; i++) {
        if (f32[i] < -1.0f || f32[i] > 1.0f) {
            fprintf(stderr, "FAIL: sample %zu out of [-1,1]\n", i);
            return 1;
        }
    }

    printf("PASS test_audio_format_is_16k_mono_f32\n");
    return 0;
}

int main(void)
{
    return test_audio_format_is_16k_mono_f32();
}
