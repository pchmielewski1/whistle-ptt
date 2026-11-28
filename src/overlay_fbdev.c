/*
 * CardputerZero LCD overlay: paint a transcript cloud onto /dev/fb0 (RGB565).
 * APPLaunch/ZClaw own the panel; Wayland layer-shell never appears on this fb.
 * Saves underlay pixels on show and restores them on hide so the cloud vanishes.
 */
#include "whistle_ptt/overlay.h"

#include "whistle_ptt/overlay_text.h"

#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

enum {
    WPTT_CLOUD_H = 50, /* ~29% of 170px panel */
    WPTT_CLOUD_MARGIN = 2,
    WPTT_FONT_W = 9,  /* 6 * 1.5 */
    WPTT_FONT_H = 12, /* 8 * 1.5 */
    WPTT_TEXT_ROWS = 3
};

/* Tiny 5x7 glyphs in 8 rows, bit0 = leftmost. ASCII 32..90 (space..Z). */
static const unsigned char FONT5x7[][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* sp */
    {0x04,0x04,0x04,0x04,0x00,0x04,0x00}, /* ! */
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00},
    {0x0A,0x1F,0x0A,0x1F,0x0A,0x00,0x00},
    {0x04,0x0E,0x14,0x0E,0x05,0x1E,0x04},
    {0x19,0x1A,0x04,0x08,0x13,0x00,0x00},
    {0x08,0x14,0x08,0x15,0x12,0x0D,0x00},
    {0x04,0x04,0x00,0x00,0x00,0x00,0x00},
    {0x02,0x04,0x04,0x04,0x04,0x02,0x00},
    {0x08,0x04,0x04,0x04,0x04,0x08,0x00},
    {0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00},
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00},
    {0x00,0x00,0x00,0x00,0x04,0x04,0x08},
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x04,0x00},
    {0x01,0x02,0x04,0x08,0x10,0x00,0x00},
    {0x0E,0x11,0x13,0x15,0x19,0x0E,0x00}, /* 0 */
    {0x04,0x0C,0x04,0x04,0x04,0x0E,0x00},
    {0x0E,0x11,0x01,0x06,0x08,0x1F,0x00},
    {0x1F,0x02,0x06,0x01,0x11,0x0E,0x00},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x00},
    {0x1F,0x10,0x1E,0x01,0x11,0x0E,0x00},
    {0x06,0x08,0x1E,0x11,0x11,0x0E,0x00},
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x00},
    {0x0E,0x11,0x0E,0x11,0x11,0x0E,0x00},
    {0x0E,0x11,0x11,0x0F,0x01,0x0E,0x00},
    {0x00,0x04,0x00,0x00,0x04,0x00,0x00},
    {0x00,0x04,0x00,0x00,0x04,0x04,0x08},
    {0x02,0x04,0x08,0x04,0x02,0x00,0x00},
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},
    {0x08,0x04,0x02,0x04,0x08,0x00,0x00},
    {0x0E,0x11,0x01,0x06,0x00,0x04,0x00},
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E},
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x00}, /* A */
    {0x1E,0x11,0x1E,0x11,0x11,0x1E,0x00},
    {0x0E,0x11,0x10,0x10,0x11,0x0E,0x00},
    {0x1E,0x11,0x11,0x11,0x11,0x1E,0x00},
    {0x1F,0x10,0x1E,0x10,0x10,0x1F,0x00},
    {0x1F,0x10,0x1E,0x10,0x10,0x10,0x00},
    {0x0E,0x11,0x10,0x13,0x11,0x0F,0x00},
    {0x11,0x11,0x1F,0x11,0x11,0x11,0x00},
    {0x0E,0x04,0x04,0x04,0x04,0x0E,0x00},
    {0x01,0x01,0x01,0x01,0x11,0x0E,0x00},
    {0x11,0x12,0x1C,0x12,0x11,0x11,0x00},
    {0x10,0x10,0x10,0x10,0x10,0x1F,0x00},
    {0x11,0x1B,0x15,0x11,0x11,0x11,0x00},
    {0x11,0x19,0x15,0x13,0x11,0x11,0x00},
    {0x0E,0x11,0x11,0x11,0x11,0x0E,0x00},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x00},
    {0x0E,0x11,0x11,0x15,0x12,0x0D,0x00},
    {0x1E,0x11,0x11,0x1E,0x12,0x11,0x00},
    {0x0F,0x10,0x0E,0x01,0x01,0x1E,0x00},
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x00},
    {0x11,0x11,0x11,0x11,0x11,0x0E,0x00},
    {0x11,0x11,0x11,0x11,0x0A,0x04,0x00},
    {0x11,0x11,0x11,0x15,0x1B,0x11,0x00},
    {0x11,0x0A,0x04,0x0A,0x11,0x11,0x00},
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x00},
    {0x1F,0x01,0x02,0x04,0x08,0x1F,0x00}, /* Z */
};

