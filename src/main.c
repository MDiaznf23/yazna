/* main.c — argumen, generasi config, event loop. */
#define _GNU_SOURCE
#include "yazna.h"
#include <dirent.h>
#include <libgen.h>
#include <limits.h>
#include <malloc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <unistd.h>

Stats g_stats;
Gen *g_gen;
bool g_quit, g_reload;
static bool g_lock_want;
static char cfg[PATH_MAX], cfg_dir[PATH_MAX];

/* ---------- generasi: satu lua_State + semua window/node/timer/proses-nya ---------- */

static void gen_free(Gen *g) {
    if (!g) return;
    proc_kill_gen(g);
    bus_drop_gen(g);
    paste_drop_gen(g);
    io_drop_gen(g);
    key_bind_drop(g);
    anim_drop_gen(g);
    while (g->wins) win_free(g->wins);
    for (int i = 0; i < g->cap; i++)        /* node yatim: dibuat tapi tak pernah dipasang */
        if (g->nodes[i]) {
            Node *n = g->nodes[i];
            while (n->parent) n = n->parent;
            node_free(n);
        }
    timer_del_gen(g);
    lua_close(g->L);
    free(g->nodes);
    free(g);
}

static const char *const FALLBACK =
    "yazna.panel{ height=26, bg='#7f1d1d', padding={0,10}, yazna.text{ text=..., fg='#ffffff', grow=1 } }";

/* err != NULL: jalankan panel darurat berisi pesan error */
static Gen *gen_load(const char *err) {
    Gen *g = calloc(1, sizeof *g);
    g->mem_limit = 64u << 20;
    g->fps = 60;
    g->ref_flush = g->ref_msg = g->ref_wm = g->ref_bus = g->ref_save = g->ref_lock = LUA_NOREF;
    if (!api_open(g)) { fprintf(stderr, "yazna: gagal membuka Lua\n"); exit(1); }
    lua_State *L = g->L;
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "path");
    lua_pushfstring(L, "%s/?.lua;%s/?/init.lua;%s", cfg_dir, cfg_dir, lua_tostring(L, -1));
    lua_setfield(L, -3, "path");
    lua_pop(L, 2);
    lua_pushstring(L, cfg_dir);
    lua_setglobal(L, "CONFIG_DIR");

    bool ok;
    if (g_lock_plain) ok = true;            /* pengunci polos: tanpa kode pengguna sama sekali */
    else if (err) {
        luaL_loadstring(L, FALLBACK);
        lua_pushfstring(L, "yazna: config error — %s", err);
        ok = lua_docall(g, 1, 0);
    } else if (luaL_loadfile(L, cfg)) {
        fprintf(stderr, "yazna: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
        ok = false;
    } else ok = lua_docall(g, 0, 0);
    if (ok) { x_push_wm(L, g->want_windows); ok = lua_callref(g, g->ref_wm, 1); }
    if (ok) ok = lua_callref(g, g->ref_flush, 0);
    if (ok) return g;
    gen_free(g);
    return NULL;
}

/* modul di subfolder (require "widget.tombol") juga memicu reload */
static int sig_fd, ino_fd;
static void watch_dirs(const char *dir, int depth) {
    char p[PATH_MAX];
    inotify_add_watch(ino_fd, dir, IN_CLOSE_WRITE | IN_MOVED_TO);
    DIR *d = depth < 3 ? opendir(dir) : NULL;
    if (!d) return;
    for (struct dirent *e; (e = readdir(d));)
        if (e->d_type == DT_DIR && e->d_name[0] != '.' && snprintf(p, sizeof p, "%s/%s", dir, e->d_name) < (int)sizeof p)
            watch_dirs(p, depth + 1);
    closedir(d);
}

