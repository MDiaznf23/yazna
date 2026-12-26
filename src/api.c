/* api.c — fungsi C yang dilihat Lua (tabel _c). Sengaja tipis: semua logika
 * reaktif & widget ada di runtime/yazna.lua yang ditanam ke dalam binary. */
#include "yazna.h"
#include <malloc.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* Modul Lua ditanam ke binary. Hanya "yazna" yang selalu dimuat; lainnya saat
 * pertama dipakai, jadi config sederhana tidak menanggung biaya D-Bus dkk. */
#define EMBED(n) __asm__(".section .rodata\n.global rt_" #n "\n.global rt_" #n "_end\n" \
    "rt_" #n ": .incbin \"runtime/" #n ".lua\"\nrt_" #n "_end: .byte 0\n.text\n"); \
    extern const char rt_##n[], rt_##n##_end[];
#define MODULES(X) X(yazna) X(extra) X(json) X(i3) X(apps) X(dbus) X(notify) X(media) X(audio) X(preview)
MODULES(EMBED)

static int load_module(lua_State *L, const char *name) {
#define M(n) if (!strcmp(name, #n)) return luaL_loadbuffer(L, rt_##n, rt_##n##_end - rt_##n, "=" #n ".lua");
    MODULES(M)
#undef M
    lua_pushfstring(L, "modul '%s' tidak ada", name);
    return 1;
}

/* Gen dibawa sebagai upvalue ke setiap fungsi */
#define GEN Gen *g = lua_touserdata(L, lua_upvalueindex(1))

static Node *arg_node(lua_State *L, Gen *g, int i) { return node_get(g, luaL_checknumber(L, i)); }

static int traceback(lua_State *L) {
    if (!lua_isstring(L, 1)) return 1;
    luaL_traceback(L, L, lua_tostring(L, 1), 1);
    return 1;
}

/* Callback yang berputar tanpa henti akan membekukan UI, padahal popup mungkin
 * sedang memegang keyboard. Setelah 3 detik dihentikan dengan error biasa. */
static double call_start;
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void watchdog(lua_State *L, lua_Debug *d) {
    (void)d;
    if (mono() - call_start < (g_lock ? 1 : 3)) return;
    call_start = mono();
    /* layar kunci yang macet tidak boleh menahan pengguna di luar */
    if (g_lock) g_lock_plain = g_reload = true;
    luaL_error(L, "dihentikan: berjalan terlalu lama");
}

bool lua_docall(Gen *g, int nargs, int nret) {
    lua_State *L = g->L;
    if (!g->guard) call_start = mono();
    int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, traceback);
    lua_insert(L, base);
    g->guard++;
    int e = lua_pcall(L, nargs, nret, base);
    g->guard--;
    lua_remove(L, base);
    if (!e) return true;
    const char *m = lua_tostring(L, -1);
    fprintf(stderr, "yazna: lua: %s\n", m ? m : "(error tanpa pesan)");
    lua_pop(L, 1);
    /* batas memori tersentuh: kumpulkan sampahnya sekarang, supaya callback
     * berikutnya mulai dengan ruang kosong */
    if (e == LUA_ERRMEM) lua_gc(L, LUA_GCCOLLECT, 0);
    return false;
}

bool lua_callref(Gen *g, int ref, int nargs) {
    lua_rawgeti(g->L, LUA_REGISTRYINDEX, ref);
    lua_insert(g->L, -nargs - 1);
    return lua_docall(g, nargs, 0);
}

