#ifndef WHISTLE_PTT_AUDIO_H
#define WHISTLE_PTT_AUDIO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wptt_audio wptt_audio;

/* Called with ~1 s of float32 mono @ 16 kHz. */
typedef void (*wptt_audio_chunk_cb)(const float *samples, size_t n, void *user);

int wptt_audio_open(wptt_audio **out, wptt_audio_chunk_cb cb, void *user);
void wptt_audio_close(wptt_audio *audio);

int wptt_audio_start(wptt_audio *audio);
int wptt_audio_stop(wptt_audio *audio);

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_AUDIO_H */
