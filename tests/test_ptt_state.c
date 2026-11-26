#include "whistle_ptt/ptt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- fakes (test links ptt.c only; not whistle_ptt_core) --- */

struct wptt_paste {
    int call_count;
    char *last;
    char *all; /* concatenated appends for second-session check */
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
    free(paste->all);
    free(paste);
}

int wptt_paste_append(wptt_paste *paste, const char *utf8)
{
    size_t old_len;
    size_t add_len;
    char *nbuf;

    if (!paste)
        return -1;
    if (!utf8 || utf8[0] == '\0')
        return 0;
    free(paste->last);
    paste->last = strdup(utf8);
    paste->call_count++;

    old_len = paste->all ? strlen(paste->all) : 0;
    add_len = strlen(utf8);
    nbuf = realloc(paste->all, old_len + add_len + 1);
    if (!nbuf)
        return -1;
    memcpy(nbuf + old_len, utf8, add_len + 1);
    paste->all = nbuf;
    return 0;
}

struct wptt_overlay {
    int show_count;
    int hide_count;
    int set_text_count;
    char *text;
};

int wptt_overlay_create(wptt_overlay **out)
{
    wptt_overlay *o = calloc(1, sizeof(*o));
    if (!o)
        return -1;
    *out = o;
    return 0;
}

void wptt_overlay_destroy(wptt_overlay *ov)
{
    if (!ov)
        return;
    free(ov->text);
    free(ov);
}

int wptt_overlay_show(wptt_overlay *ov)
{
    if (!ov)
        return -1;
    ov->show_count++;
    return 0;
}

int wptt_overlay_set_text(wptt_overlay *ov, const char *utf8)
{
    if (!ov)
        return -1;
    free(ov->text);
    ov->text = utf8 ? strdup(utf8) : NULL;
    ov->set_text_count++;
    return 0;
}

int wptt_overlay_hide(wptt_overlay *ov)
{
    if (!ov)
        return -1;
    ov->hide_count++;
    return 0;
}

struct wptt_audio {
    int start_count;
    int stop_count;
};

int wptt_audio_open(wptt_audio **out, wptt_audio_chunk_cb cb, void *user)
{
    wptt_audio *a;
    (void)cb;
    (void)user;
    a = calloc(1, sizeof(*a));
    if (!a)
        return -1;
    *out = a;
    return 0;
}

void wptt_audio_close(wptt_audio *audio)
{
    free(audio);
}

int wptt_audio_start(wptt_audio *audio)
{
    if (!audio)
        return -1;
    audio->start_count++;
    return 0;
}

int wptt_audio_stop(wptt_audio *audio)
{
    if (!audio)
        return -1;
    audio->stop_count++;
    return 0;
}

struct wptt_stt {
    int start_count;
    int end_count;
    char *final_text; /* strdup'd; consumed once per end */
    char **queue;
    int queue_len;
    int queue_i;
};

int wptt_stt_create(wptt_stt **out)
{
    wptt_stt *s = calloc(1, sizeof(*s));
    if (!s)
        return -1;
    *out = s;
    return 0;
}

void wptt_stt_destroy(wptt_stt *stt)
{
    int i;
    if (!stt)
        return;
    free(stt->final_text);
    if (stt->queue) {
        for (i = 0; i < stt->queue_len; i++)
            free(stt->queue[i]);
        free(stt->queue);
    }
    free(stt);
}

int wptt_stt_start_utterance(wptt_stt *stt)
{
    if (!stt)
        return -1;
    stt->start_count++;
    return 0;
}

int wptt_stt_feed_pcm_f32(wptt_stt *stt, const float *samples, size_t n)
{
    (void)stt;
    (void)samples;
    (void)n;
    return 0;
}

int wptt_stt_end_utterance(wptt_stt *stt, char **text_out)
{
    if (!stt || !text_out)
        return -1;
    stt->end_count++;
    if (stt->queue && stt->queue_i < stt->queue_len) {
        const char *t = stt->queue[stt->queue_i++];
        *text_out = (t && t[0]) ? strdup(t) : NULL;
        return 0;
    }
    if (stt->final_text && stt->final_text[0]) {
        *text_out = strdup(stt->final_text);
        return 0;
    }
    *text_out = NULL;
    return 0;
}

