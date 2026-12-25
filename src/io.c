/* io.c — alat penghubung ke dunia luar: socket unix, proses dua arah, pantau
 * file, deteksi diam, dan palet warna dari gambar. */
#define _GNU_SOURCE
#include "yazna.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <xcb/screensaver.h>

#define GEN Gen *g = lua_touserdata(L, lua_upvalueindex(1))
#define BUF_MAX (8u << 20)

/* ---------- stream: socket, atau pipa stdin/stdout sebuah proses ---------- */
typedef struct Stream Stream;
struct Stream {
    Stream *next; Gen *gen; uint32_t id;
    int in, out;                            /* fd baca & tulis; sama untuk socket */
    Source *sin, *sout;
    pid_t pid;
    char *buf; size_t len, cap;             /* antrian tulis */
    int ref; bool dead, closing;
};
static Stream *streams;
static uint32_t serial;

static void st_close_out(Stream *s) {
    if (s->sout) { src_del(s->sout); s->sout = NULL; }
    if (s->out >= 0 && s->out != s->in) close(s->out);
    else if (s->out >= 0) shutdown(s->out, SHUT_WR);
    s->out = -1; s->len = 0;
}
static void st_free(Stream *s) {
    for (Stream **p = &streams; *p; p = &(*p)->next) if (*p == s) { *p = s->next; break; }
    if (s->sin) src_del(s->sin);
    st_close_out(s);
    if (s->in >= 0) close(s->in);
    if (s->gen) luaL_unref(s->gen->L, LUA_REGISTRYINDEX, s->ref);
    free(s->buf);
    free(s);
}
/* fn(data) untuk tiap potongan; fn(nil, kode) sekali saat selesai */
static void st_end(Stream *s, int code) {
    if (s->dead) return;
    s->dead = true;
    if (s->gen) {
        lua_pushnil(s->gen->L);
        lua_pushinteger(s->gen->L, code);
        lua_callref(s->gen, s->ref, 2);
    }
    st_free(s);
}
static void st_read(void *ud) {
    Stream *s = ud;
    char b[16384];
    ssize_t n = read(s->in, b, sizeof b);
    if (n > 0) {
        uint32_t id = s->id;
        lua_pushlstring(s->gen->L, b, n);
        lua_callref(s->gen, s->ref, 1);
        (void)id;
        return;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    src_del(s->sin); s->sin = NULL;
    if (s->pid > 0) { close(s->in); s->in = -1; return; }   /* tunggu kode keluarnya */
    st_end(s, 0);
}
static void st_flush(void *ud) {
    Stream *s = ud;
    while (s->len) {
        ssize_t n = s->out == s->in ? send(s->out, s->buf, s->len, MSG_NOSIGNAL) : write(s->out, s->buf, s->len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) {
            if (!s->sout) s->sout = src_add_out(s->out == s->in ? (s->out = dup(s->in)) : s->out, st_flush, s);
            return;
        }
        if (n < 0) { st_close_out(s); return; }
        memmove(s->buf, s->buf + n, s->len -= n);
    }
    if (s->sout) { src_del(s->sout); s->sout = NULL; }
    if (s->closing) st_close_out(s);
}
static Stream *st_new(Gen *g, int in, int out) {
    Stream *s = calloc(1, sizeof *s);
    s->gen = g; s->in = in; s->out = out; s->id = ++serial; s->ref = LUA_NOREF;
    s->next = streams; streams = s;
    fcntl(in, F_SETFL, O_NONBLOCK);
    if (out != in) fcntl(out, F_SETFL, O_NONBLOCK);
    s->sin = src_add(in, st_read, s);
    return s;
}
static Stream *st_find(uint32_t id) {
    for (Stream *s = streams; s; s = s->next) if (s->id == id && !s->dead) return s;
    return NULL;
}
static int c_socket(lua_State *L) {         /* (path, fn) -> id | nil, pesan */
    GEN;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    const char *p = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (strlen(p) >= sizeof a.sun_path) return luaL_error(L, "path socket terlalu panjang");
    strcpy(a.sun_path, p);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (connect(fd, (void *)&a, sizeof a) < 0) {
        lua_pushnil(L); lua_pushstring(L, strerror(errno));
        close(fd);
        return 2;
    }
    Stream *s = st_new(g, fd, fd);
    lua_settop(L, 2);
    s->ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushinteger(L, s->id);
    return 1;
}
static int c_process(lua_State *L) {        /* (cmd, fn) -> id */
    GEN;
    const char *cmd = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    int i[2], o[2];
    if (pipe2(i, O_CLOEXEC) < 0) return luaL_error(L, "pipe: %s", strerror(errno));
    if (pipe2(o, O_CLOEXEC) < 0) { close(i[0]); close(i[1]); return luaL_error(L, "pipe: %s", strerror(errno)); }
    pid_t pid = proc_launch(cmd, i[0], o[1], false);
    close(i[0]); close(o[1]);
    if (pid < 0) { close(i[1]); close(o[0]); return 0; }
    Stream *s = st_new(g, o[0], i[1]);
    s->pid = pid;
    lua_settop(L, 2);
    s->ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushinteger(L, s->id);
    return 1;
}
static int c_send(lua_State *L) {
    Stream *s = st_find(luaL_checkinteger(L, 1));
    size_t n;
    const char *d = luaL_checklstring(L, 2, &n);
    if (!s || s->out < 0 || s->closing || s->len + n > BUF_MAX) { lua_pushboolean(L, 0); return 1; }
    if (s->len + n > s->cap) s->buf = realloc(s->buf, s->cap = (s->len + n) * 2);
    memcpy(s->buf + s->len, d, n);
    s->len += n;
    if (!s->sout) st_flush(s);
    lua_pushboolean(L, 1);
    return 1;
}
static int c_eof(lua_State *L) {            /* tutup sisi tulis setelah antrian habis */
    Stream *s = st_find(luaL_checkinteger(L, 1));
    if (s) { s->closing = true; if (!s->len) st_close_out(s); }
    return 0;
}
static int c_kill(lua_State *L) {
    Stream *s = st_find(luaL_checkinteger(L, 1));
    if (!s) return 0;
    if (s->pid > 0) kill(-s->pid, luaL_optint(L, 2, SIGTERM));
    else { s->dead = true; st_free(s); }
    return 0;
}
bool io_reap(pid_t pid, int code) {
    for (Stream *s = streams; s; s = s->next)
        if (s->pid == pid) {
            while (s->sin && s->gen) {      /* sisa output sebelum melapor selesai */
                Source *was = s->sin;
                char b[16384];
                ssize_t n = read(s->in, b, sizeof b);
                if (n <= 0) break;
                lua_pushlstring(s->gen->L, b, n);
                lua_callref(s->gen, s->ref, 1);
                if (s->sin != was) break;
            }
            st_end(s, code);
            return true;
        }
    return false;
}

/* ---------- pantau file ----------
 * Yang dipantau foldernya, karena editor & program sering mengganti file lewat rename. */
typedef struct Watch Watch;
struct Watch { Watch *next; Gen *gen; int wd, ref; uint32_t id; char *name; bool hit; };
static Watch *watches;
static int ino = -1;

static void wt_fire(Timer *t) {
    (void)t;
    for (Watch *w = watches, *nx; w; w = nx) {
        nx = w->next;
        if (!w->hit) continue;
        w->hit = false;
        lua_callref(w->gen, w->ref, 0);
        nx = watches;                       /* callback bisa mengubah daftar: mulai lagi */
        while (nx && !nx->hit) nx = nx->next;
    }
}
static void wt_read(void *ud) {
    (void)ud;
    char b[8192] __attribute__((aligned(8)));
    ssize_t n;
    bool any = false;
    while ((n = read(ino, b, sizeof b)) > 0)
        for (char *p = b; p < b + n;) {
            struct inotify_event *e = (void *)p;
            for (Watch *w = watches; w; w = w->next)
                if (w->wd == e->wd && (!w->name || (e->len && !strcmp(w->name, e->name)))) any = w->hit = true;
            p += sizeof *e + e->len;
        }
    static Timer *t; static uint32_t tid;
    if (any && !timer_find(tid)) { t = timer_add(40, false, false, wt_fire, NULL); tid = t->id; }
}
static int c_watch(lua_State *L) {          /* (path, fn) -> id; path folder = semua isinya */
    GEN;
    char p[PATH_MAX], q[PATH_MAX];
    snprintf(p, sizeof p, "%s", luaL_checkstring(L, 1));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (ino < 0) { ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC); src_add(ino, wt_read, NULL); }
    DIR *d = opendir(p);
    const char *name = NULL;
    if (d) closedir(d);
    else { snprintf(q, sizeof q, "%s", p); name = basename(q); char *dd = dirname(p); if (dd != p) snprintf(p, sizeof p, "%s", dd); }
    int wd = inotify_add_watch(ino, p, IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE);
    if (wd < 0) { lua_pushnil(L); lua_pushstring(L, strerror(errno)); return 2; }
    Watch *w = calloc(1, sizeof *w);
    *w = (Watch){ .next = watches, .gen = g, .wd = wd, .id = ++serial, .name = name ? strdup(name) : NULL };
    watches = w;
    lua_settop(L, 2);
    w->ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushinteger(L, w->id);
    return 1;
}
static void wt_free(Watch **p) {
    Watch *w = *p;
    *p = w->next;
    bool used = false;
    for (Watch *o = watches; o; o = o->next) if (o->wd == w->wd) used = true;
    if (!used) inotify_rm_watch(ino, w->wd);
    luaL_unref(w->gen->L, LUA_REGISTRYINDEX, w->ref);
    free(w->name);
    free(w);
}
static int c_unwatch(lua_State *L) {
    uint32_t id = luaL_checkinteger(L, 1);
    for (Watch **p = &watches; *p; p = &(*p)->next) if ((*p)->id == id) { wt_free(p); break; }
    return 0;
}

