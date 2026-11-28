#ifndef WHISTLE_PTT_OVERLAY_TEXT_H
#define WHISTLE_PTT_OVERLAY_TEXT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

size_t wptt_overlay_trunc_utf8(char *dst, size_t dst_cap, const char *src);

/*
 * Fold UTF-8 (Polish diacritics etc.) to ASCII for the tiny fb font and
 * Cardputer key inject (no Unicode compose). ą→a, ł→l, …
 */
size_t wptt_utf8_fold_ascii(char *dst, size_t dst_cap, const char *src);

#ifdef __cplusplus
}
#endif

#endif
