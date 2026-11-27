/*
 * Wayland layer-shell live transcript cloud for 320×170 CardputerZero.
 * Truncation: 2 lines × 36 columns.
 */
#include "whistle_ptt/overlay.h"

#include <cairo/cairo.h>
#include <errno.h>
#include <fcntl.h>
#include <pango/pangocairo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#define WPTT_OVERLAY_MAX_LINES 2
#define WPTT_OVERLAY_MAX_COLS  36
/* Max UTF-8 bytes: 4 per column × cols × lines, plus newlines between lines, + NUL. */
#define WPTT_OVERLAY_TEXT_BYTES \
    (WPTT_OVERLAY_MAX_LINES * WPTT_OVERLAY_MAX_COLS * 4 + \
     (WPTT_OVERLAY_MAX_LINES - 1) + 1)
#define WPTT_CLOUD_W           300
#define WPTT_CLOUD_H           56

/* Defined in overlay_text.c */
size_t wptt_overlay_trunc_utf8(char *dst, size_t dst_cap, const char *src);

struct wptt_overlay {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct wl_buffer *buffer;
    void *shm_data;
    size_t shm_size;
    int shm_fd;
    int configured;
    int visible;
    int width;
    int height;
    char text[WPTT_OVERLAY_TEXT_BYTES];
};

/* --- Wayland helpers ----------------------------------------------------- */

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version)
{
    wptt_overlay *ov = data;
    (void)version;

    if (strcmp(interface, "wl_compositor") == 0) {
        ov->compositor = wl_registry_bind(registry, name,
                                          &wl_compositor_interface, 4);
    } else if (strcmp(interface, "wl_shm") == 0) {
        ov->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
        ov->layer_shell = wl_registry_bind(
            registry, name, &zwlr_layer_shell_v1_interface, 1);
    }
}

