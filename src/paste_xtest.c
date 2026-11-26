/*
 * Append-paste via XTest (DISPLAY/XWayland) or optional wtype.
 * Never synthesizes KEY_ENTER / Return / KP_Enter / Linefeed.
 */
#include "whistle_ptt/paste.h"

#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

struct wptt_paste {
    Display *dpy;
};

/* Map UTF-8 to printable keysyms; skip CR/LF (never Return). */
int wptt_paste_plan_keysyms(const char *utf8, unsigned long *out, int cap,
                            int *out_n)
{
    const unsigned char *p;
    int n = 0;

    if (!out_n)
        return -1;
    *out_n = 0;
    if (!out || cap < 0)
        return -1;
    if (!utf8 || !utf8[0])
        return 0;

    p = (const unsigned char *)utf8;
    while (*p) {
        unsigned long sym;
        size_t cp_len = 1;
        unsigned char c = *p;

        if (c == '\n' || c == '\r') {
            /* Spec: never send Enter — skip newline bytes entirely. */
            if (c == '\r' && p[1] == '\n')
                p += 2;
            else
                p += 1;
            continue;
        }

        if ((c & 0x80) == 0) {
            cp_len = 1;
            /* Latin-1 / ASCII direct keysym for printable. */
            if (c < 0x20 || c == 0x7f) {
                p += 1;
                continue; /* skip other controls */
            }
            sym = (unsigned long)c;
        } else if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
            unsigned int cp = ((c & 0x1F) << 6) | (p[1] & 0x3F);
            cp_len = 2;
            /* X11 Unicode keysym: 0x01000000 | codepoint */
            sym = 0x01000000UL | cp;
        } else if ((c & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
                   (p[2] & 0xC0) == 0x80) {
            unsigned int cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) |
                              (p[2] & 0x3F);
            cp_len = 3;
            sym = 0x01000000UL | cp;
        } else if ((c & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
                   (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
            unsigned int cp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) |
                              ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            cp_len = 4;
            sym = 0x01000000UL | cp;
        } else {
            p += 1;
            continue;
        }

        /* Hard ban on enter-like keysyms even if somehow produced. */
        if (sym == XK_Return || sym == XK_KP_Enter || sym == XK_Linefeed ||
            sym == XK_ISO_Enter) {
            p += cp_len;
            continue;
        }

        if (n >= cap)
            break;
        out[n++] = sym;
        p += cp_len;
    }

    *out_n = n;
    return 0;
}

static int path_is_executable(const char *path)
{
    return path && access(path, X_OK) == 0;
}

static int find_wtype(char *buf, size_t buflen)
{
    static const char *candidates[] = {
        "/usr/bin/wtype",
        "/usr/local/bin/wtype",
        NULL,
    };
    int i;
    const char *path_env;
    char *copy;
    char *tok;

    for (i = 0; candidates[i]; i++) {
        if (path_is_executable(candidates[i])) {
            snprintf(buf, buflen, "%s", candidates[i]);
            return 0;
        }
    }

    path_env = getenv("PATH");
    if (!path_env)
        return -1;
    copy = strdup(path_env);
    if (!copy)
        return -1;
    for (tok = strtok(copy, ":"); tok; tok = strtok(NULL, ":")) {
        snprintf(buf, buflen, "%s/wtype", tok);
        if (path_is_executable(buf)) {
            free(copy);
            return 0;
        }
    }
    free(copy);
    return -1;
}

/* wtype types the string; do not pass key:Return. */
static int paste_via_wtype(const char *wtype_path, const char *utf8)
{
    pid_t pid;
    int status;

    pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        execl(wtype_path, "wtype", "--", utf8, (char *)NULL);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return -1;
    return 0;
}

static int ensure_display(wptt_paste *paste)
{
    if (paste->dpy)
        return 0;
    paste->dpy = XOpenDisplay(NULL);
    return paste->dpy ? 0 : -1;
}

