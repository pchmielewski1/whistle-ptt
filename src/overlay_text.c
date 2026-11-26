/*
 * Truncation helper for 320×170 cloud: 2 lines × 36 columns.
 */
#include <stddef.h>
#include <string.h>

#define WPTT_OVERLAY_MAX_LINES 2
#define WPTT_OVERLAY_MAX_COLS  36
/* Kept in sync with overlay_wayland.c text[] capacity (bytes, not columns). */
#define WPTT_OVERLAY_TEXT_BYTES \
    (WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS * 4 + \
     (WPTT_OVERLAY_MAX_LINES - 1) + 1)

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
