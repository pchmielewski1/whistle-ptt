/*
 * Truncation helper for 320×170 cloud: 3 lines × 50 columns (UTF-8 code points).
 */
#include "whistle_ptt/overlay_text.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define WPTT_OVERLAY_MAX_LINES 6
#define WPTT_OVERLAY_MAX_COLS  52
#define WPTT_OVERLAY_TEXT_BYTES \
    (WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS * 4 + \
     (WPTT_OVERLAY_MAX_LINES - 1) + 1)

static int utf8_cp_len(const unsigned char *s)
{
    unsigned char c = *s;
    if ((c & 0x80) == 0)
        return 1;
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80)
        return 2;
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80)
        return 3;
    if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
        (s[3] & 0xC0) == 0x80)
        return 4;
    return 1;
}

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

/* Columns = UTF-8 code points per line (matches trunc helper). */
static int max_line_cols(const char *s)
{
    int max = 0, col = 0;
    const unsigned char *p;

    if (!s)
        return 0;
    p = (const unsigned char *)s;
    while (*p) {
        if (*p == '\n') {
            if (col > max)
                max = col;
            col = 0;
            p++;
        } else {
            p += utf8_cp_len(p);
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
    char buf[WPTT_OVERLAY_TEXT_BYTES];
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
    expect(count_lines(buf) <= WPTT_OVERLAY_MAX_LINES, "at most 6 lines");
    expect(max_line_cols(buf) <= WPTT_OVERLAY_MAX_COLS, "each line <= 52 cols");
    expect((int)strlen(buf) <= WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS +
                                    (WPTT_OVERLAY_MAX_LINES - 1),
           "ASCII fits 6x52 plus newlines");

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), "hi");
    expect(n == 2, "short text unchanged length");
    expect(strcmp(buf, "hi") == 0, "short text unchanged");

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), "");
    expect(n == 0, "empty → empty");
    expect(buf[0] == '\0', "empty NUL");

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), NULL);
    expect(n == 0, "NULL → empty");
}

/* Multi-byte UTF-8: Polish "ł" (U+0142, C5 82) must count as one column. */
static void test_overlay_text_trunc_multibyte(void)
{
    char buf[WPTT_OVERLAY_TEXT_BYTES];
    char long_mb[WPTT_OVERLAY_MAX_COLS * 2 * WPTT_OVERLAY_MAX_LINES + 64];
    size_t n;
    int i;
    char *p;

    /* 400 × "ł" → wrap/truncate to 6×52 code points. */
    p = long_mb;
    for (i = 0; i < 400; i++) {
        *p++ = (char)0xC5;
        *p++ = (char)0x82;
    }
    *p = '\0';

    n = wptt_overlay_trunc_utf8(buf, sizeof(buf), long_mb);
    expect(n > 0, "multibyte trunc non-zero");
    expect(n + 1 <= sizeof(buf), "multibyte fits WPTT_OVERLAY_TEXT_BYTES");
    expect(count_lines(buf) <= WPTT_OVERLAY_MAX_LINES, "multibyte ≤ 6 lines");
    expect(max_line_cols(buf) <= WPTT_OVERLAY_MAX_COLS,
           "multibyte each line ≤ 52 code points");
    expect(n == (size_t)(WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS * 2 +
                         (WPTT_OVERLAY_MAX_LINES - 1)),
           "400 ł → exactly 6×52 code points as 2-byte UTF-8 + newlines");

    /* 3-byte CJK ideograph 字 U+5B57 (E5 AD 97) */
    {
        char cjk[WPTT_OVERLAY_MAX_COLS * 3 * 4 + 4];
        p = cjk;
        for (i = 0; i < 200; i++) {
            *p++ = (char)0xE5;
            *p++ = (char)0xAD;
            *p++ = (char)0x97;
        }
        *p = '\0';
        n = wptt_overlay_trunc_utf8(buf, sizeof(buf), cjk);
        expect(count_lines(buf) <= WPTT_OVERLAY_MAX_LINES, "cjk ≤ 6 lines");
        expect(max_line_cols(buf) <= WPTT_OVERLAY_MAX_COLS, "cjk ≤ 52 cols");
        expect(n + 1 <= WPTT_OVERLAY_TEXT_BYTES, "cjk fits byte budget");
    }
}

static void test_utf8_fold_polish(void)
{
    char buf[64];
    size_t n;

    /* "Zażółć gęślą jaźń" → ASCII fold */
    n = wptt_utf8_fold_ascii(buf, sizeof(buf),
                             "Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 g"
                             "\xc4\x99\xc5\x9bl\xc4\x85 ja\xc5\xba\xc5\x84");
    expect(n > 0, "fold non-zero");
    expect(strcmp(buf, "Zazolc gesla jazn") == 0, "Polish folds to ASCII");

    n = wptt_utf8_fold_ascii(buf, sizeof(buf), "hello");
    expect(strcmp(buf, "hello") == 0, "ASCII unchanged");
}

int main(void)
{
    test_overlay_text_trunc_fits_screen();
    test_overlay_text_trunc_multibyte();
    test_utf8_fold_polish();
    printf("ok\n");
    return 0;
}