static int paste_via_xtest(wptt_paste *paste, const char *utf8)
{
    unsigned long syms[512];
    int n = 0;
    int i;
    KeyCode codes[512];
    KeySym orig[512];
    unsigned char remapped[512];
    int mapped = 0;
    int min_code, max_code;
    int ev, err;
    int major = 2, minor = 2;

    if (wptt_paste_plan_keysyms(utf8, syms, 512, &n) != 0)
        return -1;
    if (n == 0)
        return 0;

    if (ensure_display(paste) != 0)
        return -1;

    if (!XTestQueryExtension(paste->dpy, &ev, &err, &major, &minor))
        return -1;

    XDisplayKeycodes(paste->dpy, &min_code, &max_code);
    memset(remapped, 0, sizeof(remapped));

    /*
     * Prefer native keycodes; otherwise temporarily remap a high keycode
     * for Unicode injection. Never emit Return / KP_Enter / Linefeed.
     */
    for (i = 0; i < n; i++) {
        KeyCode kc = XKeysymToKeycode(paste->dpy, (KeySym)syms[i]);
        if (kc != 0) {
            codes[i] = kc;
            orig[i] = NoSymbol;
            continue;
        }
        if (max_code - mapped <= min_code)
            return -1;
        kc = (KeyCode)(max_code - mapped);
        {
            KeySym map[2];
            int per = 0;
            KeySym *cur = XGetKeyboardMapping(paste->dpy, kc, 1, &per);
            map[0] = (KeySym)syms[i];
            map[1] = NoSymbol;
            orig[i] = (cur && per > 0) ? cur[0] : NoSymbol;
            if (cur)
                XFree(cur);
            XChangeKeyboardMapping(paste->dpy, kc, 2, map, 1);
            XSync(paste->dpy, False);
            codes[i] = kc;
            remapped[i] = 1;
            mapped++;
        }
    }

    for (i = 0; i < n; i++) {
        if (syms[i] == XK_Return || syms[i] == XK_KP_Enter ||
            syms[i] == XK_Linefeed || syms[i] == XK_ISO_Enter)
            continue;
        XTestFakeKeyEvent(paste->dpy, codes[i], True, CurrentTime);
        XTestFakeKeyEvent(paste->dpy, codes[i], False, CurrentTime);
    }
    XFlush(paste->dpy);

    for (i = 0; i < n; i++) {
        KeySym map[2];
        if (!remapped[i])
            continue;
        map[0] = orig[i];
        map[1] = NoSymbol;
        XChangeKeyboardMapping(paste->dpy, codes[i], 2, map, 1);
    }
    XFlush(paste->dpy);
    return 0;
}

int wptt_paste_create(wptt_paste **out)
{
    wptt_paste *p;

    if (!out)
        return -1;
    p = calloc(1, sizeof(*p));
    if (!p)
        return -1;
    /* Lazy XOpenDisplay — unit tests must not require a display. */
    *out = p;
    return 0;
}

void wptt_paste_destroy(wptt_paste *paste)
{
    if (!paste)
        return;
    if (paste->dpy)
        XCloseDisplay(paste->dpy);
    free(paste);
}

int wptt_paste_append(wptt_paste *paste, const char *utf8)
{
    char wtype_path[512];
    char *filtered = NULL;
    const char *payload;
    size_t len;
    size_t i, j;
    int rc;

    if (!paste)
        return -1;
    if (!utf8 || utf8[0] == '\0')
        return 0;

    /* Strip CR/LF so neither wtype nor XTest can emit Enter. */
    len = strlen(utf8);
    filtered = malloc(len + 1);
    if (!filtered)
        return -1;
    for (i = 0, j = 0; i < len; i++) {
        if (utf8[i] == '\n' || utf8[i] == '\r')
            continue;
        filtered[j++] = utf8[i];
    }
    filtered[j] = '\0';
    if (j == 0) {
        free(filtered);
        return 0;
    }
    payload = filtered;

    if (find_wtype(wtype_path, sizeof(wtype_path)) == 0) {
        rc = paste_via_wtype(wtype_path, payload);
        free(filtered);
        return rc;
    }

    rc = paste_via_xtest(paste, payload);
    free(filtered);
    return rc;
}
