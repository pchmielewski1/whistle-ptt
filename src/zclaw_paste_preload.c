/*
 * LD_PRELOAD into ZClaw: Unix socket → paste UTF-8 into the compose dialog.
 *
 * ZClaw's key router only inserts text on KeyPhase::Pressed (see
 * zclaw_key_router.cpp). Official cp0_keyboard_inject_text() pushes RELEASED
 * items, so they are consumed but never inserted. We push PRESSED key_items
 * with utf8 set via cp0_keyboard_queue_push instead.
 *
 * Socket: $XDG_RUNTIME_DIR/wptt-zclaw-paste.sock
 */
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

/* Mirror keyboard_input.h (must stay layout-compatible). */
#define KBD_KEY_RELEASED 0
#define KBD_KEY_PRESSED 1
#define KBD_INPUT_CONTEXT_TEXT 1

struct key_item {
    uint32_t key_code;
    uint32_t keysym;
    uint32_t codepoint;
    uint32_t mods;
    int key_state;
    char sym_name[65];
    char utf8[16];
    char flage;
    uint32_t semantic_key;
    int input_context;
    void *stqe_next; /* STAILQ_ENTRY */
};

typedef int (*queue_push_fn)(const struct key_item *item);
typedef void (*wake_fn)(void);
typedef int (*get_ctx_fn)(void);

static queue_push_fn g_push;
static wake_fn g_wake;
static get_ctx_fn g_get_ctx;
static char g_sock_path[108];

static uintptr_t maps_base_for_exe(void)
{
    FILE *f;
    char line[512];
    char exe[512];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n < 0)
        return 0;
    exe[n] = '\0';
    f = fopen("/proc/self/maps", "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f)) {
        unsigned long start = 0, offset = 0;
        char perms[8];
        if (sscanf(line, "%lx-%*x %7s %lx", &start, perms, &offset) < 3)
            continue;
        if (perms[2] != 'x' || offset != 0)
            continue;
        if (!strstr(line, exe) && !strstr(line, "ZClaw"))
            continue;
        fclose(f);
        return (uintptr_t)start;
    }
    fclose(f);
    return 0;
}

static void *elf_sym_addr(const char *name)
{
    int fd = open("/proc/self/exe", O_RDONLY);
    struct stat st;
    uint8_t *map;
    Elf64_Ehdr *eh;
    Elf64_Shdr *sh;
    const char *shstr, *strtab = NULL;
    Elf64_Sym *sym = NULL;
    size_t nsym = 0, i, j;
    uintptr_t base;
    void *addr = NULL;

    if (fd < 0)
        return NULL;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(Elf64_Ehdr)) {
        close(fd);
        return NULL;
    }
    map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED)
        return NULL;
    eh = (Elf64_Ehdr *)map;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64) {
        munmap(map, (size_t)st.st_size);
        return NULL;
    }
    sh = (Elf64_Shdr *)(map + eh->e_shoff);
    shstr = (const char *)(map + sh[eh->e_shstrndx].sh_offset);
    for (i = 0; i < eh->e_shnum; i++) {
        const char *nm = shstr + sh[i].sh_name;
        if (strcmp(nm, ".symtab") == 0) {
            sym = (Elf64_Sym *)(map + sh[i].sh_offset);
            nsym = sh[i].sh_size / sizeof(Elf64_Sym);
        } else if (strcmp(nm, ".strtab") == 0) {
            strtab = (const char *)(map + sh[i].sh_offset);
        }
    }
    base = maps_base_for_exe();
    if (sym && strtab && base) {
        for (j = 0; j < nsym; j++) {
            if (ELF64_ST_TYPE(sym[j].st_info) != STT_FUNC)
                continue;
            if (strcmp(strtab + sym[j].st_name, name) != 0)
                continue;
            addr = (void *)(base + (uintptr_t)sym[j].st_value);
            break;
        }
    }
    munmap(map, (size_t)st.st_size);
    return addr;
}

static void resolve_syms(void)
{
    if (!g_push)
        g_push = (queue_push_fn)elf_sym_addr("cp0_keyboard_queue_push");
    if (!g_wake)
        g_wake = (wake_fn)elf_sym_addr("cp0_lvgl_wake");
    if (!g_get_ctx)
        g_get_ctx = (get_ctx_fn)elf_sym_addr("cp0_keyboard_get_input_context");
}