/* ---------- node ---------- */
static int c_node(lua_State *L) {
    GEN;
    Node *n = node_new(g, luaL_checkint(L, 1));
    if (!n) return luaL_error(L, "terlalu banyak node");
    lua_pushnumber(L, node_id(n));
    return 1;
}
/* node yang sudah mati diabaikan diam-diam: efek lama tidak boleh crash */
static int c_set(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    if (n) node_set(L, n, luaL_checkstring(L, 2), 3);
    return 0;
}
static int c_add(lua_State *L) {
    GEN; Node *p = arg_node(L, g, 1), *c = arg_node(L, g, 2);
    if (p && c) node_append(p, c);
    return 0;
}
static int c_free(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    if (n) node_free(n);
    return 0;
}
static int c_on(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    int ev = luaL_checkint(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    if (!n || ev < 0 || ev >= EV_N) return 0;
    luaL_unref(L, LUA_REGISTRYINDEX, n->ev[ev]);
    lua_settop(L, 3);
    n->ev[ev] = luaL_ref(L, LUA_REGISTRYINDEX);
    return 0;
}

/* ---------- window ---------- */
static int opt_int(lua_State *L, const char *k, int def) {
    lua_getfield(L, 1, k);
    int v = lua_isnumber(L, -1) ? (int)lua_tonumber(L, -1) : lua_isboolean(L, -1) ? lua_toboolean(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
static int c_window(lua_State *L) {
    GEN;
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "root");
    Node *r = node_get(g, luaL_checknumber(L, -1));
    lua_pop(L, 1);
    if (!r || r->win || r->parent) return luaL_error(L, "isi window harus node yang belum dipakai");
    if (g_lock && opt_int(L, "kind", W_PANEL) != W_LOCK) return luaL_error(L, "saat terkunci hanya yazna.lock_screen yang bisa dipakai");
    Win *w = win_new(g, opt_int(L, "kind", W_PANEL));
    w->edge = opt_int(L, "edge", 0) & 3;
    w->mon = opt_int(L, "monitor", 1) - 1;
    if (w->mon < 0 || w->mon >= X.nmon) w->mon = 0;
    w->size = opt_int(L, "size", 0);
    w->reserve = opt_int(L, "reserve", -1);
    w->below = opt_int(L, "below", 0);
    w->grab = opt_int(L, "grab", 0);
    w->ax = opt_int(L, "ax", 1); w->ay = opt_int(L, "ay", 1);
    static const char *const mk[] = { "mt", "mr", "mb", "ml" };
    for (int i = 0; i < 4; i++) w->margin[i] = opt_int(L, mk[i], 0);
    w->arx = opt_int(L, "arx", 0); w->ary = opt_int(L, "ary", 0);
    w->arw = opt_int(L, "arw", 0); w->arh = opt_int(L, "arh", 0);
    w->kbd = opt_int(L, "keyboard", 0);
    w->keys = opt_int(L, "keys", 0);
    w->side = opt_int(L, "side", E_BOTTOM) & 3;
    w->through = opt_int(L, "click_through", 0);
    w->resizable = opt_int(L, "resizable", 0);
    lua_getfield(L, 1, "title"); if (lua_isstring(L, -1)) w->title = strdup(lua_tostring(L, -1)); lua_pop(L, 1);
    lua_getfield(L, 1, "class"); if (lua_isstring(L, -1)) w->cls = strdup(lua_tostring(L, -1)); lua_pop(L, 1);
    if (w->kind == W_LOCK && !g_lock) w->kind = W_FLOAT;
    lua_getfield(L, 1, "on_key");
    if (lua_isfunction(L, -1)) w->key_ref = luaL_ref(L, LUA_REGISTRYINDEX); else lua_pop(L, 1);
    lua_getfield(L, 1, "on_close");
    if (lua_isfunction(L, -1)) w->close_ref = luaL_ref(L, LUA_REGISTRYINDEX); else lua_pop(L, 1);
    w->root = r; r->win = w;
    if (g->live) win_realize(w, NULL);      /* saat config dimuat, ditunda sampai commit */
    lua_pushinteger(L, w->id);
    return 1;
}
static int c_window_free(lua_State *L) {
    GEN; Win *w = win_by_id(g, luaL_checkint(L, 1));
    if (g->drawing) return luaL_error(L, "window tidak bisa ditutup dari dalam draw()");
    if (w) win_free(w);
    return 0;
}
/* kotak node dalam koordinat root */
static int c_rect(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    Win *w = n ? node_win(n) : NULL;
    if (!w || !w->xid) return 0;
    xcb_translate_coordinates_reply_t *r = xcb_translate_coordinates_reply(X.c,
        xcb_translate_coordinates(X.c, w->xid, X.scr->root, n->x, n->y), NULL);
    lua_pushinteger(L, r ? r->dst_x : w->x + n->x);
    lua_pushinteger(L, r ? r->dst_y : w->y + n->y);
    free(r);
    lua_pushinteger(L, n->w); lua_pushinteger(L, n->h);
    lua_pushinteger(L, w->id);
    return 5;
}
static int c_monitors(lua_State *L) {
    lua_newtable(L);
    for (int i = 0; i < X.nmon; i++) {
        Mon *m = &X.mon[i];
        lua_newtable(L);
#define F(k, v) lua_pushinteger(L, v); lua_setfield(L, -2, k)
        F("index", i + 1); F("x", m->x); F("y", m->y); F("width", m->w); F("height", m->h);
#undef F
        lua_pushstring(L, m->name); lua_setfield(L, -2, "name");
        lua_pushboolean(L, m->primary); lua_setfield(L, -2, "primary");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

/* ---------- timer & proses ---------- */
static void lua_timer(Timer *t) {
    if (t->gen) lua_callref(t->gen, t->ref, 0);
}
static int c_timer(lua_State *L) {              /* (ms, fn, repeat, aligned) -> id */
    GEN;
    double ms = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 4);
    Timer *t = timer_add(ms, lua_toboolean(L, 3), lua_toboolean(L, 4), lua_timer, NULL);
    t->gen = g;
    lua_pushvalue(L, 2);
    t->ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushinteger(L, t->id);
    return 1;
}
static int c_cancel(lua_State *L) { timer_del(timer_find(luaL_checkint(L, 1))); return 0; }
static int c_spawn(lua_State *L) {              /* (cmd, fn, per_baris) */
    GEN;
    const char *cmd = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    bool lines = lua_toboolean(L, 3);           /* baca sebelum push: indeks 3 bisa kosong */
    lua_pushvalue(L, 2);
    proc_start(g, cmd, luaL_ref(L, LUA_REGISTRYINDEX), lines);
    return 0;
}
static int c_exec(lua_State *L) { proc_exec(luaL_checkstring(L, 1)); return 0; }

/* baca file kecil (/proc, /sys) tanpa buffer stdio dan tanpa fork */
static int c_read(lua_State *L) {
    GEN;
    int fd = open(luaL_checkstring(L, 1), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return 0;
    /* /proc selesai dalam satu read; file biasa dibaca utuh sampai 4 MiB */
    char buf[8192];
    ssize_t n = read(fd, buf, sizeof buf);
    if (n < (ssize_t)sizeof buf) {
        close(fd);
        if (n < 0) return 0;
        lua_pushlstring(L, buf, n);
        return 1;
    }
    size_t len = n, cap = 65536;
    char *b = malloc(cap);
    memcpy(b, buf, n);
    while (len < 4u << 20 && (n = read(fd, b + len, cap - len)) > 0)
        if ((len += n) == cap) b = realloc(b, cap *= 2);
    close(fd);
    g->guard--;                                 /* jangan bocorkan b lewat error memori */
    lua_pushlstring(L, b, len);
    g->guard++;
    free(b);
    return 1;
}

/* ---------- lain-lain ---------- */
static int c_desktop(lua_State *L) {
    x_root_msg(X.scr->root, X.atom[A_NET_CURRENT_DESKTOP], luaL_checkint(L, 1) - 1, XCB_CURRENT_TIME);
    return 0;
}
static int c_capture(lua_State *L) { GEN; Win *w = win_by_id(g, luaL_checkint(L, 1)); if (w) w->capture = lua_toboolean(L, 2); return 0; }
static int c_title(lua_State *L) { GEN; Win *w = win_by_id(g, luaL_checkint(L, 1)); if (w) win_title(w, luaL_checkstring(L, 2)); return 0; }
static int c_want_windows(lua_State *L) { (void)L; GEN; g->want_windows = true; X.wm_dirty = true; return 0; }
static int c_win_action(lua_State *L) {         /* (id, "focus" | "close" | "minimize" | "move", desktop) */
    static const char *const o[] = { "focus", "close", "minimize", "move", NULL };
    xcb_window_t w = (xcb_window_t)luaL_checknumber(L, 1);
    switch (luaL_checkoption(L, 2, NULL, o)) {
    case 0: x_root_msg(w, X.atom[A_NET_ACTIVE_WINDOW], 2, XCB_CURRENT_TIME); break;   /* 2 = permintaan dari pager */
    case 1: x_root_msg(w, X.atom[A_NET_CLOSE_WINDOW], XCB_CURRENT_TIME, 2); break;
    case 2: x_root_msg(w, X.atom[AWM_CHANGE_STATE], 3, 0); break;
    case 3: x_root_msg(w, X.atom[A_NET_WM_DESKTOP], luaL_checkint(L, 3) - 1, 2); break;
    }
    return 0;
}
static int c_preview_start(lua_State *L) { (void)L; preview_start(); return 0; }
static int c_preview_has(lua_State *L) { lua_pushboolean(L, preview_has((xcb_window_t)luaL_checknumber(L, 1))); return 1; }

static int c_bind(lua_State *L) {
    GEN;
    const char *s = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    if (g_lock) luaL_unref(L, LUA_REGISTRYINDEX, ref); else key_bind(g, s, ref);
    return 0;
}
static int c_exe(lua_State *L) {                /* path binary ini, untuk memanggil `lock` tanpa bergantung PATH */
    char p[4096];
    ssize_t n = readlink("/proc/self/exe", p, sizeof p);
    lua_pushlstring(L, p, n > 0 ? n : 0);
    return 1;
}
static int c_locked(lua_State *L) { lua_pushboolean(L, g_lock); return 1; }
static int c_fps(lua_State *L) { GEN; lua_pushinteger(L, g->fps); return 1; }

static int c_hooks(lua_State *L) {
    GEN;
    lua_settop(L, 5);                       /* flush, wm, msg, save, lock */
    g->ref_lock = luaL_ref(L, LUA_REGISTRYINDEX);
    g->ref_save = luaL_ref(L, LUA_REGISTRYINDEX);
    g->ref_msg = luaL_ref(L, LUA_REGISTRYINDEX);
    g->ref_wm = luaL_ref(L, LUA_REGISTRYINDEX);
    g->ref_flush = luaL_ref(L, LUA_REGISTRYINDEX);
    return 0;
}
static int c_config(lua_State *L) {
    GEN;
    const char *k = luaL_checkstring(L, 1);
    double v = luaL_checknumber(L, 2);
    if (!strcmp(k, "fps")) g->fps = v < 1 ? 1 : v > 240 ? 240 : v;
    else if (!strcmp(k, "memory_limit")) g->mem_limit = (v < 4 ? 4 : v) * 1024 * 1024;
    return 0;
}
static int c_stats(lua_State *L) {
    GEN;
    lua_newtable(L);
#define F(k, v) lua_pushnumber(L, (double)(v)); lua_setfield(L, -2, k)
    F("lua_kb", g->mem / 1024); F("nodes", g->count); F("frames", g_stats.frames);
    F("pixels", g_stats.pixels); F("wakeups", g_stats.wakeups); F("animations", anim_count());
#undef F
    return 1;
}
static int c_bus_hook(lua_State *L) { GEN; lua_settop(L, 1); g->ref_bus = luaL_ref(L, LUA_REGISTRYINDEX); return 0; }
static int c_module(lua_State *L) {
    if (load_module(L, luaL_checkstring(L, 1))) return lua_error(L);
    return 1;
}
static int c_paste(lua_State *L) {              /* (id_window, fn) */
    GEN; Win *w = win_by_id(g, luaL_checkint(L, 1));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!w || !w->xid) return 0;
    lua_settop(L, 2);
    paste_request(g, w->xid, luaL_ref(L, LUA_REGISTRYINDEX));
    return 0;
}
/* (id, lebar, tinggi, stride, kanal, data) */
static int c_pixels(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    size_t len;
    const char *d = luaL_checklstring(L, 6, &len);
    if (!n || n->type != N_IMAGE) return 0;
    if (n->img) cairo_surface_destroy(n->img);
    n->img = image_pixels((const unsigned char *)d, len, luaL_checkint(L, 2), luaL_checkint(L, 3),
        luaL_checkint(L, 4), luaL_checkint(L, 5), n->p[P_W], n->p[P_H]);
    free(n->src); n->src = NULL;
    n->imgdirty = false;
    n->tw = n->img ? cairo_image_surface_get_width(n->img) : 0;
    n->th = n->img ? cairo_image_surface_get_height(n->img) : 0;
    Win *w = node_win(n);
    if (w) { w->layout = true; node_damage(n); }
    lua_pushboolean(L, n->img != NULL);
    return 1;
}

/* ---------- file ---------- */
static int c_list(lua_State *L) {               /* isi folder; nil bila tidak ada */
    DIR *d = opendir(luaL_checkstring(L, 1));
    if (!d) return 0;
    lua_newtable(L);
    int i = 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        lua_pushstring(L, e->d_name);
        lua_rawseti(L, -2, ++i);
    }
    closedir(d);
    return 1;
}
static int c_mtime(lua_State *L) {              /* nil bila tidak ada; juga dipakai untuk cek file */
    struct stat st;
    if (stat(luaL_checkstring(L, 1), &st)) return 0;
    lua_pushnumber(L, st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9);
    return 1;
}
static int c_write(lua_State *L) {              /* tulis atomik, folder induk dibuatkan */
    char p[4096], t[4104];
    size_t len;
    const char *s = luaL_checklstring(L, 2, &len);
    if (snprintf(p, sizeof p, "%s", luaL_checkstring(L, 1)) >= (int)sizeof p) return luaL_error(L, "path terlalu panjang");
    for (char *c = p + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(p, 0700); *c = '/'; }
    snprintf(t, sizeof t, "%s.tmp", p);
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    bool ok = fd >= 0 && write(fd, s, len) == (ssize_t)len;
    if (fd >= 0) close(fd);
    lua_pushboolean(L, ok && rename(t, p) == 0);
    return 1;
}

static int c_redraw(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    if (n && n->type == N_CANVAS) { n->imgdirty = true; node_damage(n); }
    return 0;
}
static int c_scroll(lua_State *L) { GEN; Node *n = arg_node(L, g, 1); lua_pushboolean(L, n && node_scroll(n, luaL_checknumber(L, 2))); return 1; }
static int c_reveal(lua_State *L) {
    GEN; Node *n = arg_node(L, g, 1);
    Win *w = n ? node_win(n) : NULL;
    if (w && w->xid) { if (w->layout) win_update(w); node_reveal(n); }
    return 0;
}

static int c_reload(lua_State *L) { (void)L; g_reload = true; return 0; }
static int c_quit(lua_State *L) { (void)L; g_quit = true; return 0; }

static const luaL_Reg funcs[] = {
    { "node", c_node }, { "set", c_set }, { "add", c_add }, { "free", c_free }, { "on", c_on },
    { "window", c_window }, { "window_free", c_window_free }, { "rect", c_rect }, { "preview_start", c_preview_start }, { "preview_has", c_preview_has }, { "monitors", c_monitors },
    { "timer", c_timer }, { "cancel", c_cancel }, { "spawn", c_spawn }, { "exec", c_exec }, { "read", c_read },
    { "desktop", c_desktop }, { "hooks", c_hooks }, { "config", c_config }, { "stats", c_stats },
    { "bus_call", bus_call }, { "bus_emit", bus_emit }, { "bus_match", bus_match }, { "bus_name", bus_name },
    { "title", c_title }, { "capture", c_capture }, { "want_windows", c_want_windows }, { "win_action", c_win_action }, { "bind", c_bind },
    { "locked", c_locked }, { "exe", c_exe }, { "fps", c_fps }, { "bus_hook", c_bus_hook }, { "module", c_module }, { "paste", c_paste }, { "pixels", c_pixels },
    { "redraw", c_redraw }, { "scroll", c_scroll }, { "reveal", c_reveal },
    { "list", c_list }, { "mtime", c_mtime }, { "write", c_write },
    { "reload", c_reload }, { "quit", c_quit }, { NULL, NULL }
};

/* Allocator berbatas: config yang bocor mendapat error "not enough memory" di
 * callback-nya sendiri, bukan menghabiskan RAM laptop. */
static void *lua_alloc(void *ud, void *p, size_t os, size_t ns) {
    Gen *g = ud;
    if (!p) os = 0;
    if (!ns) { free(p); g->mem -= os; return NULL; }
    /* hanya di dalam pcall: di luar itu error Lua akan mematikan proses */
    if (g->guard && ns > os && g->mem + (ns - os) > g->mem_limit) return NULL;
    void *q = realloc(p, ns);
    if (q) g->mem += ns - os;
    return q;
}

bool api_open(Gen *g) {
    lua_State *L = g->L = lua_newstate(lua_alloc, g);
    if (!L) L = g->L = luaL_newstate();         /* LuaJIT x64 non-GC64 menolak allocator sendiri */
    if (!L) return false;
    luaL_openlibs(L);
    /* Callback bar pendek & jarang: interpreter LuaJIT cukup, dan tanpa JIT
     * tidak ada area mcode/trace yang memakan RAM. */
    if (luaL_dostring(L, "jit.off()")) lua_pop(L, 1);
    lua_sethook(L, watchdog, LUA_MASKCOUNT, 1000000);
    lua_gc(L, LUA_GCSETPAUSE, 130);
    canvas_open(L);
    lua_newtable(L);
    lua_pushlightuserdata(L, g);
    luaL_openlib(L, NULL, funcs, 1);
    lua_pushlightuserdata(L, g);
    luaL_openlib(L, NULL, io_funcs, 1);
    lua_pushliteral(L, YAZNA_VERSION); lua_setfield(L, -2, "version");
    if (load_module(L, "yazna")) {
        fprintf(stderr, "yazna: runtime: %s\n", lua_tostring(L, -1));
        return false;
    }
    lua_insert(L, -2);
    return lua_docall(g, 1, 0);
}
