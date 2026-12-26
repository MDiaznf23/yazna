/* key.c — keyboard (xkbcommon) dan tempel dari clipboard.
 * Keymap hanya dimuat selama ada popup yang memegang keyboard, lalu dilepas. */
#include "yazna.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <xkbcommon/xkbcommon-x11.h>
#define explicit explicit_             /* nama field di xkb.h adalah kata kunci C++ */
#include <xcb/xkb.h>
#undef explicit
#include <xcb/xtest.h>

static struct xkb_context *ctx;
static struct xkb_keymap *map;
static struct xkb_state *st;
static uint8_t xkb_event;

bool key_open(void) {
    if (st) return true;
    static bool ext;
    if (!ext && (ext = xkb_x11_setup_xkb_extension(X.c, 1, 0, 0, NULL, NULL, &xkb_event, NULL))) {
        uint16_t ev = XCB_XKB_EVENT_TYPE_NEW_KEYBOARD_NOTIFY | XCB_XKB_EVENT_TYPE_MAP_NOTIFY;
        xcb_xkb_select_events(X.c, XCB_XKB_ID_USE_CORE_KBD, ev, 0, ev, 0xff, 0xff, NULL);
    }
    int dev = ext ? xkb_x11_get_core_keyboard_device_id(X.c) : -1;
    if (dev >= 0 && (ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS)) &&
        (map = xkb_x11_keymap_new_from_device(ctx, X.c, dev, XKB_KEYMAP_COMPILE_NO_FLAGS)))
        st = xkb_x11_state_new_from_device(map, X.c, dev);
    if (!st) { fprintf(stderr, "yazna: keymap X tidak bisa dibaca\n"); key_close(); }
    return st;
}

void key_close(void) {
    xkb_state_unref(st); xkb_keymap_unref(map); xkb_context_unref(ctx);
    st = NULL; map = NULL; ctx = NULL;
}

/* tata letak diganti (setxkbmap dll.) selagi popup terbuka */
bool key_layout_event(xcb_generic_event_t *e) {
    if (!xkb_event || (e->response_type & 0x7f) != xkb_event) return false;
    if (st) { key_close(); key_open(); }
    if (g_gen) key_bind_apply(g_gen);
    return true;
}

uint16_t key_decode(xcb_key_press_event_t *e, char name[64], char text[16]) {
    name[0] = text[0] = 0;
    if (!st) return e->state;
    /* event inti sudah membawa modifier & grup efektif */
    xkb_state_update_mask(st, e->state & 0xff, 0, 0, 0, 0, (e->state >> 13) & 3);
    xkb_keysym_t sym = xkb_state_key_get_one_sym(st, e->detail);
    xkb_keysym_get_name(sym, name, 64);
    xkb_keysym_to_utf8(sym, text, 16);
    return e->state;
}

/* ---------- tombol global ---------- */
typedef struct Bind Bind;
struct Bind { Bind *next; Gen *gen; char *spec; uint16_t mods; xkb_keysym_t sym; uint8_t code[8]; int nc, ref; };
static Bind *binds;
#define MODS (XCB_MOD_MASK_SHIFT | XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_1 | XCB_MOD_MASK_4)