/* Generasi baru dibangun LENGKAP dulu; bila gagal, yang lama tetap jalan. */
static void reload(void) {
    g_reload = false;
    x_monitors();
    bus_retry();
    if (g_lock) lock_resize();
    watch_dirs(cfg_dir, 0);
    if (g_gen) lua_callref(g_gen, g_gen->ref_save, 0);      /* y.persist: simpan sebelum dibaca lagi */
    Gen *old = g_gen, *g = g_lock_plain ? gen_load("-") : gen_load(NULL);
    if (!g && old) { fprintf(stderr, "yazna: reload dibatalkan, config lama tetap dipakai\n"); return; }
    if (!g && g_lock) { fprintf(stderr, "yazna lock: tampilan gagal dimuat, memakai tampilan polos\n"); g_lock_plain = true; g = gen_load("-"); }
    if (!g) g = gen_load("lihat stderr, lalu simpan ulang config.lua");
    if (!g) { g_quit = true; return; }
    g->live = true;
    g_gen = g;
    /* window baru bisa bertambah saat realize (callback), jadi jalan lewat list hidup */
    for (Win *w = g->wins; w; w = w->next) win_realize(w, old);
    tray_sync();                            /* pindahkan ikon sebelum panel lama dihancurkan */
    gen_free(old);
    key_bind_apply(g);
    if (g_lock) { lock_dirty(); lock_refresh(); lock_raise(); }
    malloc_trim(0);                         /* kembalikan sisa memori saat memuat font/config */
    X.wm_dirty = true;
    fprintf(stderr, "yazna: config dimuat (%s)\n", cfg);
}

/* ---------- sumber event ---------- */

static Timer *debounce;

static void on_x(void *ud) { (void)ud; x_pump(); }
static void on_signal(void *ud) {
    (void)ud;
    struct signalfd_siginfo si;
    while (read(sig_fd, &si, sizeof si) == sizeof si) {
        if (si.ssi_signo == SIGCHLD) proc_reap();
        else if (g_lock) continue;          /* sinyal tidak membuka kunci */
        else if (si.ssi_signo == SIGHUP || si.ssi_signo == SIGUSR1) g_reload = true;
        else g_quit = true;
    }
}
static void debounced(Timer *t) { (void)t; debounce = NULL; g_reload = true; }
static void on_inotify(void *ud) {
    (void)ud;
    char buf[4096] __attribute__((aligned(8)));
    ssize_t n;
    bool hit = false;
    while ((n = read(ino_fd, buf, sizeof buf)) > 0)
        for (char *p = buf; p < buf + n;) {
            struct inotify_event *e = (void *)p;
            size_t l = e->len ? strlen(e->name) : 0;
            if (l > 4 && !strcmp(e->name + l - 4, ".lua")) hit = true;
            p += sizeof *e + e->len;
        }
    if (!hit) return;
    timer_del(debounce);                    /* editor menulis file dalam beberapa langkah */
    debounce = timer_add(120, false, false, debounced, NULL);
}

static void usage(void) {
    puts("yazna " YAZNA_VERSION " — UI desktop X11 dengan Lua\n\n"
         "  yazna [-c config.lua]     jalankan\n"
         "  yazna msg <nama> [arg]    kirim perintah (bawaan: reload, quit, stats)\n"
         "  yazna lock [-c lock.lua]  kunci layar (tampilan bawaan bila lock.lua tidak ada)\n"
         "  yazna --version\n\n"
         "Config: -c, lalu $XDG_CONFIG_HOME/yazna/config.lua, lalu ./config.lua");
}

static bool find_config(const char *arg, const char *file) {
    char tmp[PATH_MAX];
    if (arg) snprintf(tmp, sizeof tmp, "%s", arg);
    else {
        const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
        if (x && *x) snprintf(tmp, sizeof tmp, "%s/yazna/%s", x, file);
        else snprintf(tmp, sizeof tmp, "%s/.config/yazna/%s", h ? h : "", file);
        if (access(tmp, R_OK)) strcpy(tmp, file);
    }
    if (!realpath(tmp, cfg) && g_lock_want) return false;
    if (!realpath(tmp, cfg)) { fprintf(stderr, "yazna: config tidak ditemukan: %s\n", tmp); return false; }
    strcpy(tmp, cfg);
    strcpy(cfg_dir, dirname(tmp));
    return true;
}