/* ---------- lain-lain ---------- */
static int c_idle(lua_State *L) {           /* ms sejak keyboard/mouse terakhir dipakai */
    const xcb_query_extension_reply_t *q = xcb_get_extension_data(X.c, &xcb_screensaver_id);
    xcb_screensaver_query_info_reply_t *r = q && q->present ? xcb_screensaver_query_info_reply(X.c,
        xcb_screensaver_query_info(X.c, X.scr->root), NULL) : NULL;
    if (!r) return 0;
    lua_pushnumber(L, r->ms_since_user_input);
    free(r);
    return 1;
}

/* (path, n) -> { {r,g,b,porsi}, ... } urut dari yang paling dominan */
static int c_palette(lua_State *L) {
    int k = luaL_optint(L, 2, 6);
    if (k < 1 || k > 16) return luaL_error(L, "palette: 1..16 warna");
    cairo_surface_t *s = image_load(luaL_checkstring(L, 1), 48, 48, false);
    if (!s) return 0;
    int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s), st = cairo_image_surface_get_stride(s);
    cairo_surface_flush(s);
    unsigned char *d = cairo_image_surface_get_data(s);
    int n = 0;
    float (*px)[3] = malloc(sizeof *px * w * h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint32_t v = ((uint32_t *)(d + y * st))[x];
        px[n][0] = v >> 16 & 255; px[n][1] = v >> 8 & 255; px[n++][2] = v & 255;
    }
    cairo_surface_destroy(s);
    float c[16][3]; int cnt[16] = {0};
    memcpy(c[0], px[n / 2], sizeof c[0]);
    for (int i = 1; i < k; i++) {           /* pusat awal: warna yang paling jauh dari yang sudah ada */
        float best = -1; int bi = 0;
        for (int p = 0; p < n; p++) {
            float m = 1e9;
            for (int j = 0; j < i; j++) { float a = px[p][0] - c[j][0], b = px[p][1] - c[j][1], e = px[p][2] - c[j][2]; float q = a * a + b * b + e * e; if (q < m) m = q; }
            if (m > best) { best = m; bi = p; }
        }
        memcpy(c[i], px[bi], sizeof c[0]);
    }
    for (int it = 0; it < 8; it++) {
        float sum[16][3] = {{0}};
        memset(cnt, 0, sizeof cnt);
        for (int p = 0; p < n; p++) {
            float m = 1e9; int bj = 0;
            for (int j = 0; j < k; j++) { float a = px[p][0] - c[j][0], b = px[p][1] - c[j][1], e = px[p][2] - c[j][2]; float q = a * a + b * b + e * e; if (q < m) { m = q; bj = j; } }
            cnt[bj]++;
            for (int q = 0; q < 3; q++) sum[bj][q] += px[p][q];
        }
        for (int j = 0; j < k; j++) if (cnt[j]) for (int q = 0; q < 3; q++) c[j][q] = sum[j][q] / cnt[j];
    }
    free(px);
    lua_newtable(L);
    for (int i = 1; i <= k; i++) {
        int b = 0;
        for (int j = 1; j < k; j++) if (cnt[j] > cnt[b]) b = j;
        if (cnt[b] <= 0) break;
        lua_newtable(L);
        for (int q = 0; q < 3; q++) { lua_pushnumber(L, c[b][q] / 255); lua_rawseti(L, -2, q + 1); }
        lua_pushnumber(L, (double)cnt[b] / n); lua_rawseti(L, -2, 4);
        lua_rawseti(L, -2, i);
        cnt[b] = 0;
    }
    return 1;
}

