/*
 * whistle-ptt daemon: Ctrl+M hold → mic + Whistle STT + live cloud;
 * release → hide cloud and append-paste (never Enter).
 *
 * Cactus STT calls stay on the main thread (load/start/feed/stop). Audio and
 * hotkey threads only queue PCM / edge events.
 */
#include "whistle_ptt/audio.h"
#include "whistle_ptt/hotkey.h"
#include "whistle_ptt/overlay.h"
#include "whistle_ptt/paste.h"
#include "whistle_ptt/ptt.h"
#include "whistle_ptt/stt.h"

#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
    WPTT_CHUNK_CAP = 16000,
    WPTT_CHUNK_Q = 64  /* ~60 s @ 1 s/chunk; ~4 MiB BSS — never stack */
};

typedef struct wptt_chunk_ring {
    float samples[WPTT_CHUNK_Q][WPTT_CHUNK_CAP];
    size_t n[WPTT_CHUNK_Q];
    int head, tail, count;
    unsigned dropped;
} wptt_chunk_ring;

typedef struct wptt_app {
    pthread_mutex_t mu;
    wptt_chunk_ring q;
    bool pending_down;
    bool pending_up;
    wptt_ptt *ptt;
    wptt_stt *stt;
    wptt_audio *audio;
} wptt_app;

/* file-scope BSS — NOT in main(); ring ~4 MiB embedded */
static wptt_app g_app = { .mu = PTHREAD_MUTEX_INITIALIZER };
static volatile sig_atomic_t g_stop;

static float s_pcm[WPTT_CHUNK_CAP];              /* main-thread scratch */
static char s_partial[WPTT_STT_PARTIAL_CAP];     /* main-thread scratch */

static void log_msg(const char *msg)
{
    fprintf(stderr, "whistle-ptt: %s\n", msg);
    fflush(stderr);
}

static void log_fmt(const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "whistle-ptt: ");
    va_start(ap, fmt);
    (void)vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static bool q_pop(wptt_app *app, float *dst, size_t *n_out)
{
    bool ready = false;

    pthread_mutex_lock(&app->mu);
    if (app->q.count > 0) {
        *n_out = app->q.n[app->q.head];
        memcpy(dst, app->q.samples[app->q.head], *n_out * sizeof(float));
        app->q.head = (app->q.head + 1) % WPTT_CHUNK_Q;
        app->q.count--;
        ready = true;
    }
    pthread_mutex_unlock(&app->mu);
    return ready;
}

static void publish_partial(wptt_app *app)
{
    wptt_text_view view;

    if (!app->ptt || !app->stt)
        return;
    if (wptt_stt_last_partial(app->stt, s_partial, sizeof(s_partial)) == 0 &&
        s_partial[0] != '\0') {
        view.text = s_partial;
        view.is_pending = 1;
        (void)wptt_ptt_on_event(app->ptt, WPTT_PARTIAL_TEXT, &view);
    }
}

static void feed_and_publish(wptt_app *app, const float *samples, size_t n,
                             const char *feed_fail_msg)
{
    if (wptt_stt_feed_pcm_f32(app->stt, samples, n) != 0)
        log_msg(feed_fail_msg);
    else
        publish_partial(app);
}

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void audio_chunk_cb(const float *samples, size_t n, void *user)
{
    wptt_app *app = (wptt_app *)user;

    if (!app || !samples || n == 0)
        return;
    if (n > (size_t)WPTT_CHUNK_CAP)
        n = (size_t)WPTT_CHUNK_CAP;

    pthread_mutex_lock(&app->mu);
    if (app->q.count < WPTT_CHUNK_Q) {
        memcpy(app->q.samples[app->q.tail], samples, n * sizeof(float));
        app->q.n[app->q.tail] = n;
        app->q.tail = (app->q.tail + 1) % WPTT_CHUNK_Q;
        app->q.count++;
    } else {
        app->q.dropped++;
    }
    pthread_mutex_unlock(&app->mu);
}

static void hotkey_cb(int down, void *user)
{
    wptt_app *app = (wptt_app *)user;

    if (!app)
        return;
    pthread_mutex_lock(&app->mu);
    if (down)
        app->pending_down = true;
    else
        app->pending_up = true;
    pthread_mutex_unlock(&app->mu);
}