int main(int argc, char **argv) {
    const char *arg = NULL;
    if (argc > 1 && !strcmp(argv[1], "msg")) return ipc_send(argc - 2, argv + 2);
    if (argc > 1 && !strcmp(argv[1], "__pam")) return lock_pam_main();
    if (argc > 1 && !strcmp(argv[1], "lock")) { g_lock_want = true; argc--; argv++; }
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) arg = argv[++i];
        else if (!strcmp(argv[i], "--version")) { puts(YAZNA_VERSION); return 0; }
        else { usage(); return strcmp(argv[i], "--help") && strcmp(argv[i], "-h") ? 2 : 0; }
    }
    if (g_lock_want) {
        if (!find_config(arg, "lock.lua")) { g_lock_plain = true; strcpy(cfg_dir, "/"); }
        lock_launch();                      /* dari sini hanya proses pengunci yang lanjut */
    } else if (!find_config(arg, "config.lua")) return 1;
    mallopt(M_ARENA_MAX, 1);
    /* Tanpa ini glibc menaikkan sendiri batasnya setelah gambar besar pertama dilepas, lalu gambar
     * berikutnya (PNG 4K = 33 MB) ditaruh di heap dan memorinya tidak kembali ke sistem. */
    mallopt(M_MMAP_THRESHOLD, 256 * 1024);
    if (!x_init()) { fprintf(stderr, "yazna: tidak bisa terhubung ke X11 (DISPLAY=%s)\n", getenv("DISPLAY") ? getenv("DISPLAY") : ""); return 1; }
    loop_init();
    if (!g_lock && !ipc_serve()) { fprintf(stderr, "yazna: sudah berjalan di DISPLAY ini\n"); return 1; }

    sigset_t m;
    sigemptyset(&m);
    static const int sigs[] = { SIGINT, SIGTERM, SIGHUP, SIGUSR1, SIGCHLD };
    for (size_t i = 0; i < sizeof sigs / sizeof *sigs; i++) sigaddset(&m, sigs[i]);
    sigprocmask(SIG_BLOCK, &m, NULL);
    signal(SIGPIPE, SIG_IGN);
    sig_fd = signalfd(-1, &m, SFD_NONBLOCK | SFD_CLOEXEC);
    src_add(sig_fd, on_signal, NULL);
    ino_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (!g_lock) src_add(ino_fd, on_inotify, NULL);
    src_add(xcb_get_file_descriptor(X.c), on_x, NULL);

    if (g_lock) lock_setup();
    reload();
    while (!g_quit) {
        /* Reply sinkron bisa menarik event ke antrian xcb tanpa membangunkan
         * epoll, jadi antrian selalu dikuras sebelum tidur. */
        x_pump();
        if (g_reload) reload();
        if (g_quit) break;
        if (X.wm_dirty) {
            X.wm_dirty = false;
            x_push_wm(g_gen->L, g_gen->want_windows);
            lua_callref(g_gen, g_gen->ref_wm, 1);
        }
        bus_pump();
        if (g_lock) lock_refresh();
        lua_callref(g_gen, g_gen->ref_flush, 0);
        for (Win *w = g_gen->wins; w; w = w->next) win_update(w);
        tray_sync();
        for (Win *w = g_gen->wins; w; w = w->next) win_update(w);    /* ikon tray baru saja dipindah */
        anim_after_paint();
        xcb_flush(X.c);
        lua_callref(g_gen, g_gen->ref_flush, 0);     /* draw() kanvas bisa mengubah state */
        bool more = false;
        for (Win *w = g_gen->wins; w; w = w->next) more |= w->root && w->xid && (w->layout || !cairo_region_is_empty(w->dmg));
        if (more || x_pending() || g_quit || g_reload || X.wm_dirty) continue;
        loop_wait();
    }
    if (g_gen) lua_callref(g_gen, g_gen->ref_save, 0);
    int code = g_lock ? lock_exit() : 0;
    tray_stop();
    gen_free(g_gen);
    g_gen = NULL;
    bus_close();
    ipc_close();
    xcb_flush(X.c);
    xcb_disconnect(X.c);
    return code;
}
