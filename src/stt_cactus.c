/*
 * Cactus Whistle STT adapter (pinned libcactus.a).
 * Runtime thread count is not exposed in cactus.h; CLI --threads 2 is preferred
 * on device — see docs/stt-rss.md.
 */
#include "whistle_ptt/stt.h"

#include "cactus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WHISTLE_CACT
#error "WHISTLE_CACT must be defined (path to whistle.cact)"
#endif

#define WPTT_STT_OUT_CAP 8192
#define WPTT_STT_PARTIAL_CAP 4096

struct wptt_stt {
    int loaded;
    int in_utterance;
    char out_buf[WPTT_STT_OUT_CAP];
    char partial[WPTT_STT_PARTIAL_CAP];
};

/* WPTT_MODEL overrides the compile-time WHISTLE_CACT path (packaged installs). */
static const char *resolve_model_path(void)
{
    const char *env = getenv("WPTT_MODEL");
    if (env && env[0] != '\0')
        return env;
    return WHISTLE_CACT;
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

/* Extract JSON string value for key "text" from cactus out buffer. */
static char *extract_json_text_field(const char *json)
{
    const char *p;
    const char *start;
    size_t len;
    char *out;
    size_t oi;

    if (!json)
        return NULL;
    p = strstr(json, "\"text\"");
    if (!p)
        return NULL;
    p = strchr(p + 6, ':');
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

    /* language=NULL → auto-detect (PINNED.md). */
    cactus_set_audio(NULL, NULL, 0);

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
    free(stt);
}

int wptt_stt_start_utterance(wptt_stt *stt)
{
    if (!stt || !stt->loaded)
        return -1;
    if (stt->in_utterance) {
        char discard[64];
        (void)cactus_stream_transcribe_stop(discard, (int)sizeof(discard));
    }
    memset(stt->out_buf, 0, sizeof(stt->out_buf));
    stt->partial[0] = '\0';
    stt->in_utterance = 1;
    return 0;
}

int wptt_stt_feed_pcm_f32(wptt_stt *stt, const float *samples, size_t n)
{
    int rc;
    char *text;

    if (!stt || !stt->loaded || !stt->in_utterance)
        return -1;
    if (!samples && n > 0)
        return -1;
    if (n == 0)
        return 0;
    if (n > (size_t)0x7fffffff)
        return -1;

    memset(stt->out_buf, 0, sizeof(stt->out_buf));
    rc = cactus_stream_transcribe_process(
        samples, (int)n, NULL, NULL, stt->out_buf, WPTT_STT_OUT_CAP);
    /*
     * Upstream may return non-zero while still writing JSON (observed rc=2
     * with a valid text field). Treat as success when out_buf looks like JSON.
     */
    if (rc != 0 && stt->out_buf[0] != '{') {
        const char *err = cactus_last_error();
        fprintf(stderr, "whistle-ptt: stt process rc=%d n=%zu err=%s\n", rc,
                n, err ? err : "(null)");
        return -1;
    }

    /* Keep last partial UTF-8 for the live cloud (daemon polls via getter). */
    text = extract_json_text_field(stt->out_buf);
    if (text && text[0] != '\0') {
        strncpy(stt->partial, text, sizeof(stt->partial) - 1);
        stt->partial[sizeof(stt->partial) - 1] = '\0';
    }
    free(text);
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

    if (!stt || !stt->loaded || !text_out)
        return -1;
    *text_out = NULL;

    if (!stt->in_utterance)
        return 0;

    memset(stt->out_buf, 0, sizeof(stt->out_buf));
    rc = cactus_stream_transcribe_stop(stt->out_buf, WPTT_STT_OUT_CAP);
    stt->in_utterance = 0;
    /* Same as process: non-zero rc can still carry a JSON transcript. */
    if (rc != 0 && stt->out_buf[0] != '{')
        return -1;

    text = extract_json_text_field(stt->out_buf);
    if (!text) {
        /* Missing field → treat as silence. */
        *text_out = NULL;
        return 0;
    }
    if (text[0] == '\0') {
        free(text);
        *text_out = NULL;
        return 0;
    }
    *text_out = text;
    return 0;
}