/* string yang dibawa menyeberangi reload, tanpa menyentuh disk */
typedef struct Carry { struct Carry *next; char *k, *v; size_t n; } Carry;
static int c_carry(lua_State *L) {
    static Carry *all;
    const char *k = luaL_checkstring(L, 1);
    Carry *c = all;
    while (c && strcmp(c->k, k)) c = c->next;
    if (lua_gettop(L) < 2) {
        if (!c || !c->v) return 0;
        lua_pushlstring(L, c->v, c->n);
        return 1;
    }
    size_t n;
    const char *v = luaL_checklstring(L, 2, &n);
    if (!c) { c = calloc(1, sizeof *c); c->k = strdup(k); c->next = all; all = c; }
    free(c->v);
    c->v = malloc(n + 1); c->n = n;
    memcpy(c->v, v, n);
    return 0;
}
static int c_root_prop(lua_State *L) {      /* properti string di root, mis. I3_SOCKET_PATH */
    const char *s = luaL_checkstring(L, 1);
    xcb_intern_atom_reply_t *a = xcb_intern_atom_reply(X.c, xcb_intern_atom(X.c, 1, strlen(s), s), NULL);
    xcb_get_property_reply_t *r = a && a->atom ? x_prop(X.scr->root, a->atom, XCB_ATOM_ANY, 1024) : NULL;
    int ok = r && r->format == 8 && xcb_get_property_value_length(r) > 0;
    if (ok) lua_pushlstring(L, xcb_get_property_value(r), xcb_get_property_value_length(r));
    free(a); free(r);
    return ok;
}

void io_drop_gen(Gen *g) {
    for (Stream *s = streams, *nx; s; s = nx) {
        nx = s->next;
        if (s->gen != g) continue;
        if (s->pid > 0) kill(-s->pid, SIGTERM);
        st_free(s);
    }
    for (Watch **p = &watches; *p;) if ((*p)->gen == g) wt_free(p); else p = &(*p)->next;
}

const luaL_Reg io_funcs[] = {
    { "socket", c_socket }, { "process", c_process }, { "send", c_send }, { "eof", c_eof }, { "kill", c_kill },
    { "watch", c_watch }, { "unwatch", c_unwatch }, { "idle", c_idle }, { "palette", c_palette },
    { "carry", c_carry }, { "root_prop", c_root_prop }, { NULL, NULL }
};
