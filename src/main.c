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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { WPTT_CHUNK_CAP = 16000 };

static volatile sig_atomic_t g_stop = 0;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static wptt_ptt *g_ptt = NULL;
static wptt_stt *g_stt = NULL;

/* Hotkey edges (set by hotkey thread, drained on main). */
static int g_pending_down = 0;
static int g_pending_up = 0;

/* One PCM chunk from the audio thread → main. */
static float g_chunk[WPTT_CHUNK_CAP];
static size_t g_chunk_n = 0;
static int g_chunk_ready = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void log_msg(const char *msg)
{
    fprintf(stderr, "whistle-ptt: %s\n", msg);
    fflush(stderr);
}

static void audio_chunk_cb(const float *samples, size_t n, void *user)
{
    (void)user;
    if (!samples || n == 0)
        return;
    if (n > (size_t)WPTT_CHUNK_CAP)
        n = (size_t)WPTT_CHUNK_CAP;

    pthread_mutex_lock(&g_mu);
    /* Drop chunk if main has not consumed the previous one yet. */
    if (!g_chunk_ready) {
        memcpy(g_chunk, samples, n * sizeof(float));
        g_chunk_n = n;
        g_chunk_ready = 1;
    }
    pthread_mutex_unlock(&g_mu);
}

static void hotkey_cb(int down, void *user)
{
    (void)user;
    pthread_mutex_lock(&g_mu);
    if (down)
        g_pending_down = 1;
    else
        g_pending_up = 1;
    pthread_mutex_unlock(&g_mu);
}

static void drain_hotkey_edges(void)
{
    int down = 0, up = 0;

    pthread_mutex_lock(&g_mu);
    down = g_pending_down;
    up = g_pending_up;
    g_pending_down = 0;
    g_pending_up = 0;
    pthread_mutex_unlock(&g_mu);

    if (down) {
        log_msg("PTT down");
        if (!g_ptt || wptt_ptt_on_event(g_ptt, WPTT_PTT_DOWN, NULL) != 0)
            fprintf(stderr,
                    "whistle-ptt: PTT down failed (audio/stt/overlay)\n");
    }
    if (up) {
        /* Drop any PCM queued before/during stop — never feed after end. */
        pthread_mutex_lock(&g_mu);
        g_chunk_ready = 0;
        g_chunk_n = 0;
        pthread_mutex_unlock(&g_mu);

        log_msg("PTT up");
        if (!g_ptt || wptt_ptt_on_event(g_ptt, WPTT_PTT_UP, NULL) != 0)
            log_msg("PTT up failed");
    }
}

static void drain_audio_chunk(void)
{
    float local[WPTT_CHUNK_CAP];
    size_t n = 0;
    char partial[4096];
    wptt_text_view view;
    int ready = 0;

    pthread_mutex_lock(&g_mu);
    if (g_chunk_ready) {
        n = g_chunk_n;
        memcpy(local, g_chunk, n * sizeof(float));
        g_chunk_ready = 0;
        g_chunk_n = 0;
        ready = 1;
    }
    pthread_mutex_unlock(&g_mu);

    if (!ready || !g_ptt || !g_stt)
        return;

    /* Late audio after UP (or idle): discard; never escalate to FATAL. */
    if (!wptt_ptt_is_active(g_ptt))
        return;

    if (wptt_stt_feed_pcm_f32(g_stt, local, n) != 0) {
        /* Soft-fail: keep session alive; next chunk or UP may still work. */
        log_msg("stt feed failed (continuing)");
        return;
    }
    if (wptt_stt_last_partial(g_stt, partial, sizeof(partial)) == 0 &&
        partial[0] != '\0') {
        fprintf(stderr, "whistle-ptt: partial: %s\n", partial);
        fflush(stderr);
        view.text = partial;
        view.is_pending = 1;
        (void)wptt_ptt_on_event(g_ptt, WPTT_PARTIAL_TEXT, &view);
    }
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
    struct sigaction sa;
    int rc = 1;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGINT, &sa, NULL);
    (void)sigaction(SIGTERM, &sa, NULL);

    log_msg("starting");

    if (wptt_stt_create(&stt) != 0) {
        log_msg("stt create failed (check WPTT_MODEL / whistle.cact)");
        goto cleanup;
    }
    log_msg("stt model loaded");

    if (wptt_audio_open(&audio, audio_chunk_cb, NULL) != 0) {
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

    memset(&deps, 0, sizeof(deps));
    deps.stt = stt;
    deps.audio = audio;
    deps.overlay = overlay;
    deps.paste = paste;
    if (wptt_ptt_create(&ptt, &deps) != 0) {
        log_msg("ptt create failed");
        goto cleanup;
    }

    pthread_mutex_lock(&g_mu);
    g_stt = stt;
    g_ptt = ptt;
    pthread_mutex_unlock(&g_mu);

    if (wptt_hotkey_open(&hotkey, hotkey_cb, NULL) != 0) {
        log_msg("hotkey open failed");
        goto cleanup;
    }
    if (wptt_hotkey_start(hotkey) != 0) {
        log_msg("hotkey start failed");
        goto cleanup;
    }

    log_msg("ready (Ctrl+M hold = PTT)");
    while (!g_stop) {
        drain_hotkey_edges();
        drain_audio_chunk();
        usleep(5000);
    }

    log_msg("stopping");
    (void)wptt_hotkey_stop(hotkey);
    rc = 0;

cleanup:
    pthread_mutex_lock(&g_mu);
    g_ptt = NULL;
    g_stt = NULL;
    g_chunk_ready = 0;
    pthread_mutex_unlock(&g_mu);

    wptt_hotkey_close(hotkey);
    wptt_ptt_destroy(ptt);
    wptt_paste_destroy(paste);
    wptt_overlay_destroy(overlay);
    wptt_audio_close(audio);
    wptt_stt_destroy(stt);
    log_msg(rc == 0 ? "exited" : "exited with error");
    return rc;
}