void key_bind(Gen *g, const char *spec, int ref) {
    Bind *b = calloc(1, sizeof *b);
    b->gen = g; b->ref = ref; b->spec = strdup(spec);
    char t[64], *sv = NULL;
    snprintf(t, sizeof t, "%s", spec);
    for (char *k = strtok_r(t, "+ ", &sv); k; k = strtok_r(NULL, "+ ", &sv)) {
        if (!strcasecmp(k, "super") || !strcasecmp(k, "win") || !strcasecmp(k, "mod4")) b->mods |= XCB_MOD_MASK_4;
        else if (!strcasecmp(k, "alt") || !strcasecmp(k, "mod1")) b->mods |= XCB_MOD_MASK_1;
        else if (!strcasecmp(k, "ctrl") || !strcasecmp(k, "control")) b->mods |= XCB_MOD_MASK_CONTROL;
        else if (!strcasecmp(k, "shift")) b->mods |= XCB_MOD_MASK_SHIFT;
        else if (!(b->sym = xkb_keysym_from_name(k, XKB_KEYSYM_NO_FLAGS))) b->sym = xkb_keysym_from_name(k, XKB_KEYSYM_CASE_INSENSITIVE);
    }
    if (!b->sym) fprintf(stderr, "yazna: bind '%s': nama tombol tidak dikenal (cek dengan xev)\n", spec);
    b->next = binds; binds = b;
    if (g->live) key_bind_apply(g);
}
/* Tombol di-grab per keycode, untuk semua kombinasi CapsLock/NumLock. */
void key_bind_apply(Gen *g) {
    if (!binds) return;
    xcb_ungrab_key(X.c, XCB_GRAB_ANY, X.scr->root, XCB_MOD_MASK_ANY);
    bool had = st;
    if (!key_open()) return;
    for (Bind *b = binds; b; b = b->next) {
        if (b->gen != g || !b->sym) continue;
        b->nc = 0;
        for (xkb_keycode_t c = xkb_keymap_min_keycode(map); c <= xkb_keymap_max_keycode(map) && c < 256 && b->nc < 8; c++) {
            bool hit = false;
            for (xkb_layout_index_t l = 0; l < xkb_keymap_num_layouts_for_key(map, c) && !hit; l++) {
                const xkb_keysym_t *s;
                int n = xkb_keymap_key_get_syms_by_level(map, c, l, 0, &s);
                for (int i = 0; i < n; i++) if (s[i] == b->sym) hit = true;
            }
            if (hit) b->code[b->nc++] = c;
        }
        bool taken = false;
        for (int i = 0; i < b->nc; i++)
            for (int k = 0; k < 4; k++) {
                xcb_generic_error_t *e = xcb_request_check(X.c, xcb_grab_key_checked(X.c, 1, X.scr->root,
                    b->mods | (k & 1 ? XCB_MOD_MASK_LOCK : 0) | (k & 2 ? XCB_MOD_MASK_2 : 0), b->code[i],
                    XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC));
                if (e) taken = true;
                free(e);
            }
        if (taken) fprintf(stderr, "yazna: bind '%s' sudah dipakai program lain (biasanya config WM)\n", b->spec);
    }
    if (!had) key_close();
}
void key_bind_drop(Gen *g) {
    for (Bind **p = &binds; *p;) {
        Bind *b = *p;
        if (b->gen != g) { p = &b->next; continue; }
        *p = b->next;
        luaL_unref(g->L, LUA_REGISTRYINDEX, b->ref);
        free(b->spec); free(b);
    }
}

static bool run_bind(xcb_key_press_event_t *e) {
    for (Bind *b = binds; b; b = b->next)
        for (int i = 0; b->gen == g_gen && i < b->nc; i++)
            if (b->code[i] == e->detail && b->mods == (e->state & MODS)) { lua_callref(g_gen, b->ref, 0); return true; }
    return false;
}

/* ---------- meneruskan pintasan milik program lain ----------
 * Selama popup memegang keyboard, WM tidak menerima apa pun. Daripada menebak dari
 * daftar tombol, tanyakan ke server: mencoba memesan tombol yang sudah dipesan
 * program lain (openbox, i3, sxhkd, ...) selalu ditolak dengan BadAccess. */
static bool owned_elsewhere(xcb_keycode_t code, uint16_t mods) {
    xcb_generic_error_t *e = xcb_request_check(X.c, xcb_grab_key_checked(X.c, 0, X.scr->root, mods, code,
        XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC));
    bool taken = e && e->error_code == 10;
    if (!e) xcb_ungrab_key(X.c, code, X.scr->root, mods);
    free(e);
    return taken;
}

static struct { bool on; uint8_t code; uint16_t mods; int win; } fwd;
static void fake(uint8_t type, uint8_t code) { xcb_test_fake_input(X.c, type, code, XCB_CURRENT_TIME, XCB_NONE, 0, 0, 0); }

/* Tombol diketuk ulang setelah dilepas pengguna: menekan tombol yang masih tertahan
 * dianggap server sebagai pengulangan. Modifier yang sudah keburu dilepas ikut ditekan. */
