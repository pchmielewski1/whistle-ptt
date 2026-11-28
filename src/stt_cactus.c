/*
 * Cactus Whistle STT adapter (pinned libcactus.a).
 * Runtime thread count is not exposed in cactus.h; CLI --threads 2 is preferred
 * on device — see docs/stt-rss.md.
 */
#include "whistle_ptt/stt.h"

#include "cactus.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifndef WHISTLE_CACT
#error "WHISTLE_CACT must be defined (path to whistle.cact)"
#endif

#define WPTT_STT_OUT_CAP 8192
#define WPTT_STT_PARTIAL_CAP 4096
/* ~30 s @ 16 kHz mono — full-utterance batch decode for sentence context. */
#define WPTT_STT_PCM_MAX_SAMPLES (16000 * 30)

struct wptt_stt {
    int loaded;
    int in_utterance;
    int stream_open; /* 1 after first cactus_stream_transcribe_process */
    int live_mode;   /* 0 = sandbox "Whole clip"; 1 = "Live" stream preview */
    const char *language; /* "" = Detect (sandbox); "pl"/… = forced */
    const char *keywords; /* newline-separated, or NULL */
    char out_buf[WPTT_STT_OUT_CAP];
    char committed[WPTT_STT_PARTIAL_CAP]; /* joined stream commits (docs: space) */
    char pending[1024];                   /* volatile tail from last process */
    char partial[WPTT_STT_PARTIAL_CAP];   /* committed + pending for overlay */
    float *pcm;
    size_t pcm_n;
    size_t pcm_cap;
    double pcm_energy_sum; /* sum of sample^2 for VAD-ish gate */
};

/* WPTT_MODEL overrides the compile-time WHISTLE_CACT path (packaged installs). */
static const char *resolve_model_path(void)
{
    const char *env = getenv("WPTT_MODEL");
    if (env && env[0] != '\0')
        return env;
    return WHISTLE_CACT;
}

/*
 * Sandbox (cactuscompute.com Whistle UI) maps Detect → language:"" (empty
 * string), not null. Docs: empty string and null both mean detect; we match
 * the sandbox exactly. Forced codes: en/de/fr/es/it/nl/pl.
 * Default "pl" on this device — Detect is weak on the Cardputer mic.
 */
static const char *resolve_language(void)
{
    static const char detect[] = "";
    const char *env = getenv("WPTT_LANG");
    if (env && (strcmp(env, "auto") == 0 || strcmp(env, "detect") == 0))
        return detect;
    if (!env || env[0] == '\0')
        return "pl";
    return env;
}

/* Sandbox default Mode = "Whole clip". WPTT_MODE=live enables stream preview. */
static int resolve_live_mode(void)
{
    const char *env = getenv("WPTT_MODE");
    if (env && strcmp(env, "live") == 0)
        return 1;
    return 0;
}

/*
 * Sandbox Keywords: comma-separated UI → newline-separated for the engine.
 * WPTT_KEYWORDS accepts commas or newlines.
 */
static const char *resolve_keywords(void)
{
    static char buf[1024];
    const char *env = getenv("WPTT_KEYWORDS");
    size_t i, n;
    if (!env || env[0] == '\0')
        return NULL;
    n = strlen(env);
    if (n >= sizeof(buf))
        n = sizeof(buf) - 1;
    for (i = 0; i < n; i++)
        buf[i] = (env[i] == ',') ? '\n' : env[i];
    buf[n] = '\0';
    return buf;
}

static const char *lang_label(const char *lang)
{
    if (!lang)
        return "detect";
    if (lang[0] == '\0')
        return "detect";
    return lang;
}

