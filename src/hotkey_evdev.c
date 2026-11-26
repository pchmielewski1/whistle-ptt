/*
 * Global Ctrl+M PTT via Linux evdev.
 * Chord only: M alone (no Ctrl) does not fire. Tracks left/right Ctrl.
 *
 * Consume path: this module only observes /dev/input (no EVIOCGRAB). Grabbing
 * the board's single keyboard would risk breaking idle M-alone typing.
 * To keep focused clients from seeing Ctrl+M as CR/Enter, install the labwc
 * no-op bind in packaging/labwc-ctrl-m-consume.xml (see README).
 */
#include "whistle_ptt/hotkey.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef EVIOCGNAME
#include <sys/ioctl.h>
#endif

struct wptt_hotkey {
    wptt_hotkey_cb cb;
    void *user;
    int *fds;
    int n_fds;
    int ctrl_down;
    int m_down;
    int chord_active;
    atomic_int running;
    atomic_int stop_flag;
    pthread_t thread;
    int use_thread;
};

static int is_event_device(const struct dirent *d)
{
    return d->d_name[0] == 'e' && strncmp(d->d_name, "event", 5) == 0;
}

static int open_all_event_fds(int **fds_out, int *n_out)
{
    DIR *dir;
    struct dirent *ent;
    int *fds = NULL;
    int n = 0;
    int cap = 0;

    dir = opendir("/dev/input");
    if (!dir)
        return -1;

    while ((ent = readdir(dir)) != NULL) {
        char path[512];
        int fd;
        if (!is_event_device(ent))
            continue;
        snprintf(path, sizeof(path), "/dev/input/%s", ent->d_name);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        if (n == cap) {
            int ncap = cap ? cap * 2 : 8;
            int *nfds = (int *)realloc(fds, (size_t)ncap * sizeof(int));
            if (!nfds) {
                close(fd);
                continue;
            }
            fds = nfds;
            cap = ncap;
        }
        fds[n++] = fd;
    }
    closedir(dir);

    *fds_out = fds;
    *n_out = n;
    return 0;
}

static void handle_key(wptt_hotkey *hk, int code, int value)
{
    int down = (value != 0); /* 1=press, 2=repeat → treat as down */

    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) {
        if (down)
            hk->ctrl_down = 1;
        else {
            /* Only clear if neither Ctrl is conceptually held — we track
             * a single ctrl_down flag; release of either clears. Good enough
             * for PTT chord. */
            hk->ctrl_down = 0;
            if (hk->chord_active) {
                hk->chord_active = 0;
                if (hk->cb)
                    hk->cb(0, hk->user);
            }
        }
        return;
    }

    if (code != KEY_M)
        return;

    hk->m_down = down ? 1 : 0;

    if (down) {
        /* Chord only — M alone must not start PTT. */
        if (hk->ctrl_down && !hk->chord_active) {
            hk->chord_active = 1;
            if (hk->cb)
                hk->cb(1, hk->user);
        }
    } else {
        if (hk->chord_active) {
            hk->chord_active = 0;
            if (hk->cb)
                hk->cb(0, hk->user);
        }
    }
}

static void drain_fd(wptt_hotkey *hk, int fd)
{
    struct input_event ev;
    ssize_t n;

    for (;;) {
        n = read(fd, &ev, sizeof(ev));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            break;
        }
        if ((size_t)n < sizeof(ev))
            break;
        if (ev.type == EV_KEY)
            handle_key(hk, ev.code, ev.value);
    }
}

int wptt_hotkey_poll(wptt_hotkey *hk)
{
    int i;
    if (!hk)
        return -1;
    for (i = 0; i < hk->n_fds; i++)
        drain_fd(hk, hk->fds[i]);
    return 0;
}

static void *hotkey_thread(void *arg)
{
    wptt_hotkey *hk = (wptt_hotkey *)arg;
    while (!atomic_load(&hk->stop_flag)) {
        (void)wptt_hotkey_poll(hk);
        usleep(5000);
    }
    return NULL;
}

int wptt_hotkey_open(wptt_hotkey **out, wptt_hotkey_cb cb, void *user)
{
    wptt_hotkey *hk;

    if (!out || !cb)
        return -1;
    hk = (wptt_hotkey *)calloc(1, sizeof(*hk));
    if (!hk)
        return -1;
    hk->cb = cb;
    hk->user = user;
    if (open_all_event_fds(&hk->fds, &hk->n_fds) != 0) {
        /* Still allow create for hosts without /dev/input access. */
        hk->fds = NULL;
        hk->n_fds = 0;
    }
    *out = hk;
    return 0;
}

void wptt_hotkey_close(wptt_hotkey *hk)
{
    int i;
    if (!hk)
        return;
    (void)wptt_hotkey_stop(hk);
    for (i = 0; i < hk->n_fds; i++)
        close(hk->fds[i]);
    free(hk->fds);
    free(hk);
}

int wptt_hotkey_start(wptt_hotkey *hk)
{
    if (!hk || !hk->cb)
        return -1;
    if (atomic_load(&hk->running))
        return 0;
    atomic_store(&hk->stop_flag, 0);
    hk->use_thread = 1;
    if (pthread_create(&hk->thread, NULL, hotkey_thread, hk) != 0) {
        hk->use_thread = 0;
        return -1;
    }
    atomic_store(&hk->running, 1);
    return 0;
}

int wptt_hotkey_stop(wptt_hotkey *hk)
{
    if (!hk)
        return -1;
    if (!atomic_load(&hk->running))
        return 0;
    atomic_store(&hk->stop_flag, 1);
    if (hk->use_thread)
        pthread_join(hk->thread, NULL);
    atomic_store(&hk->running, 0);
    hk->use_thread = 0;
    if (hk->chord_active) {
        hk->chord_active = 0;
        if (hk->cb)
            hk->cb(0, hk->user);
    }
    return 0;
}