static void stt_queue_finals(wptt_stt *stt, const char **texts, int n)
{
    int i;
    stt->queue = calloc((size_t)n, sizeof(char *));
    stt->queue_len = n;
    stt->queue_i = 0;
    for (i = 0; i < n; i++)
        stt->queue[i] = texts[i] ? strdup(texts[i]) : NULL;
}

/* --- tests --- */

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

static int test_ptt_release_pastes_nonempty(void)
{
    wptt_paste *paste = NULL;
    wptt_overlay *ov = NULL;
    wptt_audio *audio = NULL;
    wptt_stt *stt = NULL;
    wptt_ptt *ptt = NULL;
    wptt_ptt_deps deps;

    if (wptt_paste_create(&paste) != 0 || wptt_overlay_create(&ov) != 0 ||
        wptt_audio_open(&audio, NULL, NULL) != 0 || wptt_stt_create(&stt) != 0)
        return 1;

    stt->final_text = strdup("hello world");

    memset(&deps, 0, sizeof(deps));
    deps.paste = paste;
    deps.overlay = ov;
    deps.audio = audio;
    deps.stt = stt;

    if (wptt_ptt_create(&ptt, &deps) != 0)
        return 1;

    if (wptt_ptt_on_event(ptt, WPTT_PTT_DOWN, NULL) != 0) {
        fprintf(stderr, "FAIL test_ptt_release_pastes_nonempty: down\n");
        return 1;
    }
    if (audio->start_count != 1 || stt->start_count != 1 || ov->show_count != 1) {
        fprintf(stderr, "FAIL test_ptt_release_pastes_nonempty: down side effects "
                        "audio=%d stt=%d show=%d\n",
                audio->start_count, stt->start_count, ov->show_count);
        return 1;
    }

    if (wptt_ptt_on_event(ptt, WPTT_PTT_UP, NULL) != 0) {
        fprintf(stderr, "FAIL test_ptt_release_pastes_nonempty: up\n");
        return 1;
    }
    if (audio->stop_count != 1 || stt->end_count != 1 || ov->hide_count != 1) {
        fprintf(stderr, "FAIL test_ptt_release_pastes_nonempty: up side effects\n");
        return 1;
    }
    if (paste->call_count != 1 || !paste->last ||
        strcmp(paste->last, "hello world") != 0) {
        fprintf(stderr, "FAIL test_ptt_release_pastes_nonempty: paste calls=%d last=%s\n",
                paste->call_count, paste->last ? paste->last : "(null)");
        return 1;
    }

    /* FINAL after UP must not double-append (paste is UP-only). */
    {
        wptt_text_view view;
        view.text = "hello world";
        view.is_pending = 0;
        if (wptt_ptt_on_event(ptt, WPTT_FINAL_TEXT, &view) != 0 ||
            paste->call_count != 1) {
            fprintf(stderr,
                    "FAIL test_ptt_release_pastes_nonempty: FINAL double-paste "
                    "calls=%d\n",
                    paste->call_count);
            return 1;
        }
    }

    printf("PASS test_ptt_release_pastes_nonempty\n");
    wptt_ptt_destroy(ptt);
    wptt_stt_destroy(stt);
    wptt_audio_close(audio);
    wptt_overlay_destroy(ov);
    wptt_paste_destroy(paste);
    return 0;
}