/* Dump utterance PCM for quality checks. Disable with WPTT_SAVE_WAV=0. */
static void save_utterance_wav(const float *pcm, size_t n)
{
    const char *env = getenv("WPTT_SAVE_WAV");
    char path[160];
    time_t now;
    struct tm tm;
    FILE *wf, *wf2;
    unsigned int sr = 16000;
    unsigned int bl;
    unsigned int sz;
    unsigned short ch = 1, bps = 16, ba, fmt = 1;
    unsigned int br, fsz = 16;
    size_t i;
    unsigned char *pcm16;
    int oi;

    if (env && (strcmp(env, "0") == 0 || strcmp(env, "off") == 0))
        return;
    if (!pcm || n == 0)
        return;

    bl = (unsigned int)(n * 2);
    sz = 36 + bl;
    ba = (unsigned short)(ch * bps / 8);
    br = sr * ba;
    pcm16 = (unsigned char *)malloc(bl);
    if (!pcm16)
        return;
    for (i = 0; i < n; i++) {
        float v = pcm[i];
        int s;
        if (v > 1.0f)
            v = 1.0f;
        if (v < -1.0f)
            v = -1.0f;
        s = (int)(v * 32767.0f);
        pcm16[i * 2] = (unsigned char)(s & 0xff);
        pcm16[i * 2 + 1] = (unsigned char)((s >> 8) & 0xff);
    }

    now = time(NULL);
    localtime_r(&now, &tm);
    {
        const char *home = getenv("HOME");
        char dir[256];
        if (home && home[0])
            snprintf(dir, sizeof(dir), "%s/wptt-recordings", home);
        else
            snprintf(dir, sizeof(dir), "/tmp/wptt-recordings");
        (void)mkdir(dir, 0755);
        snprintf(path, sizeof(path),
                 "%s/wptt-%04d%02d%02d-%02d%02d%02d.wav", dir,
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                 tm.tm_min, tm.tm_sec);
    }

    wf = fopen(path, "wb");
    wf2 = fopen("/tmp/wptt-last.wav", "wb");
    for (oi = 0; oi < 2; oi++) {
        FILE *o = oi == 0 ? wf : wf2;
        if (!o)
            continue;
        fwrite("RIFF", 1, 4, o);
        fwrite(&sz, 4, 1, o);
        fwrite("WAVEfmt ", 1, 8, o);
        fwrite(&fsz, 4, 1, o);
        fwrite(&fmt, 2, 1, o);
        fwrite(&ch, 2, 1, o);
        fwrite(&sr, 4, 1, o);
        fwrite(&br, 4, 1, o);
        fwrite(&ba, 2, 1, o);
        fwrite(&bps, 2, 1, o);
        fwrite("data", 1, 4, o);
        fwrite(&bl, 4, 1, o);
        fwrite(pcm16, 1, bl, o);
        fclose(o);
    }
    free(pcm16);
    fprintf(stderr, "whistle-ptt: saved recording %s (%.1fs) + /tmp/wptt-last.wav\n",
            path, (double)n / 16000.0);
    fflush(stderr);
}

static unsigned char *read_entire_file(const char *path, unsigned long long *out_n)
{
    FILE *f;
    long n;
    unsigned char *buf;

    f = fopen(path, "rb");
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    n = ftell(f);
    if (n < 0) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (unsigned char *)malloc((size_t)n);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_n = (unsigned long long)n;
    return buf;
}

/* Extract JSON string value for key (e.g. "text", "pending", "language"). */
static char *extract_json_string_field(const char *json, const char *key)
{
    char needle[64];
    const char *p;
    const char *start;
    size_t len;
    char *out;
    size_t oi;

    if (!json || !key)
        return NULL;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle))
        return NULL;
    p = strstr(json, needle);
    if (!p)
        return NULL;
    p = strchr(p + strlen(needle), ':');
    if (!p)
        return NULL;
    p++;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p != '"')
        return NULL;
    p++;
    start = p;
    len = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p += 2;
            len += 2;
            continue;
        }
        p++;
        len++;
    }
    if (*p != '"')
        return NULL;

    out = (char *)malloc(len + 1);
    if (!out)
        return NULL;
    oi = 0;
    p = start;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            char e = p[1];
            if (e == 'n')
                out[oi++] = '\n';
            else if (e == 't')
                out[oi++] = '\t';
            else if (e == 'r')
                out[oi++] = '\r';
            else if (e == '"' || e == '\\' || e == '/')
                out[oi++] = e;
            else
                out[oi++] = e;
            p += 2;
            continue;
        }
        out[oi++] = *p++;
    }
    out[oi] = '\0';
    return out;
}

