#ifndef WHISTLE_PTT_EVENT_H
#define WHISTLE_PTT_EVENT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum wptt_event {
    WPTT_PTT_DOWN = 0,
    WPTT_PTT_UP,
    WPTT_PARTIAL_TEXT,
    WPTT_FINAL_TEXT,
    WPTT_FATAL
} wptt_event;

typedef struct wptt_text_view {
    const char *text;
    int is_pending;
} wptt_text_view;

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_EVENT_H */
