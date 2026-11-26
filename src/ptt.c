/*
 * PTT state machine: Ctrl+M hold → capture+STT+overlay; release → paste if text.
 */
#include "whistle_ptt/ptt.h"

#include <stdlib.h>
#include <string.h>

typedef enum {
    WPTT_PTT_STATE_IDLE = 0,
    WPTT_PTT_STATE_ACTIVE
} wptt_ptt_state;

struct wptt_ptt {
    wptt_ptt_deps deps;
    wptt_ptt_state state;
};

int wptt_ptt_create(wptt_ptt **out, const wptt_ptt_deps *deps)
{
    wptt_ptt *p;

    if (!out || !deps)
        return -1;
    p = (wptt_ptt *)calloc(1, sizeof(*p));
    if (!p)
        return -1;
    p->deps = *deps;
    p->state = WPTT_PTT_STATE_IDLE;
    *out = p;
    return 0;
}

void wptt_ptt_destroy(wptt_ptt *ptt)
{
    free(ptt);
}

static int paste_if_nonempty(wptt_paste *paste, const char *text)
{
    if (!paste)
        return 0;
    if (!text || text[0] == '\0')
        return 0;
    return wptt_paste_append(paste, text);
}

int wptt_ptt_on_event(wptt_ptt *ptt, wptt_event ev, const wptt_text_view *view)
{
    if (!ptt)
        return -1;

    switch (ev) {
    case WPTT_PTT_DOWN:
        if (ptt->state == WPTT_PTT_STATE_ACTIVE)
            return 0;
        if (ptt->deps.audio && wptt_audio_start(ptt->deps.audio) != 0)
            return -1;
        if (ptt->deps.stt && wptt_stt_start_utterance(ptt->deps.stt) != 0)
            return -1;
        if (ptt->deps.overlay && wptt_overlay_show(ptt->deps.overlay) != 0)
            return -1;
        ptt->state = WPTT_PTT_STATE_ACTIVE;
        return 0;

    case WPTT_PARTIAL_TEXT:
        if (ptt->state != WPTT_PTT_STATE_ACTIVE)
            return 0;
        if (ptt->deps.overlay && view && view->text)
            return wptt_overlay_set_text(ptt->deps.overlay, view->text);
        return 0;

    case WPTT_PTT_UP: {
        char *final_text = NULL;
        int rc = 0;

        if (ptt->state != WPTT_PTT_STATE_ACTIVE)
            return 0;

        if (ptt->deps.audio)
            (void)wptt_audio_stop(ptt->deps.audio);

        if (ptt->deps.stt) {
            if (wptt_stt_end_utterance(ptt->deps.stt, &final_text) != 0)
                rc = -1;
        }

        if (ptt->deps.overlay)
            (void)wptt_overlay_hide(ptt->deps.overlay);

        if (rc == 0)
            rc = paste_if_nonempty(ptt->deps.paste, final_text);

        free(final_text);
        ptt->state = WPTT_PTT_STATE_IDLE;
        return rc;
    }

    case WPTT_FINAL_TEXT: {
        const char *t = (view && view->text) ? view->text : NULL;
        return paste_if_nonempty(ptt->deps.paste, t);
    }

    case WPTT_FATAL:
        if (ptt->state == WPTT_PTT_STATE_ACTIVE) {
            if (ptt->deps.audio)
                (void)wptt_audio_stop(ptt->deps.audio);
            if (ptt->deps.overlay)
                (void)wptt_overlay_hide(ptt->deps.overlay);
            ptt->state = WPTT_PTT_STATE_IDLE;
        }
        return -1;

    default:
        return -1;
    }
}