static void rebuild_partial_view(wptt_stt *stt)
{
    size_t n = 0;
    stt->partial[0] = '\0';
    if (stt->committed[0]) {
        strncpy(stt->partial, stt->committed, sizeof(stt->partial) - 1);
        n = strlen(stt->partial);
    }
    if (stt->pending[0] && n + 2 < sizeof(stt->partial)) {
        if (n > 0)
            stt->partial[n++] = ' ';
        strncpy(stt->partial + n, stt->pending,
                sizeof(stt->partial) - n - 1);
        stt->partial[sizeof(stt->partial) - 1] = '\0';
    }
}

static void append_commit(wptt_stt *stt, const char *piece)
{
    size_t have, add;
    if (!piece || !piece[0])
        return;
    have = strlen(stt->committed);
    add = strlen(piece);
    if (have > 0 && have + 1 < sizeof(stt->committed)) {
        stt->committed[have++] = ' ';
        stt->committed[have] = '\0';
    }
    if (have + add >= sizeof(stt->committed))
        add = sizeof(stt->committed) - have - 1;
    if (add > 0) {
        memcpy(stt->committed + have, piece, add);
        stt->committed[have + add] = '\0';
    }
}

int wptt_stt_create(wptt_stt **out)
{
    wptt_stt *stt;
    unsigned char *cact = NULL;
    unsigned long long n = 0;
    int rc;

    if (!out)
        return -1;

    stt = (wptt_stt *)calloc(1, sizeof(*stt));
    if (!stt)
        return -1;

    cact = read_entire_file(resolve_model_path(), &n);
    if (!cact) {
        fprintf(stderr, "whistle-ptt: failed to read model at %s\n",
                resolve_model_path());
        free(stt);
        return -1;
    }

    rc = cactus_load(cact, n);
    free(cact);
    if (rc != 0) {
        free(stt);
        return -1;
    }

    stt->language = resolve_language();
    stt->keywords = resolve_keywords();
    stt->live_mode = resolve_live_mode();
    /* set_audio is for cactus_complete only; still mirror sandbox settings. */
    cactus_set_audio(stt->language, stt->keywords, 0);
    fprintf(stderr, "whistle-ptt: stt language=%s mode=%s keywords=%s\n",
            lang_label(stt->language), stt->live_mode ? "live" : "clip",
            stt->keywords ? "yes" : "no");
    fflush(stderr);

    stt->loaded = 1;
    *out = stt;
    return 0;
}

void wptt_stt_destroy(wptt_stt *stt)
{
    if (!stt)
        return;
    if (stt->in_utterance) {
        char discard[64];
        (void)cactus_stream_transcribe_stop(discard, (int)sizeof(discard));
        stt->in_utterance = 0;
    }
    cactus_reset();
    free(stt->pcm);
    free(stt);
}

static int pcm_reserve(wptt_stt *stt, size_t add)
{
    size_t need = stt->pcm_n + add;
    float *nbuf;
    size_t ncap;

    if (need <= stt->pcm_cap)
        return 0;
    if (need > WPTT_STT_PCM_MAX_SAMPLES)
        need = WPTT_STT_PCM_MAX_SAMPLES;
    if (stt->pcm_n >= WPTT_STT_PCM_MAX_SAMPLES)
        return -1;
    ncap = stt->pcm_cap ? stt->pcm_cap * 2 : 16000;
    while (ncap < need)
        ncap *= 2;
    if (ncap > WPTT_STT_PCM_MAX_SAMPLES)
        ncap = WPTT_STT_PCM_MAX_SAMPLES;
    nbuf = (float *)realloc(stt->pcm, ncap * sizeof(float));
    if (!nbuf)
        return -1;
    stt->pcm = nbuf;
    stt->pcm_cap = ncap;
    return 0;
}