static void drain_hotkey_edges(wptt_app *app)
{
    bool down = false, up = false;

    pthread_mutex_lock(&app->mu);
    down = app->pending_down;
    up = app->pending_up;
    app->pending_down = false;
    app->pending_up = false;
    pthread_mutex_unlock(&app->mu);

    if (down) {
        log_msg("PTT down");
        if (!app->ptt || wptt_ptt_on_event(app->ptt, WPTT_PTT_DOWN, NULL) != 0)
            log_msg("PTT down failed (audio/stt/overlay)");
        else if (app->stt) {
            /* Clip mode shows "..." until whole-clip decode on release. */
            publish_partial(app);
        }
    }
    if (up) {
        unsigned dropped;
        /*
         * Stop capture first (no new chunks), flush queue into STT, then
         * end utterance. Old single-slot queue dropped audio whenever stream
         * decode was slower than realtime (6 s hold → 3 s WAV).
         */
        log_msg("PTT up (stop mic + flush queue)");
        if (app->audio)
            (void)wptt_audio_stop(app->audio);
        while (app->ptt && app->stt && wptt_ptt_is_active(app->ptt)) {
            size_t n = 0;

            if (!q_pop(app, s_pcm, &n))
                break;
            feed_and_publish(app, s_pcm, n, "stt feed failed during flush");
        }
        pthread_mutex_lock(&app->mu);
        dropped = app->q.dropped;
        app->q.dropped = 0;
        app->q.head = app->q.tail = app->q.count = 0;
        pthread_mutex_unlock(&app->mu);
        if (dropped)
            log_fmt("WARNING dropped %u audio chunk(s)", dropped);

        if (!app->ptt || wptt_ptt_on_event(app->ptt, WPTT_PTT_UP, NULL) != 0)
            log_msg("PTT up failed");
    }
}

static void drain_audio_chunk(wptt_app *app)
{
    size_t n = 0;

    if (!app->ptt || !app->stt)
        return;
    /* Keep queued PCM until ACTIVE — do not drop the first period. */
    if (!wptt_ptt_is_active(app->ptt))
        return;

    if (!q_pop(app, s_pcm, &n))
        return;

    /* Soft-fail: keep session alive; next chunk or UP may still work. */
    feed_and_publish(app, s_pcm, n, "stt feed failed (continuing)");
}

int main(void)
{
    wptt_stt *stt = NULL;
    wptt_audio *audio = NULL;
    wptt_overlay *overlay = NULL;
    wptt_paste *paste = NULL;
    wptt_hotkey *hotkey = NULL;
    wptt_ptt *ptt = NULL;
    wptt_ptt_deps deps;
    struct sigaction sa = { .sa_handler = on_signal };
    int rc = 1;

    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGINT, &sa, NULL);
    (void)sigaction(SIGTERM, &sa, NULL);

    log_msg("starting");

    if (wptt_stt_create(&stt) != 0) {
        log_msg("stt create failed (check WPTT_MODEL / whistle.cact)");
        goto cleanup;
    }
    log_msg("stt model loaded");

    if (wptt_audio_open(&audio, audio_chunk_cb, &g_app) != 0) {
        log_msg("audio open failed");
        goto cleanup;
    }
    if (wptt_overlay_create(&overlay) != 0) {
        log_msg("overlay create failed");
        goto cleanup;
    }
    if (wptt_paste_create(&paste) != 0) {
        log_msg("paste create failed");
        goto cleanup;
    }

    deps = (wptt_ptt_deps){
        .stt = stt,
        .audio = audio,
        .overlay = overlay,
        .paste = paste,
    };
    if (wptt_ptt_create(&ptt, &deps) != 0) {
        log_msg("ptt create failed");
        goto cleanup;
    }

    pthread_mutex_lock(&g_app.mu);
    g_app.stt = stt;
    g_app.ptt = ptt;
    g_app.audio = audio;
    pthread_mutex_unlock(&g_app.mu);

    if (wptt_hotkey_open(&hotkey, hotkey_cb, &g_app) != 0) {
        log_msg("hotkey open failed");
        goto cleanup;
    }
    if (wptt_hotkey_start(hotkey) != 0) {
        log_msg("hotkey start failed");
        goto cleanup;
    }

    log_msg("ready (Ctrl+M hold = PTT)");
    while (!g_stop) {
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 5000000 };

        drain_hotkey_edges(&g_app);
        drain_audio_chunk(&g_app);
        (void)nanosleep(&ts, NULL);
    }

    log_msg("stopping");
    (void)wptt_hotkey_stop(hotkey);
    rc = 0;

cleanup:
    pthread_mutex_lock(&g_app.mu);
    g_app.ptt = NULL;
    g_app.stt = NULL;
    g_app.audio = NULL;
    g_app.q.head = g_app.q.tail = g_app.q.count = 0;
    g_app.q.dropped = 0;
    pthread_mutex_unlock(&g_app.mu);

    wptt_hotkey_close(hotkey);
    wptt_ptt_destroy(ptt);
    wptt_paste_destroy(paste);
    wptt_overlay_destroy(overlay);
    wptt_audio_close(audio);
    wptt_stt_destroy(stt);
    log_msg(rc == 0 ? "exited" : "exited with error");
    return rc;
}
