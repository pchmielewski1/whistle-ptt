/*
 * Task 0 stub: enough of wptt_ptt for test_ptt_state to link.
 * Task 3 replaces this with the real state machine (src/ptt.c).
 */
#include "whistle_ptt/ptt.h"

#include <stdlib.h>
#include <string.h>

struct wptt_ptt {
    wptt_ptt_deps deps;
};

int wptt_ptt_create(wptt_ptt **out, const wptt_ptt_deps *deps)
{
    wptt_ptt *p;

    if (!out || !deps)
        return -1;
    p = calloc(1, sizeof(*p));
    if (!p)
        return -1;
    p->deps = *deps;
    *out = p;
    return 0;
}

void wptt_ptt_destroy(wptt_ptt *ptt)
{
    free(ptt);
}

int wptt_ptt_on_event(wptt_ptt *ptt, wptt_event ev, const wptt_text_view *view)
{
    if (!ptt)
        return -1;

    if (ev == WPTT_FINAL_TEXT) {
        const char *t = (view && view->text) ? view->text : NULL;
        if (t && t[0] != '\0' && ptt->deps.paste)
            return wptt_paste_append(ptt->deps.paste, t);
        return 0;
    }
    return 0;
}
