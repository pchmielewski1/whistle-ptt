/*
 * Paste: empty/NULL → noop; never plans KEY_ENTER / Return.
 */
#include "whistle_ptt/paste.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Testable planner: fill keysyms for utf8; never includes Return/KP_Enter/Linefeed.
 * Returns 0 on success, -1 on error. *out_n = number written.
 * XK_Return=0xff0d, XK_KP_Enter=0xff8d, XK_Linefeed=0xff0a (X11 keysym.h).
 */
int wptt_paste_plan_keysyms(const char *utf8, unsigned long *out, int cap,
                            int *out_n);

#define XK_Return_TEST   0xff0dUL
#define XK_KP_Enter_TEST 0xff8dUL
#define XK_Linefeed_TEST 0xff0aUL

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        exit(1);
    }
}

static void test_paste_empty_noop(void)
{
    wptt_paste *p = NULL;
    expect(wptt_paste_create(&p) == 0, "create");
    expect(p != NULL, "paste non-NULL");
    expect(wptt_paste_append(p, NULL) == 0, "NULL → 0");
    expect(wptt_paste_append(p, "") == 0, "empty → 0");
    wptt_paste_destroy(p);
}

static void test_paste_rejects_enter_control(void)
{
    unsigned long syms[64];
    int n = -1;
    int i;
    const char *samples[] = {
        "hello",
        "hello\nworld",
        "\n",
        "\r\n",
        "line1\nline2\n",
        NULL,
    };
    int s;

    for (s = 0; samples[s]; s++) {
        n = -1;
        expect(wptt_paste_plan_keysyms(samples[s], syms, 64, &n) == 0,
               "plan succeeds");
        expect(n >= 0, "out_n set");
        for (i = 0; i < n; i++) {
            expect(syms[i] != XK_Return_TEST, "no XK_Return");
            expect(syms[i] != XK_KP_Enter_TEST, "no XK_KP_Enter");
            expect(syms[i] != XK_Linefeed_TEST, "no XK_Linefeed");
        }
    }

    /* Empty/NULL planning yields zero keysyms. */
    expect(wptt_paste_plan_keysyms(NULL, syms, 64, &n) == 0, "plan NULL");
    expect(n == 0, "NULL → 0 keysyms");
    expect(wptt_paste_plan_keysyms("", syms, 64, &n) == 0, "plan empty");
    expect(n == 0, "empty → 0 keysyms");
}

int main(void)
{
    test_paste_empty_noop();
    test_paste_rejects_enter_control();
    printf("ok\n");
    return 0;
}
