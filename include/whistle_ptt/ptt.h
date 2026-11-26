#ifndef WHISTLE_PTT_PTT_H
#define WHISTLE_PTT_PTT_H

#include "whistle_ptt/audio.h"
#include "whistle_ptt/event.h"
#include "whistle_ptt/overlay.h"
#include "whistle_ptt/paste.h"
#include "whistle_ptt/stt.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wptt_ptt wptt_ptt;

typedef struct wptt_ptt_deps {
    wptt_stt *stt;
    wptt_audio *audio;
    wptt_overlay *overlay;
    wptt_paste *paste;
} wptt_ptt_deps;

int wptt_ptt_create(wptt_ptt **out, const wptt_ptt_deps *deps);
void wptt_ptt_destroy(wptt_ptt *ptt);

/* Drive the state machine. For WPTT_PARTIAL_TEXT / WPTT_FINAL_TEXT, pass view. */
int wptt_ptt_on_event(wptt_ptt *ptt, wptt_event ev, const wptt_text_view *view);

/* 1 while hold is ACTIVE (between successful DOWN and UP/FATAL), else 0. */
int wptt_ptt_is_active(const wptt_ptt *ptt);

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_PTT_H */