struct wptt_overlay {
    int fd;
    uint16_t *fb;
    size_t fb_bytes;
    int w, h;
    int visible;
    int underlay_saved;
    int cloud_x, cloud_y, cloud_w, cloud_h;
    uint16_t *underlay; /* cloud_w * cloud_h */
    char text[512];
    pthread_t thread;
    pthread_mutex_t mu;
    int stop_thread;
    int thread_running;
};

static uint16_t rgb565(int r, int g, int b)
{
    return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

static void put_px(wptt_overlay *ov, int x, int y, uint16_t c)
{
    if (x < 0 || y < 0 || x >= ov->w || y >= ov->h || !ov->fb)
        return;
    ov->fb[y * ov->w + x] = c;
}

static void fill_rect(wptt_overlay *ov, int x0, int y0, int rw, int rh,
                      uint16_t c)
{
    int x, y;
    for (y = y0; y < y0 + rh; y++)
        for (x = x0; x < x0 + rw; x++)
            put_px(ov, x, y, c);
}

static void cloud_geom(wptt_overlay *ov, int *x0, int *y0, int *cw, int *ch)
{
    *ch = WPTT_CLOUD_H;
    if (*ch > ov->h - 2 * WPTT_CLOUD_MARGIN)
        *ch = ov->h - 2 * WPTT_CLOUD_MARGIN;
    if (*ch < 24)
        *ch = ov->h > 24 ? 24 : ov->h;
    *y0 = ov->h - *ch - WPTT_CLOUD_MARGIN;
    if (*y0 < 0)
        *y0 = 0;
    *x0 = WPTT_CLOUD_MARGIN;
    *cw = ov->w - 2 * WPTT_CLOUD_MARGIN;
}

static void save_underlay(wptt_overlay *ov)
{
    int x, y, x0, y0, cw, ch;
    size_t need;

    cloud_geom(ov, &x0, &y0, &cw, &ch);
    need = (size_t)cw * (size_t)ch;
    if (!ov->underlay || ov->cloud_w != cw || ov->cloud_h != ch) {
        free(ov->underlay);
        ov->underlay = (uint16_t *)malloc(need * sizeof(uint16_t));
        if (!ov->underlay) {
            ov->underlay_saved = 0;
            return;
        }
    }
    ov->cloud_x = x0;
    ov->cloud_y = y0;
    ov->cloud_w = cw;
    ov->cloud_h = ch;
    for (y = 0; y < ch; y++) {
        for (x = 0; x < cw; x++) {
            int fx = x0 + x;
            int fy = y0 + y;
            ov->underlay[y * cw + x] =
                (fx >= 0 && fy >= 0 && fx < ov->w && fy < ov->h)
                    ? ov->fb[fy * ov->w + fx]
                    : 0;
        }
    }
    ov->underlay_saved = 1;
}

static void restore_underlay(wptt_overlay *ov)
{
    int x, y;
    if (!ov->underlay_saved || !ov->underlay || !ov->fb)
        return;
    for (y = 0; y < ov->cloud_h; y++) {
        for (x = 0; x < ov->cloud_w; x++) {
            put_px(ov, ov->cloud_x + x, ov->cloud_y + y,
                   ov->underlay[y * ov->cloud_w + x]);
        }
    }
}

static void draw_char(wptt_overlay *ov, int x, int y, char ch, uint16_t fg)
{
    const unsigned char *g;
    int row, col;
    unsigned char idx;

    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    if (ch < 32 || ch > 90)
        ch = '?';
    idx = (unsigned char)(ch - 32);
    if (idx >= (unsigned)(sizeof(FONT5x7) / sizeof(FONT5x7[0])))
        idx = (unsigned char)('?' - 32);
    g = FONT5x7[idx];
    /* 1.5× bitmap: each lit bit becomes a 2×2 block on a 3/2 grid. */
    for (row = 0; row < 7; row++) {
        unsigned char bits = g[row];
        for (col = 0; col < 5; col++) {
            if (bits & (0x10 >> col)) {
                int px = x + (col * 3) / 2;
                int py = y + (row * 3) / 2;
                fill_rect(ov, px, py, 2, 2, fg);
            }
        }
    }
}

static void paint_cloud(wptt_overlay *ov)
{
    int y0, x0, max_cols, col, row, i, cw, ch;
    /* Max contrast on tiny LCD: black on yellow (light-on-light was unreadable). */
    uint16_t bg = rgb565(255, 220, 40);
    uint16_t fg = rgb565(0, 0, 0);
    uint16_t border = rgb565(20, 20, 20);
    uint16_t accent = rgb565(0, 0, 0);
    char line[64];
    const char *p;
    const char *src;

    if (!ov->fb)
        return;

    cloud_geom(ov, &x0, &y0, &cw, &ch);
    fill_rect(ov, x0, y0, cw, ch, bg);
    fill_rect(ov, x0, y0, cw, 2, border);
    fill_rect(ov, x0, y0 + ch - 2, cw, 2, border);
    fill_rect(ov, x0, y0, 2, ch, border);
    fill_rect(ov, x0 + cw - 2, y0, 2, ch, border);
    fill_rect(ov, x0 + 2, y0 + 2, cw - 4, 2, accent);

    max_cols = (cw - 8) / WPTT_FONT_W;
    if (max_cols > (int)sizeof(line) - 1)
        max_cols = (int)sizeof(line) - 1;

    src = ov->text[0] ? ov->text : "...";
    p = src;
    for (row = 0; row < WPTT_TEXT_ROWS && *p; row++) {
        col = 0;
        while (*p && *p != '\n' && col < max_cols)
            line[col++] = *p++;
        line[col] = '\0';
        if (*p == '\n')
            p++;
        for (i = 0; line[i]; i++)
            draw_char(ov, x0 + 4 + i * WPTT_FONT_W,
                      y0 + 4 + row * (WPTT_FONT_H + 1), line[i], fg);
    }
}

static void *refresh_thread(void *arg)
{
    wptt_overlay *ov = arg;
    while (1) {
        int stop, vis;
        pthread_mutex_lock(&ov->mu);
        stop = ov->stop_thread;
        vis = ov->visible;
        pthread_mutex_unlock(&ov->mu);
        if (stop)
            break;
        if (vis) {
            pthread_mutex_lock(&ov->mu);
            paint_cloud(ov);
            pthread_mutex_unlock(&ov->mu);
        }
        usleep(25000);
    }
    return NULL;
}

int wptt_overlay_create(wptt_overlay **out)
{
    wptt_overlay *ov;
    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;

    if (!out)
        return -1;
    ov = calloc(1, sizeof(*ov));
    if (!ov)
        return -1;
    pthread_mutex_init(&ov->mu, NULL);
    ov->fd = open("/dev/fb0", O_RDWR);
    if (ov->fd < 0) {
        free(ov);
        return -1;
    }
    if (ioctl(ov->fd, FBIOGET_FSCREENINFO, &finfo) < 0 ||
        ioctl(ov->fd, FBIOGET_VSCREENINFO, &vinfo) < 0) {
        close(ov->fd);
        free(ov);
        return -1;
    }
    ov->w = (int)vinfo.xres;
    ov->h = (int)vinfo.yres;
    ov->fb_bytes = finfo.smem_len;
    ov->fb = mmap(NULL, ov->fb_bytes, PROT_READ | PROT_WRITE, MAP_SHARED,
                  ov->fd, 0);
    if (ov->fb == MAP_FAILED) {
        close(ov->fd);
        free(ov);
        return -1;
    }
    fprintf(stderr, "whistle-ptt: overlay fbdev %dx%d cloud_h=%d\n", ov->w,
            ov->h, WPTT_CLOUD_H);
    fflush(stderr);
    *out = ov;
    return 0;
}

void wptt_overlay_destroy(wptt_overlay *ov)
{
    if (!ov)
        return;
    (void)wptt_overlay_hide(ov);
    free(ov->underlay);
    if (ov->fb && ov->fb != MAP_FAILED)
        munmap(ov->fb, ov->fb_bytes);
    if (ov->fd >= 0)
        close(ov->fd);
    pthread_mutex_destroy(&ov->mu);
    free(ov);
}

int wptt_overlay_show(wptt_overlay *ov)
{
    if (!ov)
        return -1;
    pthread_mutex_lock(&ov->mu);
    if (!ov->visible)
        save_underlay(ov);
    ov->visible = 1;
    paint_cloud(ov);
    if (!ov->thread_running) {
        ov->stop_thread = 0;
        if (pthread_create(&ov->thread, NULL, refresh_thread, ov) == 0)
            ov->thread_running = 1;
    }
    pthread_mutex_unlock(&ov->mu);
    return 0;
}

int wptt_overlay_set_text(wptt_overlay *ov, const char *utf8)
{
    char folded[512];
    char trunc[512];
    if (!ov)
        return -1;
    (void)wptt_utf8_fold_ascii(folded, sizeof(folded), utf8 ? utf8 : "");
    wptt_overlay_trunc_utf8(trunc, sizeof(trunc), folded);
    pthread_mutex_lock(&ov->mu);
    strncpy(ov->text, trunc, sizeof(ov->text) - 1);
    ov->text[sizeof(ov->text) - 1] = '\0';
    if (ov->visible)
        paint_cloud(ov);
    pthread_mutex_unlock(&ov->mu);
    return 0;
}

int wptt_overlay_hide(wptt_overlay *ov)
{
    if (!ov)
        return -1;
    pthread_mutex_lock(&ov->mu);
    ov->visible = 0;
    ov->text[0] = '\0';
    if (ov->thread_running) {
        ov->stop_thread = 1;
        pthread_mutex_unlock(&ov->mu);
        pthread_join(ov->thread, NULL);
        pthread_mutex_lock(&ov->mu);
        ov->thread_running = 0;
    }
    /* Put ZClaw pixels back — otherwise the cloud ghosts forever on fb0. */
    restore_underlay(ov);
    ov->underlay_saved = 0;
    pthread_mutex_unlock(&ov->mu);
    return 0;
}
