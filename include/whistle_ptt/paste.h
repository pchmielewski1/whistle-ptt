#ifndef WHISTLE_PTT_PASTE_H
#define WHISTLE_PTT_PASTE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wptt_paste wptt_paste;

int wptt_paste_create(wptt_paste **out);
void wptt_paste_destroy(wptt_paste *paste);

/* Append UTF-8 at caret. NULL/empty → return 0, no injection. Never sends Enter. */
int wptt_paste_append(wptt_paste *paste, const char *utf8);

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_PASTE_H */
