#include "whistle_ptt/ptt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Minimal fake paste for unit tests. */
struct wptt_paste {
    int call_count;
    char *last;
};

int wptt_paste_create(wptt_paste **out)
{
    wptt_paste *p = calloc(1, sizeof(*p));
    if (!p)
        return -1;
    *out = p;
    return 0;
}

void wptt_paste_destroy(wptt_paste *paste)
{
    if (!paste)
        return;
    free(paste->last);
    free(paste);
}

int wptt_paste_append(wptt_paste *paste, const char *utf8)
{
    if (!paste)
        return -1;
    if (!utf8 || utf8[0] == '\0')
        return 0;
    free(paste->last);
    paste->last = strdup(utf8);
    paste->call_count++;
    return 0;
}

static int test_ptt_idle_ignores_empty_final(void)
{
    wptt_paste *paste = NULL;
    wptt_ptt *ptt = NULL;
    wptt_ptt_deps deps;
    wptt_text_view view;
    int rc;

    if (wptt_paste_create(&paste) != 0)
        return 1;

    memset(&deps, 0, sizeof(deps));
    deps.paste = paste;
    if (wptt_ptt_create(&ptt, &deps) != 0) {
        wptt_paste_destroy(paste);
        return 1;
    }

    view.text = "";
    view.is_pending = 0;
    rc = wptt_ptt_on_event(ptt, WPTT_FINAL_TEXT, &view);
    if (rc != 0 || paste->call_count != 0) {
        fprintf(stderr, "FAIL test_ptt_idle_ignores_empty_final: rc=%d calls=%d\n",
                rc, paste->call_count);
        wptt_ptt_destroy(ptt);
        wptt_paste_destroy(paste);
        return 1;
    }

    view.text = NULL;
    rc = wptt_ptt_on_event(ptt, WPTT_FINAL_TEXT, &view);
    if (rc != 0 || paste->call_count != 0) {
        fprintf(stderr, "FAIL test_ptt_idle_ignores_empty_final (NULL): rc=%d calls=%d\n",
                rc, paste->call_count);
        wptt_ptt_destroy(ptt);
        wptt_paste_destroy(paste);
        return 1;
    }

    printf("PASS test_ptt_idle_ignores_empty_final\n");
    wptt_ptt_destroy(ptt);
    wptt_paste_destroy(paste);
    return 0;
}

int main(void)
{
    return test_ptt_idle_ignores_empty_final();
}
