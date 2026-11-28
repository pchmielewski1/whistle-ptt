/*
 * Append-paste by injecting EV_KEY into the Cardputer keyboard (tca8418).
 * ZClaw/APPLaunch read that node directly — a uinput vkbd is invisible to them.
 * Never synthesizes KEY_ENTER / Return. ASCII-folded lowercase only.
 *
 * Punctuation MUST use APPLaunch's TCA8418 keymap codes
 * (/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map), NOT PC KEY_COMMA/DOT:
 *   KEY_COMMA(51)=&, KEY_DOT(52)=*, KEY_APOSTROPHE(40)=$ on Cardputer.
 * Letters/digits/space use the base linux,keymap (KEY_A.. / KEY_1.. / SPACE).
 */
#include "whistle_ptt/paste.h"

#include "whistle_ptt/overlay_text.h"

#include <fcntl.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

struct wptt_paste {
    int fd;
};

/* Cardputer symbol-layer keycodes (match tca8418_keypad_m5stack_keymap.map). */
enum {
    CP_KEY_EXCLAM = 26,
    CP_KEY_AT = 27,
    CP_KEY_HASH = 39,
    CP_KEY_DOLLAR = 40,
    CP_KEY_PERCENT = 41,
    CP_KEY_CARET = 43,
    CP_KEY_AMP = 51,
    CP_KEY_STAR = 52,
    CP_KEY_LPAREN = 53,
    CP_KEY_RPAREN = 94,
    CP_KEY_TILDE = 55,
    CP_KEY_GRAVE = 69,
    CP_KEY_UNDERSCORE = 70,
    CP_KEY_MINUS = 71,
    CP_KEY_PLUS = 72,
    CP_KEY_EQUAL = 73,
    CP_KEY_LBRACKET = 74,
    CP_KEY_RBRACKET = 75,
    CP_KEY_LBRACE = 76,
    CP_KEY_RBRACE = 77,
    CP_KEY_SEMI = 79,
    CP_KEY_COLON = 80,
    CP_KEY_APOS = 81,
    CP_KEY_QUOTE = 82,
    CP_KEY_LT = 83,
    CP_KEY_GT = 85,
    CP_KEY_BACKSLASH = 86,
    CP_KEY_PIPE = 89,
    CP_KEY_COMMA = 90,
    CP_KEY_DOT = 91,
    CP_KEY_SLASH = 92,
    CP_KEY_QUESTION = 93,
    /* DT fn / opt keys — clear so symbol layer is not stuck */
    CP_KEY_OPT = 383,
    CP_KEY_FN = 389
};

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
            if (c == '\r' && p[1] == '\n')
                p += 2;
            else
                p += 1;
            continue;
        }
        if ((c & 0x80) == 0) {
            if (c < 0x20 || c == 0x7f) {
                p += 1;
                continue;
            }
            sym = (unsigned long)c;
            cp_len = 1;
        } else if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
            unsigned int cp = ((c & 0x1F) << 6) | (p[1] & 0x3F);
            sym = 0x01000000UL | cp;
            cp_len = 2;
        } else {
            p += 1;
            continue;
        }
        if (sym == 0xff0d || sym == 0xff8d || sym == 0xff0a) {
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

static int open_kbd(void)
{
    static const char *paths[] = {
        "/dev/input/by-path/platform-3f804000.i2c-event",
        "/dev/input/cardputer-zero-internal",
        "/dev/input/event3",
        NULL
    };
    const char **p;
    for (p = paths; *p; p++) {
        int fd = open(*p, O_WRONLY | O_NONBLOCK);
        if (fd >= 0) {
            fprintf(stderr, "whistle-ptt: paste device %s\n", *p);
            fflush(stderr);
            return fd;
        }
    }
    return -1;
}

static int emit(int fd, uint16_t type, uint16_t code, int32_t value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    return (write(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) ? 0 : -1;
}

static int tap_key(int fd, uint16_t key)
{
    if (emit(fd, EV_KEY, key, 1) || emit(fd, EV_SYN, SYN_REPORT, 0) ||
        emit(fd, EV_KEY, key, 0) || emit(fd, EV_SYN, SYN_REPORT, 0))
        return -1;
    usleep(18000);
    return 0;
}

static int ascii_to_key(char c, uint16_t *key)
{
    if (c >= 'a' && c <= 'z') {
        *key = (uint16_t)(KEY_A + (c - 'a'));
        return 0;
    }
    if (c >= 'A' && c <= 'Z') {
        *key = (uint16_t)(KEY_A + (c - 'A'));
        return 0;
    }
    if (c >= '1' && c <= '9') {
        *key = (uint16_t)(KEY_1 + (c - '1'));
        return 0;
    }
    if (c == '0') {
        *key = KEY_0;
        return 0;
    }
    switch (c) {
    case ' ':
        *key = KEY_SPACE;
        return 0;
    case '.':
        *key = CP_KEY_DOT;
        return 0;
    case ',':
        *key = CP_KEY_COMMA;
        return 0;
    case '-':
        *key = CP_KEY_MINUS;
        return 0;
    case '_':
        *key = CP_KEY_UNDERSCORE;
        return 0;
    case '\'':
        *key = CP_KEY_APOS;
        return 0;
    case '"':
        *key = CP_KEY_QUOTE;
        return 0;
    case ';':
        *key = CP_KEY_SEMI;
        return 0;
    case ':':
        *key = CP_KEY_COLON;
        return 0;
    case '/':
        *key = CP_KEY_SLASH;
        return 0;
    case '?':
        *key = CP_KEY_QUESTION;
        return 0;
    case '!':
        *key = CP_KEY_EXCLAM;
        return 0;
    case '@':
        *key = CP_KEY_AT;
        return 0;
    case '#':
        *key = CP_KEY_HASH;
        return 0;
    case '$':
        *key = CP_KEY_DOLLAR;
        return 0;
    case '%':
        *key = CP_KEY_PERCENT;
        return 0;
    case '^':
        *key = CP_KEY_CARET;
        return 0;
    case '&':
        *key = CP_KEY_AMP;
        return 0;
    case '*':
        *key = CP_KEY_STAR;
        return 0;
    case '(':
        *key = CP_KEY_LPAREN;
        return 0;
    case ')':
        *key = CP_KEY_RPAREN;
        return 0;
    case '+':
        *key = CP_KEY_PLUS;
        return 0;
    case '=':
        *key = CP_KEY_EQUAL;
        return 0;
    case '[':
        *key = CP_KEY_LBRACKET;
        return 0;
    case ']':
        *key = CP_KEY_RBRACKET;
        return 0;
    case '{':
        *key = CP_KEY_LBRACE;
        return 0;
    case '}':
        *key = CP_KEY_RBRACE;
        return 0;
    case '<':
        *key = CP_KEY_LT;
        return 0;
    case '>':
        *key = CP_KEY_GT;
        return 0;
    case '\\':
        *key = CP_KEY_BACKSLASH;
        return 0;
    case '|':
        *key = CP_KEY_PIPE;
        return 0;
    case '`':
        *key = CP_KEY_GRAVE;
        return 0;
    case '~':
        *key = CP_KEY_TILDE;
        return 0;
    default:
        return -1;
    }
}

static int clear_modifiers(int fd)
{
    static const uint16_t mods[] = {
        KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTSHIFT, KEY_RIGHTSHIFT,
        KEY_LEFTALT, KEY_RIGHTALT, KEY_LEFTMETA, KEY_RIGHTMETA, KEY_M,
        CP_KEY_OPT, CP_KEY_FN
    };
    size_t i;
    for (i = 0; i < sizeof(mods) / sizeof(mods[0]); i++)
        (void)emit(fd, EV_KEY, mods[i], 0);
    return emit(fd, EV_SYN, SYN_REPORT, 0);
}

int wptt_paste_create(wptt_paste **out)
{
    wptt_paste *p;
    if (!out)
        return -1;
    p = calloc(1, sizeof(*p));
    if (!p)
        return -1;
    p->fd = -1;
    *out = p;
    return 0;
}

void wptt_paste_destroy(wptt_paste *paste)
{
    if (!paste)
        return;
    if (paste->fd >= 0)
        close(paste->fd);
    free(paste);
}

/* Official ZClaw path: cp0_keyboard_inject_text via LD_PRELOAD socket (UTF-8). */
static void sock_path(char *out, size_t cap)
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (runtime && runtime[0])
        snprintf(out, cap, "%s/wptt-zclaw-paste.sock", runtime);
    else
        snprintf(out, cap, "/tmp/wptt-zclaw-paste.sock");
}

static int paste_via_zclaw_socket(const char *utf8)
{
    char path[128];
    struct sockaddr_un addr;
    int fd;
    size_t len;
    ssize_t n;

    sock_path(path, sizeof(path));
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    len = strlen(utf8);
    n = write(fd, utf8, len);
    if (n == (ssize_t)len)
        (void)write(fd, "\n", 1);
    close(fd);
    if (n != (ssize_t)len)
        return -1;
    fprintf(stderr, "whistle-ptt: paste via ZClaw socket (%zu bytes utf8)\n",
            len);
    fflush(stderr);
    return 0;
}

int wptt_paste_append(wptt_paste *paste, const char *utf8)
{
    char folded[512];
    const char *p;
    char *q;
    int n = 0;

    if (!paste)
        return -1;
    if (!utf8 || utf8[0] == '\0')
        return 0;

    /* ZClaw paste socket (PRESSED utf8 via LD_PRELOAD). */
    if (paste_via_zclaw_socket(utf8) == 0)
        return 0;

    (void)wptt_utf8_fold_ascii(folded, sizeof(folded), utf8);
    for (q = folded; *q; q++) {
        if (*q >= 'A' && *q <= 'Z')
            *q = (char)(*q - 'A' + 'a');
    }
    if (folded[0] == '\0')
        return 0;

    fprintf(stderr, "whistle-ptt: ZClaw paste socket missing; evdev fallback\n");
    fflush(stderr);

    if (paste->fd < 0) {
        paste->fd = open_kbd();
        if (paste->fd < 0) {
            fprintf(stderr, "whistle-ptt: paste open failed\n");
            fflush(stderr);
            return -1;
        }
    }

    /* Physical Ctrl+M must fully settle; clear mods on the SAME device ZClaw reads. */
    usleep(200000);
    (void)clear_modifiers(paste->fd);
    usleep(80000);
    (void)clear_modifiers(paste->fd);
    usleep(50000);

    for (p = folded; *p; p++) {
        uint16_t key;
        if (*p == '\n' || *p == '\r')
            continue;
        if (ascii_to_key(*p, &key) != 0)
            continue;
        if (tap_key(paste->fd, key) != 0)
            return -1;
        n++;
    }
    fprintf(stderr, "whistle-ptt: paste injected %d keys (%s)\n", n, folded);
    fflush(stderr);
    return 0;
}
