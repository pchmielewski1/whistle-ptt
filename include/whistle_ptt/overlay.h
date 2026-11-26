#ifndef WHISTLE_PTT_OVERLAY_H
#define WHISTLE_PTT_OVERLAY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wptt_overlay wptt_overlay;

int wptt_overlay_create(wptt_overlay **out);
void wptt_overlay_destroy(wptt_overlay *ov);

int wptt_overlay_show(wptt_overlay *ov);
int wptt_overlay_set_text(wptt_overlay *ov, const char *utf8);
int wptt_overlay_hide(wptt_overlay *ov);

#ifdef __cplusplus
}
#endif

#endif /* WHISTLE_PTT_OVERLAY_H */