static void registry_global_remove(void *data, struct wl_registry *registry,
                                   uint32_t name)
{
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static int create_shm_file(size_t size)
{
    char name[] = "/tmp/whistle-ptt-ov-XXXXXX";
    int fd = mkstemp(name);
    if (fd < 0)
        return -1;
    unlink(name);
    if (ftruncate(fd, (off_t)size) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void draw_cloud(wptt_overlay *ov)
{
    cairo_surface_t *cs;
    cairo_t *cr;
    PangoLayout *layout;
    unsigned char *data;

    if (!ov->shm_data || ov->width <= 0 || ov->height <= 0)
        return;

    data = ov->shm_data;
    cs = cairo_image_surface_create_for_data(
        data, CAIRO_FORMAT_ARGB32, ov->width, ov->height, ov->width * 4);
    cr = cairo_create(cs);

    /* Soft dark cloud bubble */
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(cr, 0.12, 0.14, 0.18, 0.92);
    {
        double r = 12.0;
        double w = ov->width;
        double h = ov->height;
        cairo_new_path(cr);
        cairo_arc(cr, r, r, r, 3.14159, 1.5 * 3.14159);
        cairo_arc(cr, w - r, r, r, 1.5 * 3.14159, 0);
        cairo_arc(cr, w - r, h - r, r, 0, 0.5 * 3.14159);
        cairo_arc(cr, r, h - r, r, 0.5 * 3.14159, 3.14159);
        cairo_close_path(cr);
        cairo_fill(cr);
    }

    layout = pango_cairo_create_layout(cr);
    pango_layout_set_text(layout, ov->text, -1);
    pango_layout_set_width(layout, (ov->width - 16) * PANGO_SCALE);
    {
        PangoFontDescription *fd =
            pango_font_description_from_string("Sans 9");
        pango_layout_set_font_description(layout, fd);
        pango_font_description_free(fd);
    }
    cairo_set_source_rgba(cr, 0.95, 0.96, 0.98, 1.0);
    cairo_move_to(cr, 8, 8);
    pango_cairo_show_layout(cr, layout);

    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_destroy(cs);
}

static int ensure_buffer(wptt_overlay *ov)
{
    size_t stride;
    size_t size;
    struct wl_shm_pool *pool;

    if (ov->buffer)
        return 0;

    ov->width = WPTT_CLOUD_W;
    ov->height = WPTT_CLOUD_H;
    stride = (size_t)ov->width * 4;
    size = stride * (size_t)ov->height;
    ov->shm_fd = create_shm_file(size);
    if (ov->shm_fd < 0)
        return -1;
    ov->shm_data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
                        ov->shm_fd, 0);
    if (ov->shm_data == MAP_FAILED) {
        ov->shm_data = NULL;
        close(ov->shm_fd);
        ov->shm_fd = -1;
        return -1;
    }
    ov->shm_size = size;
    pool = wl_shm_create_pool(ov->shm, ov->shm_fd, (int32_t)size);
    if (!pool)
        return -1;
    ov->buffer = wl_shm_pool_create_buffer(pool, 0, ov->width, ov->height,
                                           (int32_t)stride,
                                           WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    return ov->buffer ? 0 : -1;
}

static void layer_surface_configure(void *data,
                                    struct zwlr_layer_surface_v1 *surface,
                                    uint32_t serial, uint32_t width,
                                    uint32_t height)
{
    wptt_overlay *ov = data;
    (void)width;
    (void)height;

    zwlr_layer_surface_v1_ack_configure(surface, serial);
    ov->configured = 1;
    if (ensure_buffer(ov) != 0)
        return;
    draw_cloud(ov);
    wl_surface_attach(ov->surface, ov->buffer, 0, 0);
    wl_surface_damage_buffer(ov->surface, 0, 0, ov->width, ov->height);
    wl_surface_commit(ov->surface);
}

static void layer_surface_closed(void *data,
                                 struct zwlr_layer_surface_v1 *surface)
{
    wptt_overlay *ov = data;
    (void)surface;
    ov->visible = 0;
    ov->configured = 0;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_surface_configure,
    .closed = layer_surface_closed,
};

static void teardown_surface(wptt_overlay *ov)
{
    if (ov->layer_surface) {
        zwlr_layer_surface_v1_destroy(ov->layer_surface);
        ov->layer_surface = NULL;
    }
    if (ov->surface) {
        wl_surface_destroy(ov->surface);
        ov->surface = NULL;
    }
    if (ov->buffer) {
        wl_buffer_destroy(ov->buffer);
        ov->buffer = NULL;
    }
    if (ov->shm_data) {
        munmap(ov->shm_data, ov->shm_size);
        ov->shm_data = NULL;
        ov->shm_size = 0;
    }
    if (ov->shm_fd >= 0) {
        close(ov->shm_fd);
        ov->shm_fd = -1;
    }
    ov->configured = 0;
    ov->visible = 0;
}

static int connect_display(wptt_overlay *ov)
{
    if (ov->display)
        return 0;

    ov->display = wl_display_connect(NULL);
    if (!ov->display)
        return -1;

    ov->registry = wl_display_get_registry(ov->display);
    wl_registry_add_listener(ov->registry, &registry_listener, ov);
    wl_display_roundtrip(ov->display);

    if (!ov->compositor || !ov->shm || !ov->layer_shell)
        return -1;
    return 0;
}

/* --- public API ---------------------------------------------------------- */

int wptt_overlay_create(wptt_overlay **out)
{
    wptt_overlay *ov;

    if (!out)
        return -1;
    ov = calloc(1, sizeof(*ov));
    if (!ov)
        return -1;
    ov->shm_fd = -1;
    ov->text[0] = '\0';
    /* Lazy-connect on show so unit tests can link without a compositor. */
    *out = ov;
    return 0;
}

void wptt_overlay_destroy(wptt_overlay *ov)
{
    if (!ov)
        return;
    teardown_surface(ov);
    if (ov->layer_shell)
        zwlr_layer_shell_v1_destroy(ov->layer_shell);
    if (ov->shm)
        wl_shm_destroy(ov->shm);
    if (ov->compositor)
        wl_compositor_destroy(ov->compositor);
    if (ov->registry)
        wl_registry_destroy(ov->registry);
    if (ov->display)
        wl_display_disconnect(ov->display);
    free(ov);
}

int wptt_overlay_show(wptt_overlay *ov)
{
    if (!ov)
        return -1;
    if (connect_display(ov) != 0)
        return -1;
    if (ov->visible)
        return 0;

    ov->surface = wl_compositor_create_surface(ov->compositor);
    if (!ov->surface)
        return -1;

    ov->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        ov->layer_shell, ov->surface, NULL,
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "whistle-ptt");
    if (!ov->layer_surface)
        return -1;

    zwlr_layer_surface_v1_add_listener(ov->layer_surface, &layer_listener, ov);
    zwlr_layer_surface_v1_set_size(ov->layer_surface, WPTT_CLOUD_W,
                                   WPTT_CLOUD_H);
    zwlr_layer_surface_v1_set_anchor(
        ov->layer_surface,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_margin(ov->layer_surface, 0, 10, 8, 10);
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        ov->layer_surface,
        ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);

    wl_surface_commit(ov->surface);
    ov->visible = 1;

    /*
     * labwc/wlroots delivers layer-surface configure asynchronously. A single
     * roundtrip often returns before configure — then set_text no-ops forever
     * (!configured). Dispatch until configured or timeout.
     */
    {
        int i;
        for (i = 0; i < 50 && !ov->configured; i++) {
            if (wl_display_dispatch(ov->display) == -1)
                break;
        }
    }
    if (!ov->configured) {
        fprintf(stderr,
                "whistle-ptt: overlay configure timeout (cloud may be blank)\n");
        fflush(stderr);
        return -1;
    }
    return 0;
}

int wptt_overlay_set_text(wptt_overlay *ov, const char *utf8)
{
    if (!ov)
        return -1;

    wptt_overlay_trunc_utf8(ov->text, sizeof(ov->text), utf8);

    if (!ov->visible)
        return 0;
    if (!ov->configured || !ov->buffer)
        return 0;

    draw_cloud(ov);
    wl_surface_attach(ov->surface, ov->buffer, 0, 0);
    wl_surface_damage_buffer(ov->surface, 0, 0, ov->width, ov->height);
    wl_surface_commit(ov->surface);
    if (ov->display)
        wl_display_flush(ov->display);
    return 0;
}

int wptt_overlay_hide(wptt_overlay *ov)
{
    if (!ov)
        return -1;
    teardown_surface(ov);
    if (ov->display)
        wl_display_flush(ov->display);
    return 0;
}
