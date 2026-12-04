#ifndef WHISTLE_PTT_STT_H
#define WHISTLE_PTT_STT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wptt_stt wptt_stt;

/* UTF-8 partial copy cap for wptt_stt_last_partial (and internal STT buffers). */
#define WPTT_STT_PARTIAL_CAP 4096

/* Loads Whistle model; kept resident until destroy. Returns 0 on success. */
int wptt_stt_create(wptt_stt **out);
void wptt_stt_destroy(wptt_stt *stt);

int wptt_stt_start_utterance(wptt_stt *stt);
int wptt_stt_feed_pcm_f32(wptt_stt *stt, const float *samples, size_t n);

/*
 * Copy last partial transcript from the most recent feed into buf (UTF-8,
 * NUL-terminated). Empty string if none yet. Returns 0 on success, -1 on error.
 */
int wptt_stt_last_partial(const wptt_stt *stt, char *buf, size_t cap);

/*
 * Finalize stream. On success sets *text_out to heap UTF-8 (caller frees)
 * or NULL / empty string for silence. Returns 0 on success.
 */
int wptt_stt_end_utterance(wptt_stt *stt, char **text_out);

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_STT_H */
