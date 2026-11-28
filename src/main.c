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

enum {
    WPTT_CHUNK_CAP = 16000,
    /* ~30 s @ 1 s/chunk — never drop while STT is slower than realtime. */
    WPTT_CHUNK_Q = 32
};

static volatile sig_atomic_t g_stop = 0;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static wptt_ptt *g_ptt = NULL;
static wptt_stt *g_stt = NULL;
static wptt_audio *g_audio = NULL;

/* Hotkey edges (set by hotkey thread, drained on main). */
static int g_pending_down = 0;
static int g_pending_up = 0;

/* Ring of PCM chunks from the audio thread → main (no drop while room). */
static float g_q[WPTT_CHUNK_Q][WPTT_CHUNK_CAP];
static size_t g_q_n[WPTT_CHUNK_Q];
static int g_q_head = 0;
static int g_q_tail = 0;
static int g_q_count = 0;
static unsigned g_q_dropped = 0;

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
    if (g_q_count < WPTT_CHUNK_Q) {
        memcpy(g_q[g_q_tail], samples, n * sizeof(float));
        g_q_n[g_q_tail] = n;
        g_q_tail = (g_q_tail + 1) % WPTT_CHUNK_Q;
        g_q_count++;
    } else {
        g_q_dropped++;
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
        if (!g_ptt || wptt_ptt_on_event(g_ptt, WPTT_PTT_DOWN, NULL) != 0) {
            fprintf(stderr,
                    "whistle-ptt: PTT down failed (audio/stt/overlay)\n");
        } else if (g_stt) {
            /* Clip mode shows "..." until whole-clip decode on release. */
            char partial[4096];
            wptt_text_view view;
            if (wptt_stt_last_partial(g_stt, partial, sizeof(partial)) == 0 &&
                partial[0] != '\0') {
                view.text = partial;
                view.is_pending = 1;
                (void)wptt_ptt_on_event(g_ptt, WPTT_PARTIAL_TEXT, &view);
            }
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
        if (g_audio)
            (void)wptt_audio_stop(g_audio);
        while (g_ptt && g_stt && wptt_ptt_is_active(g_ptt)) {
            float local[WPTT_CHUNK_CAP];
            size_t n = 0;
            int ready = 0;
            char partial[4096];
            wptt_text_view view;

            pthread_mutex_lock(&g_mu);
            if (g_q_count > 0) {
                n = g_q_n[g_q_head];
                memcpy(local, g_q[g_q_head], n * sizeof(float));
                g_q_head = (g_q_head + 1) % WPTT_CHUNK_Q;
                g_q_count--;
                ready = 1;
            }
            pthread_mutex_unlock(&g_mu);
            if (!ready)
                break;
            if (wptt_stt_feed_pcm_f32(g_stt, local, n) != 0)
                log_msg("stt feed failed during flush");
            else if (wptt_stt_last_partial(g_stt, partial, sizeof(partial)) ==
                         0 &&
                     partial[0] != '\0') {
                view.text = partial;
                view.is_pending = 1;
                (void)wptt_ptt_on_event(g_ptt, WPTT_PARTIAL_TEXT, &view);
            }
        }
        pthread_mutex_lock(&g_mu);
        dropped = g_q_dropped;
        g_q_dropped = 0;
        g_q_head = g_q_tail = g_q_count = 0;
        pthread_mutex_unlock(&g_mu);
        if (dropped)
            fprintf(stderr, "whistle-ptt: WARNING dropped %u audio chunk(s)\n",
                    dropped);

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

    if (!g_ptt || !g_stt)
        return;
    /* Keep queued PCM until ACTIVE — do not drop the first period. */
    if (!wptt_ptt_is_active(g_ptt))
        return;

    pthread_mutex_lock(&g_mu);
    if (g_q_count > 0) {
        n = g_q_n[g_q_head];
        memcpy(local, g_q[g_q_head], n * sizeof(float));
        g_q_head = (g_q_head + 1) % WPTT_CHUNK_Q;
        g_q_count--;
        ready = 1;
    }
    pthread_mutex_unlock(&g_mu);

    if (!ready)
        return;

    if (wptt_stt_feed_pcm_f32(g_stt, local, n) != 0) {
        /* Soft-fail: keep session alive; next chunk or UP may still work. */
        log_msg("stt feed failed (continuing)");
        return;
    }
    if (wptt_stt_last_partial(g_stt, partial, sizeof(partial)) == 0 &&
        partial[0] != '\0') {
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
    g_audio = audio;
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
    g_audio = NULL;
    g_q_head = g_q_tail = g_q_count = 0;
    g_q_dropped = 0;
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