int wptt_stt_start_utterance(wptt_stt *stt)
{
    if (!stt || !stt->loaded)
        return -1;
    if (stt->in_utterance) {
        char discard[64];
        (void)cactus_stream_transcribe_stop(discard, (int)sizeof(discard));
        stt->in_utterance = 0;
        stt->stream_open = 0;
    }
    stt->language = resolve_language();
    stt->keywords = resolve_keywords();
    stt->live_mode = resolve_live_mode();
    cactus_set_audio(stt->language, stt->keywords, 0);
    fprintf(stderr, "whistle-ptt: ptt start lang=%s mode=%s\n",
            lang_label(stt->language), stt->live_mode ? "live" : "clip");
    fflush(stderr);

    memset(stt->out_buf, 0, sizeof(stt->out_buf));
    stt->committed[0] = '\0';
    stt->pending[0] = '\0';
    /* Clip mode: overlay shows recording until whole-clip decode on release. */
    if (!stt->live_mode)
        strncpy(stt->partial, "...", sizeof(stt->partial) - 1);
    else
        stt->partial[0] = '\0';
    stt->pcm_n = 0;
    stt->pcm_energy_sum = 0.0;
    stt->stream_open = 0;
    stt->in_utterance = 1;
    return 0;
}

int wptt_stt_feed_pcm_f32(wptt_stt *stt, const float *samples, size_t n)
{
    int rc;
    char *text;
    char *pend;
    char *lang;
    size_t take, i;
    double e = 0.0;
    double rms;

    if (!stt || !stt->loaded || !stt->in_utterance)
        return -1;
    if (!samples && n > 0)
        return -1;
    if (n == 0)
        return 0;
    if (n > (size_t)0x7fffffff)
        return -1;

    for (i = 0; i < n; i++)
        e += (double)samples[i] * (double)samples[i];
    stt->pcm_energy_sum += e;
    rms = (n > 0) ? sqrt(e / (double)n) : 0.0;

    /* Full clip for cactus_transcribe on release. */
    take = n;
    if (stt->pcm_n + take > WPTT_STT_PCM_MAX_SAMPLES)
        take = WPTT_STT_PCM_MAX_SAMPLES - stt->pcm_n;
    if (take > 0) {
        if (pcm_reserve(stt, take) == 0) {
            memcpy(stt->pcm + stt->pcm_n, samples, take * sizeof(float));
            stt->pcm_n += take;
        }
    }

    /*
     * Sandbox Mode "Whole clip": only accumulate; decode once on release.
     * Mode "Live": stream ~1 s chunks (ALSA already delivers ~1 s).
     */
    if (!stt->live_mode)
        return 0;

    memset(stt->out_buf, 0, sizeof(stt->out_buf));
    rc = cactus_stream_transcribe_process(samples, (int)n, stt->language,
                                          stt->keywords, stt->out_buf,
                                          WPTT_STT_OUT_CAP);
    stt->stream_open = 1;
    if (rc != 0 && stt->out_buf[0] != '{') {
        const char *err = cactus_last_error();
        fprintf(stderr, "whistle-ptt: stt process rc=%d n=%zu rms=%.4f err=%s\n",
                rc, n, rms, err ? err : "(null)");
        return -1;
    }

    text = extract_json_string_field(stt->out_buf, "text");
    pend = extract_json_string_field(stt->out_buf, "pending");
    lang = extract_json_string_field(stt->out_buf, "language");
    if (text && text[0])
        append_commit(stt, text);
    if (pend) {
        strncpy(stt->pending, pend, sizeof(stt->pending) - 1);
        stt->pending[sizeof(stt->pending) - 1] = '\0';
    } else {
        stt->pending[0] = '\0';
    }
    rebuild_partial_view(stt);
    fprintf(stderr,
            "whistle-ptt: live lang=%s rms=%.3f commit='%s' pending='%s' view='%s'\n",
            lang && lang[0] ? lang : "?", rms, text ? text : "",
            pend ? pend : "", stt->partial);
    fflush(stderr);
    free(text);
    free(pend);
    free(lang);
    return 0;
}

