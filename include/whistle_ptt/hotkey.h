#ifndef WHISTLE_PTT_HOTKEY_H
#define WHISTLE_PTT_HOTKEY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wptt_hotkey wptt_hotkey;

/* down=1 on Ctrl+M press, down=0 on release. Chord only — not M alone. */
typedef void (*wptt_hotkey_cb)(int down, void *user);

int wptt_hotkey_open(wptt_hotkey **out, wptt_hotkey_cb cb, void *user);
void wptt_hotkey_close(wptt_hotkey *hk);

int wptt_hotkey_start(wptt_hotkey *hk);
int wptt_hotkey_stop(wptt_hotkey *hk);

/* Non-blocking poll (for run loops without a dedicated thread). */
int wptt_hotkey_poll(wptt_hotkey *hk);

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_HOTKEY_H */
