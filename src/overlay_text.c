/*
 * Truncation helper for 320×170 cloud: 3 lines × 50 columns.
 */
#include "whistle_ptt/overlay_text.h"

#include <stddef.h>
#include <string.h>

#define WPTT_OVERLAY_MAX_LINES 6
#define WPTT_OVERLAY_MAX_COLS  52
/* Kept in sync with overlay text[] capacity (bytes, not columns). */
#define WPTT_OVERLAY_TEXT_BYTES \
    (WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS * 4 + \
     (WPTT_OVERLAY_MAX_LINES - 1) + 1)

static int fold_codepoint(unsigned int cp, char *out)
{
    switch (cp) {
    case 0x0105: case 0x0104: /* ą Ą */
        *out = (cp == 0x0104) ? 'A' : 'a';
        return 1;
    case 0x0107: case 0x0106: /* ć Ć */
        *out = (cp == 0x0106) ? 'C' : 'c';
        return 1;
    case 0x0119: case 0x0118: /* ę Ę */
        *out = (cp == 0x0118) ? 'E' : 'e';
        return 1;
    case 0x0142: case 0x0141: /* ł Ł */
        *out = (cp == 0x0141) ? 'L' : 'l';
        return 1;
    case 0x0144: case 0x0143: /* ń Ń */
        *out = (cp == 0x0143) ? 'N' : 'n';
        return 1;
    case 0x00F3: case 0x00D3: /* ó Ó */
        *out = (cp == 0x00D3) ? 'O' : 'o';
        return 1;
    case 0x015B: case 0x015A: /* ś Ś */
        *out = (cp == 0x015A) ? 'S' : 's';
        return 1;
    case 0x017A: case 0x0179: /* ź Ź */
        *out = (cp == 0x0179) ? 'Z' : 'z';
        return 1;
    case 0x017C: case 0x017B: /* ż Ż */
        *out = (cp == 0x017B) ? 'Z' : 'z';
        return 1;
    default:
        if (cp >= 32 && cp < 127) {
            *out = (char)cp;
            return 1;
        }
        return 0; /* drop unsupported */
    }
}

size_t wptt_utf8_fold_ascii(char *dst, size_t dst_cap, const char *src)
{
    size_t out = 0;
    const unsigned char *p;

    if (!dst || dst_cap == 0)
        return 0;
    dst[0] = '\0';
    if (!src)
        return 0;

    p = (const unsigned char *)src;
    while (*p && out + 1 < dst_cap) {
        unsigned int cp;
        char ch;
        size_t n = 1;

        if ((*p & 0x80) == 0) {
            cp = *p;
            n = 1;
        } else if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
            cp = ((*p & 0x1F) << 6) | (p[1] & 0x3F);
            n = 2;
        } else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
                   (p[2] & 0xC0) == 0x80) {
            cp = ((*p & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            n = 3;
        } else {
            p++;
            continue;
        }
        p += n;
        if (cp == '\n' || cp == '\r')
            continue;
        if (fold_codepoint(cp, &ch)) {
            dst[out++] = ch;
            dst[out] = '\0';
        }
    }
    return out;
}

size_t wptt_overlay_trunc_utf8(char *dst, size_t dst_cap, const char *src)
{
    size_t out = 0;
    int line = 0;
    int col = 0;

    if (!dst || dst_cap == 0)
        return 0;
    dst[0] = '\0';
    if (!src || !src[0])
        return 0;

    while (*src && out + 1 < dst_cap && line < WPTT_OVERLAY_MAX_LINES) {
        unsigned char c = (unsigned char)*src;
        size_t cp_len = 1;

        if (c == '\n' || c == '\r') {
            if (line + 1 >= WPTT_OVERLAY_MAX_LINES)
                break;
            dst[out++] = '\n';
            dst[out] = '\0';
            line++;
            col = 0;
            src++;
            if (c == '\r' && *src == '\n')
                src++;
            continue;
        }

        if ((c & 0x80) == 0) {
            cp_len = 1;
        } else if ((c & 0xE0) == 0xC0 && (src[1] & 0xC0) == 0x80) {
            cp_len = 2;
        } else if ((c & 0xF0) == 0xE0 && (src[1] & 0xC0) == 0x80 &&
                   (src[2] & 0xC0) == 0x80) {
            cp_len = 3;
        } else if ((c & 0xF8) == 0xF0 && (src[1] & 0xC0) == 0x80 &&
                   (src[2] & 0xC0) == 0x80 && (src[3] & 0xC0) == 0x80) {
            cp_len = 4;
        }

        if (col >= WPTT_OVERLAY_MAX_COLS) {
            if (line + 1 >= WPTT_OVERLAY_MAX_LINES)
                break;
            if (out + 1 >= dst_cap)
                break;
            dst[out++] = '\n';
            dst[out] = '\0';
            line++;
            col = 0;
            continue;
        }

        if (out + cp_len >= dst_cap)
            break;
        memcpy(dst + out, src, cp_len);
        out += cp_len;
        dst[out] = '\0';
        src += cp_len;
        col++;
    }

    return out;
}