static void forward(Timer *t) {
    (void)t;
    xcb_query_keymap_reply_t *k = xcb_query_keymap_reply(X.c, xcb_query_keymap(X.c), NULL);
    bool down = k && k->keys[fwd.code / 8] & 1 << fwd.code % 8;
    free(k);
    if (down) { timer_add(8, false, false, forward, NULL); return; }
    fwd.on = false;
    Win *w = g_gen ? win_by_id(g_gen, fwd.win) : NULL;
    if (!w || !w->xid || g_lock) return;
    win_yield(w, true);
    xcb_query_pointer_reply_t *p = xcb_query_pointer_reply(X.c, xcb_query_pointer(X.c, X.scr->root), NULL);
    xcb_get_modifier_mapping_reply_t *m = xcb_get_modifier_mapping_reply(X.c, xcb_get_modifier_mapping(X.c), NULL);
    uint8_t add[8]; int n = 0;
    if (p && m) for (int i = 0; i < 8; i++) {
        if (i == 1 || i == 4 || !(fwd.mods & 1 << i) || p->mask & 1 << i) continue;     /* CapsLock & NumLock dibiarkan */
        xcb_keycode_t *c = xcb_get_modifier_mapping_keycodes(m) + i * m->keycodes_per_modifier;
        for (int j = 0; j < m->keycodes_per_modifier; j++) if (c[j]) { add[n++] = c[j]; break; }
    }
    free(p); free(m);
    for (int i = 0; i < n; i++) fake(XCB_KEY_PRESS, add[i]);
    fake(XCB_KEY_PRESS, fwd.code); fake(XCB_KEY_RELEASE, fwd.code);
    while (n) fake(XCB_KEY_RELEASE, add[--n]);
    xcb_flush(X.c);
}

void key_event(xcb_key_press_event_t *e) {
    /* saat popup memegang keyboard, tombol global (volume dkk.) datang lewat popup itu */
    Win *w = win_by_xid(e->event);
    bool capture = w && w->capture && w->got_kbd && !g_lock;
    if (e->event == X.scr->root || !g_lock) if ((!capture && run_bind(e)) || e->event == X.scr->root) return;
    if (!w || w->key_ref == LUA_NOREF || !st) return;
    char name[64], text[16];
    uint16_t m = key_decode(e, name, text);
    if (!capture && (!strncmp(name, "Super_", 6) || !strncmp(name, "Alt_", 4) || !strncmp(name, "Meta_", 5))) { win_yield(w, false); return; }
    bool typing = (uint8_t)text[0] >= 32 && text[0] != 127 && !(m & (XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_1 | XCB_MOD_MASK_4));
    if (fwd.on && e->detail == fwd.code) return;                /* pengulangan selama masih ditahan */
    if (w->got_kbd && !g_lock && !capture && !typing && owned_elsewhere(e->detail, e->state & 0xff)) {
        if (!fwd.on) { fwd.on = true; fwd.code = e->detail; fwd.mods = e->state & 0xff; fwd.win = w->id; timer_add(8, false, false, forward, NULL); }
        return;
    }
    lua_State *L = w->gen->L;
    lua_pushstring(L, name);
    lua_pushstring(L, text);
    lua_pushboolean(L, m & XCB_MOD_MASK_CONTROL);
    lua_pushboolean(L, m & XCB_MOD_MASK_SHIFT);
    lua_pushboolean(L, m & XCB_MOD_MASK_1);
    lua_pushboolean(L, m & XCB_MOD_MASK_4);
    lua_callref(w->gen, w->key_ref, 6);
}

/* ---------- tempel ---------- */
static Gen *pg; static int pref = LUA_NOREF;

void paste_drop_gen(Gen *g) { if (pg == g) { pg = NULL; pref = LUA_NOREF; } }

void paste_request(Gen *g, xcb_window_t w, int ref) {
    if (pg) luaL_unref(pg->L, LUA_REGISTRYINDEX, pref);
    pg = g; pref = ref;
    xcb_convert_selection(X.c, w, X.atom[ACLIPBOARD], X.atom[AUTF8_STRING], X.atom[AYAZNA_PASTE], XCB_CURRENT_TIME);
}

void paste_event(xcb_selection_notify_event_t *e) {
    if (!pg || e->selection != X.atom[ACLIPBOARD]) return;
    Gen *g = pg; int ref = pref;
    paste_drop_gen(g);
    xcb_get_property_reply_t *r = e->property ? xcb_get_property_reply(X.c,
        xcb_get_property(X.c, 1, e->requestor, e->property, XCB_ATOM_ANY, 0, 16384), NULL) : NULL;
    if (r && r->type == X.atom[AUTF8_STRING] && win_by_xid(e->requestor)) {
        lua_pushlstring(g->L, xcb_get_property_value(r), xcb_get_property_value_length(r));
        lua_callref(g, ref, 1);
    }
    free(r);
    luaL_unref(g->L, LUA_REGISTRYINDEX, ref);
}
