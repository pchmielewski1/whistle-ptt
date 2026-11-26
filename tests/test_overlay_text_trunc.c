/*
 * Truncation helper for 320×170 cloud: 2 lines × 36 columns.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* Declared in overlay_wayland.c (truncation helper). */
size_t wptt_overlay_trunc_utf8(char *dst, size_t dst_cap, const char *src);

#define WPTT_OVERLAY_MAX_LINES 2
#define WPTT_OVERLAY_MAX_COLS  36

static int count_lines(const char *s)
{
    int lines = 1;
    if (!s || !*s)
        return 0;
    for (; *s; s++) {
        if (*s == '\n')
            lines++;
    }
    return lines;
}

static int max_line_cols(const char *s)
{
    int max = 0, col = 0;
    if (!s)
        return 0;
    for (; *s; s++) {
        if (*s == '\n') {
            if (col > max)
                max = col;
            col = 0;
        } else {
            col++;
        }
    }
    if (col > max)
        max = col;
    return max;
}

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        exit(1);
    }
}

static void test_overlay_text_trunc_fits_screen(void)
{
    char buf[256];
    char long_text[200];
    size_t n;
    int i;

    for (i = 0; i < 120; i++)
        long_text[i] = (char)('A' + (i % 26));
    long_text[120] = '\0';

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), long_text);
    expect(n > 0, "trunc returns non-zero for long input");
    expect(n < sizeof(buf), "NUL room");
    expect(buf[n] == '\0' || buf[strlen(buf)] == '\0', "NUL-terminated");
    expect(count_lines(buf) <= WPTT_OVERLAY_MAX_LINES, "at most 2 lines");
    expect(max_line_cols(buf) <= WPTT_OVERLAY_MAX_COLS, "each line <= 36 cols");
    expect((int)strlen(buf) <= WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS +
                                    (WPTT_OVERLAY_MAX_LINES - 1),
           "fits 2x36 plus newlines");

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), "hi");
    expect(n == 2, "short text unchanged length");
    expect(strcmp(buf, "hi") == 0, "short text unchanged");

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), "");
    expect(n == 0, "empty → empty");
    expect(buf[0] == '\0', "empty NUL");

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), NULL);
    expect(n == 0, "NULL → empty");
}

int main(void)
{
    test_overlay_text_trunc_fits_screen();
    printf("ok\n");
    return 0;
}