static int utf8_next(const char *s, char *out, size_t out_cap, size_t *advance)
{
    unsigned char c;
    size_t n = 1;
    if (!s || !s[0] || !out || out_cap < 2)
        return -1;
    c = (unsigned char)s[0];
    if (c < 0x80)
        n = 1;
    else if ((c & 0xE0) == 0xC0)
        n = 2;
    else if ((c & 0xF0) == 0xE0)
        n = 3;
    else if ((c & 0xF8) == 0xF0)
        n = 4;
    else
        return -1;
    if (n >= out_cap)
        return -1;
    memcpy(out, s, n);
    out[n] = '\0';
    *advance = n;
    return 0;
}

static void push_item(const struct key_item *item)
{
    if (g_push)
        (void)g_push(item);
}

static void open_chat_input_if_needed(void)
{
    struct key_item enter;
    int ctx = g_get_ctx ? g_get_ctx() : -1;
    if (ctx == KBD_INPUT_CONTEXT_TEXT)
        return;
    memset(&enter, 0, sizeof(enter));
    enter.key_code = KEY_ENTER;
    enter.semantic_key = KEY_ENTER;
    enter.key_state = KBD_KEY_RELEASED;
    snprintf(enter.sym_name, sizeof(enter.sym_name), "Return");
    push_item(&enter);
    if (g_wake)
        g_wake();
    /* Let LVGL open the dialog before PRESSED text arrives. */
    usleep(80000);
}

static void paste_utf8_pressed(const char *utf8)
{
    const char *p = utf8;
    size_t n = 0;

    resolve_syms();
    if (!g_push) {
        fprintf(stderr, "wptt-zclaw-paste: queue_push unresolved\n");
        fflush(stderr);
        return;
    }

    open_chat_input_if_needed();

    while (*p) {
        struct key_item item;
        char ch[8];
        size_t adv = 0;
        if (utf8_next(p, ch, sizeof(ch), &adv) != 0) {
            p++;
            continue;
        }
        if ((unsigned char)ch[0] < 0x20)
            goto next;
        memset(&item, 0, sizeof(item));
        item.key_state = KBD_KEY_PRESSED;
        item.input_context = KBD_INPUT_CONTEXT_TEXT;
        snprintf(item.sym_name, sizeof(item.sym_name), "WPTT_TEXT");
        memcpy(item.utf8, ch, adv + 1);
        push_item(&item);
        n++;
    next:
        p += adv;
    }
    if (g_wake)
        g_wake();
    fprintf(stderr, "wptt-zclaw-paste: queued %zu PRESSED utf8 glyphs\n", n);
    fflush(stderr);
}

static void handle_client(int cfd)
{
    char buf[4096];
    ssize_t n;
    size_t total = 0;

    while (total < sizeof(buf) - 1) {
        n = read(cfd, buf + total, sizeof(buf) - 1 - total);
        if (n <= 0)
            break;
        total += (size_t)n;
        if (memchr(buf, '\0', total) || (total > 0 && buf[total - 1] == '\n'))
            break;
    }
    if (total == 0)
        return;
    while (total > 0 && (buf[total - 1] == '\n' || buf[total - 1] == '\r'))
        total--;
    buf[total] = '\0';
    paste_utf8_pressed(buf);
}

static void *server_thread(void *arg)
{
    int sfd;
    struct sockaddr_un addr;

    (void)arg;
    resolve_syms();
    if (!g_push) {
        fprintf(stderr, "wptt-zclaw-paste: cp0_keyboard_queue_push not found\n");
        fflush(stderr);
        return NULL;
    }

    unlink(g_sock_path);
    sfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sfd < 0)
        return NULL;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, g_sock_path, sizeof(addr.sun_path) - 1);
    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(sfd);
        return NULL;
    }
    (void)chmod(g_sock_path, 0600);
    if (listen(sfd, 2) != 0) {
        close(sfd);
        unlink(g_sock_path);
        return NULL;
    }
    fprintf(stderr, "wptt-zclaw-paste: listening on %s (push=%p)\n", g_sock_path,
            (void *)g_push);
    fflush(stderr);

    for (;;) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        handle_client(cfd);
        close(cfd);
    }
    close(sfd);
    unlink(g_sock_path);
    return NULL;
}

__attribute__((constructor)) static void wptt_zclaw_paste_init(void)
{
    pthread_t th;
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (runtime && runtime[0])
        snprintf(g_sock_path, sizeof(g_sock_path), "%s/wptt-zclaw-paste.sock",
                 runtime);
    else
        snprintf(g_sock_path, sizeof(g_sock_path), "/tmp/wptt-zclaw-paste.sock");
    if (pthread_create(&th, NULL, server_thread, NULL) == 0)
        pthread_detach(th);
}
