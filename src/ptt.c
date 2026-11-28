/*
 * PTT state machine: Ctrl+M hold → capture+STT+overlay; release → paste if text.
 * Paste happens only on PTT_UP (FINAL_TEXT never appends — avoids double-paste).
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

int wptt_ptt_is_active(const wptt_ptt *ptt)
{
    return ptt && ptt->state == WPTT_PTT_STATE_ACTIVE;
}

static int paste_if_nonempty(wptt_paste *paste, const char *text)
{
    if (!paste)
        return 0;
    if (!text || text[0] == '\0')
        return 0;
    return wptt_paste_append(paste, text);
}

/* Best-effort undo after a partial PTT_DOWN so capture is never left running. */
static void rollback_down(wptt_ptt *ptt, int audio_started, int stt_started,
                          int overlay_shown)
{
    char *discard = NULL;

    if (audio_started && ptt->deps.audio)
        (void)wptt_audio_stop(ptt->deps.audio);
    if (stt_started && ptt->deps.stt)
        (void)wptt_stt_end_utterance(ptt->deps.stt, &discard);
    free(discard);
    if (overlay_shown && ptt->deps.overlay)
        (void)wptt_overlay_hide(ptt->deps.overlay);
    ptt->state = WPTT_PTT_STATE_IDLE;
}

int wptt_ptt_on_event(wptt_ptt *ptt, wptt_event ev, const wptt_text_view *view)
{
    if (!ptt)
        return -1;

    switch (ev) {
    case WPTT_PTT_DOWN: {
        int audio_started = 0;
        int stt_started = 0;
        int overlay_shown = 0;

        if (ptt->state == WPTT_PTT_STATE_ACTIVE)
            return 0;

        /* STT ready + ACTIVE before mic — else first ~1 s chunk is drained
         * while idle and dropped (cuts utterance start → weird words). */
        if (ptt->deps.stt) {
            if (wptt_stt_start_utterance(ptt->deps.stt) != 0)
                return -1;
            stt_started = 1;
        }
        ptt->state = WPTT_PTT_STATE_ACTIVE;
        if (ptt->deps.audio) {
            if (wptt_audio_start(ptt->deps.audio) != 0) {
                rollback_down(ptt, 0, stt_started, 0);
                return -1;
            }
            audio_started = 1;
        }
        if (ptt->deps.overlay) {
            if (wptt_overlay_show(ptt->deps.overlay) != 0) {
                rollback_down(ptt, audio_started, stt_started, 0);
                return -1;
            }
            overlay_shown = 1;
        }
        (void)overlay_shown;
        return 0;
    }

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

    case WPTT_FINAL_TEXT:
        /*
         * Paste is UP-only. FINAL may refresh overlay while active; never
         * appends (prevents Task 7 double-paste if both UP and FINAL fire).
         */
        if (ptt->state == WPTT_PTT_STATE_ACTIVE && ptt->deps.overlay && view &&
            view->text)
            (void)wptt_overlay_set_text(ptt->deps.overlay, view->text);
        return 0;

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