int wptt_stt_last_partial(const wptt_stt *stt, char *buf, size_t cap)
{
    if (!stt || !buf || cap == 0)
        return -1;
    strncpy(buf, stt->partial, cap - 1);
    buf[cap - 1] = '\0';
    return 0;
}

int wptt_stt_end_utterance(wptt_stt *stt, char **text_out)
{
    int rc;
    char *text;
    char *pend;
    char *blang;
    double rms_all = 0.0;

    if (!stt || !stt->loaded || !text_out)
        return -1;
    *text_out = NULL;

    if (!stt->in_utterance)
        return 0;

    if (stt->pcm_n > 0)
        rms_all = sqrt(stt->pcm_energy_sum / (double)stt->pcm_n);

    /* Close stream so the next PTT starts a fresh one (docs). */
    if (stt->stream_open) {
        memset(stt->out_buf, 0, sizeof(stt->out_buf));
        rc = cactus_stream_transcribe_stop(stt->out_buf, WPTT_STT_OUT_CAP);
        if (rc == 0 || stt->out_buf[0] == '{') {
            text = extract_json_string_field(stt->out_buf, "text");
            pend = extract_json_string_field(stt->out_buf, "pending");
            if (text && text[0])
                append_commit(stt, text);
            if (pend && pend[0])
                append_commit(stt, pend);
            free(text);
            free(pend);
        }
    }
    stt->stream_open = 0;
    stt->in_utterance = 0;
    stt->pending[0] = '\0';

    /*
     * Sandbox "Whole clip": cactus_transcribe on the full utterance.
     * Always the paste source of truth (Detect="" or forced ISO code).
     */
    if (stt->pcm && stt->pcm_n >= 8000) {
        memset(stt->out_buf, 0, sizeof(stt->out_buf));
        rc = cactus_transcribe(stt->pcm, (int)stt->pcm_n, stt->language,
                               stt->keywords, 0, stt->out_buf, WPTT_STT_OUT_CAP);
        if (rc == 0 || stt->out_buf[0] == '{') {
            text = extract_json_string_field(stt->out_buf, "text");
            blang = extract_json_string_field(stt->out_buf, "language");
            fprintf(stderr,
                    "whistle-ptt: batch final lang=%s text='%s' (rms=%.4f n=%zu)\n",
                    blang && blang[0] ? blang : "?", text ? text : "", rms_all,
                    stt->pcm_n);
            fflush(stderr);
            if (text && text[0]) {
                strncpy(stt->committed, text, sizeof(stt->committed) - 1);
                stt->committed[sizeof(stt->committed) - 1] = '\0';
            }
            free(text);
            free(blang);
        }
    } else {
        fprintf(stderr, "whistle-ptt: final stream text: '%s' (rms=%.4f n=%zu)\n",
                stt->committed, rms_all, stt->pcm_n);
        fflush(stderr);
    }

    if (stt->pcm && stt->pcm_n > 0)
        save_utterance_wav(stt->pcm, stt->pcm_n);

    stt->pcm_n = 0;
    stt->pcm_energy_sum = 0.0;
    stt->partial[0] = '\0';

    if (!stt->committed[0]) {
        *text_out = NULL;
        return 0;
    }
    *text_out = strdup(stt->committed);
    stt->committed[0] = '\0';
    return *text_out ? 0 : -1;
}
