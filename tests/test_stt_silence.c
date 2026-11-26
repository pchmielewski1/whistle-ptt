#include "whistle_ptt/stt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WHISTLE_SILENCE_WAV
#define WHISTLE_SILENCE_WAV \
    "third_party/cactus/models/silence_1s.wav"
#endif

/* Always load tree weights — ignore any packaged WHISTLE_CACT bake-in. */
#ifndef WPTT_TEST_MODEL
#define WPTT_TEST_MODEL "third_party/cactus/models/whistle.cact"
#endif

/* Minimal PCM16 LE mono WAV → float32 loader (Whistle silence fixture). */
static int load_wav_f32(const char *path, float **out_pcm, size_t *out_n)
{
    FILE *f;
    unsigned char hdr[44];
    unsigned int data_bytes;
    size_t n_samples;
    short *pcm16;
    float *pcm;
    size_t i;

    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fread(hdr, 1, 44, f) != 44) {
        fclose(f);
        return -1;
    }
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(f);
        return -1;
    }
    data_bytes = (unsigned int)hdr[40] | ((unsigned int)hdr[41] << 8) |
                 ((unsigned int)hdr[42] << 16) | ((unsigned int)hdr[43] << 24);
    n_samples = data_bytes / 2u;
    pcm16 = (short *)malloc(data_bytes);
    if (!pcm16) {
        fclose(f);
        return -1;
    }
    if (fread(pcm16, 1, data_bytes, f) != data_bytes) {
        free(pcm16);
        fclose(f);
        return -1;
    }
    fclose(f);

    pcm = (float *)malloc(n_samples * sizeof(float));
    if (!pcm) {
        free(pcm16);
        return -1;
    }
    for (i = 0; i < n_samples; i++)
        pcm[i] = (float)pcm16[i] / 32768.0f;
    free(pcm16);
    *out_pcm = pcm;
    *out_n = n_samples;
    return 0;
}

static int test_stt_silence_yields_empty(void)
{
    wptt_stt *stt = NULL;
    float *pcm = NULL;
    size_t n = 0;
    char *text = (char *)0x1; /* poison */
    int rc;

    if (load_wav_f32(WHISTLE_SILENCE_WAV, &pcm, &n) != 0) {
        fprintf(stderr, "FAIL test_stt_silence_yields_empty: cannot load %s\n",
                WHISTLE_SILENCE_WAV);
        return 1;
    }

    if (setenv("WPTT_MODEL", WPTT_TEST_MODEL, 1) != 0) {
        fprintf(stderr, "FAIL test_stt_silence_yields_empty: setenv WPTT_MODEL\n");
        free(pcm);
        return 1;
    }

    if (wptt_stt_create(&stt) != 0 || !stt) {
        fprintf(stderr, "FAIL test_stt_silence_yields_empty: create\n");
        free(pcm);
        return 1;
    }

    if (wptt_stt_start_utterance(stt) != 0) {
        fprintf(stderr, "FAIL test_stt_silence_yields_empty: start\n");
        wptt_stt_destroy(stt);
        free(pcm);
        return 1;
    }

    if (wptt_stt_feed_pcm_f32(stt, pcm, n) != 0) {
        fprintf(stderr, "FAIL test_stt_silence_yields_empty: feed\n");
        wptt_stt_destroy(stt);
        free(pcm);
        return 1;
    }

    rc = wptt_stt_end_utterance(stt, &text);
    if (rc != 0) {
        fprintf(stderr, "FAIL test_stt_silence_yields_empty: end rc=%d\n", rc);
        wptt_stt_destroy(stt);
        free(pcm);
        return 1;
    }

    if (text != NULL && text[0] != '\0') {
        fprintf(stderr,
                "FAIL test_stt_silence_yields_empty: expected empty/NULL got '%s'\n",
                text);
        free(text);
        wptt_stt_destroy(stt);
        free(pcm);
        return 1;
    }

    printf("PASS test_stt_silence_yields_empty\n");
    free(text);
    wptt_stt_destroy(stt);
    free(pcm);
    return 0;
}

int main(void)
{
    return test_stt_silence_yields_empty();
}