static int test_ptt_second_session_appends(void)
{
    wptt_paste *paste = NULL;
    wptt_overlay *ov = NULL;
    wptt_audio *audio = NULL;
    wptt_stt *stt = NULL;
    wptt_ptt *ptt = NULL;
    wptt_ptt_deps deps;
    const char *finals[] = {"one", "two"};

    if (wptt_paste_create(&paste) != 0 || wptt_overlay_create(&ov) != 0 ||
        wptt_audio_open(&audio, NULL, NULL) != 0 || wptt_stt_create(&stt) != 0)
        return 1;

    stt_queue_finals(stt, finals, 2);

    memset(&deps, 0, sizeof(deps));
    deps.paste = paste;
    deps.overlay = ov;
    deps.audio = audio;
    deps.stt = stt;

    if (wptt_ptt_create(&ptt, &deps) != 0)
        return 1;

    if (wptt_ptt_on_event(ptt, WPTT_PTT_DOWN, NULL) != 0 ||
        wptt_ptt_on_event(ptt, WPTT_PTT_UP, NULL) != 0 ||
        wptt_ptt_on_event(ptt, WPTT_PTT_DOWN, NULL) != 0 ||
        wptt_ptt_on_event(ptt, WPTT_PTT_UP, NULL) != 0) {
        fprintf(stderr, "FAIL test_ptt_second_session_appends: events\n");
        return 1;
    }

    if (paste->call_count != 2) {
        fprintf(stderr, "FAIL test_ptt_second_session_appends: calls=%d\n",
                paste->call_count);
        return 1;
    }
    if (!paste->all || strcmp(paste->all, "onetwo") != 0) {
        fprintf(stderr, "FAIL test_ptt_second_session_appends: all=%s\n",
                paste->all ? paste->all : "(null)");
        return 1;
    }
    if (strcmp(paste->last, "two") != 0) {
        fprintf(stderr, "FAIL test_ptt_second_session_appends: last=%s\n",
                paste->last ? paste->last : "(null)");
        return 1;
    }

    printf("PASS test_ptt_second_session_appends\n");
    wptt_ptt_destroy(ptt);
    wptt_stt_destroy(stt);
    wptt_audio_close(audio);
    wptt_overlay_destroy(ov);
    wptt_paste_destroy(paste);
    return 0;
}

/*
 * Regression for main.c: after UP, is_active==0 so leftover PCM must not be
 * fed (would fail STT and spuriously WPTT_FATAL). main clears the queue on UP
 * and skips feed when !wptt_ptt_is_active.
 */
static int test_ptt_is_active_tracks_hold(void)
{
    wptt_paste *paste = NULL;
    wptt_overlay *ov = NULL;
    wptt_audio *audio = NULL;
    wptt_stt *stt = NULL;
    wptt_ptt *ptt = NULL;
    wptt_ptt_deps deps;

    if (wptt_paste_create(&paste) != 0 || wptt_overlay_create(&ov) != 0 ||
        wptt_audio_open(&audio, NULL, NULL) != 0 || wptt_stt_create(&stt) != 0)
        return 1;

    stt->final_text = strdup("");

    memset(&deps, 0, sizeof(deps));
    deps.paste = paste;
    deps.overlay = ov;
    deps.audio = audio;
    deps.stt = stt;

    if (wptt_ptt_create(&ptt, &deps) != 0)
        return 1;

    if (wptt_ptt_is_active(ptt) != 0 || wptt_ptt_is_active(NULL) != 0) {
        fprintf(stderr, "FAIL test_ptt_is_active_tracks_hold: idle should be 0\n");
        return 1;
    }
    if (wptt_ptt_on_event(ptt, WPTT_PTT_DOWN, NULL) != 0 ||
        wptt_ptt_is_active(ptt) != 1) {
        fprintf(stderr, "FAIL test_ptt_is_active_tracks_hold: after DOWN\n");
        return 1;
    }
    if (wptt_ptt_on_event(ptt, WPTT_PTT_UP, NULL) != 0 ||
        wptt_ptt_is_active(ptt) != 0) {
        fprintf(stderr, "FAIL test_ptt_is_active_tracks_hold: after UP\n");
        return 1;
    }

    printf("PASS test_ptt_is_active_tracks_hold\n");
    wptt_ptt_destroy(ptt);
    wptt_stt_destroy(stt);
    wptt_audio_close(audio);
    wptt_overlay_destroy(ov);
    wptt_paste_destroy(paste);
    return 0;
}

int main(void)
{
    if (test_ptt_idle_ignores_empty_final() != 0)
        return 1;
    if (test_ptt_release_pastes_nonempty() != 0)
        return 1;
    if (test_ptt_second_session_appends() != 0)
        return 1;
    if (test_ptt_is_active_tracks_hold() != 0)
        return 1;
    return 0;
}
