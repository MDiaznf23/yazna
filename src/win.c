/* win.c — window: posisi, strut, back buffer, paint sebagian, dan input. */
#include "yazna.h"
#include <cairo/cairo-xcb.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <xcb/shape.h>

Win *win_by_xid(xcb_window_t x) {
    if (x && g_gen) for (Win *w = g_gen->wins; w; w = w->next) if (w->xid == x) return w;
    return NULL;
}
Win *win_by_id(Gen *g, int id) {
    for (Win *w = g->wins; w; w = w->next) if (w->id == id) return w;
    return NULL;
}

Win *win_new(Gen *g, int kind) {
    Win *w = calloc(1, sizeof *w);
    w->gen = g; w->kind = kind; w->id = ++g->win_serial;
    w->reserve = -1; w->close_ref = w->key_ref = LUA_NOREF; w->layout = true; w->side = E_BOTTOM;
    w->ax = w->ay = 1;
    w->rw = -1;
    w->dmg = cairo_region_create();
    Win **p = &g->wins;                     /* urutan pembuatan = urutan tumpukan panel */
    while (*p) p = &(*p)->next;
    *p = w;
    return w;
}

static void win_regrab(Gen *g);
void win_free(Win *w) {
    for (Win **p = &w->gen->wins; *p; p = &(*p)->next) if (*p == w) { *p = w->next; break; }
    if (w->root) node_free(w->root);
    tray_host_gone(w->xid);
    if (w->xid) xcb_destroy_window(X.c, w->xid);
    if (w->pix) xcb_free_pixmap(X.c, w->pix);
    if (w->gc) xcb_free_gc(X.c, w->gc);
    luaL_unref(w->gen->L, LUA_REGISTRYINDEX, w->close_ref);
    luaL_unref(w->gen->L, LUA_REGISTRYINDEX, w->key_ref);
    cairo_region_destroy(w->dmg);
    free(w->title); free(w->cls);
    bool kbd = w->kbd || w->keys, grab = w->got_ptr || w->got_kbd;
    Gen *g = w->gen;
    free(w);
    if (grab) win_regrab(g);
    if (kbd && !g_lock) {                              /* keymap dilepas bersama popup terakhir */
        for (Win *p = g->wins; p; p = p->next) if (p->kbd || p->keys) return;
        if (g_gen && g_gen != g)                        /* reload: window generasi baru masih memakainya */
            for (Win *p = g_gen->wins; p; p = p->next) if (p->xid && (p->kbd || p->keys)) return;
        key_close();
    }
}

void win_damage(Win *w, int x, int y, int ww, int hh) {
    cairo_rectangle_int_t r = { x, y, ww, hh };
    cairo_region_union_rectangle(w->dmg, &r);
}
void win_damage_all(Win *w) { win_damage(w, 0, 0, w->w, w->h); }

/* ================= geometri ================= */

static int clampi(int v, int lo, int hi) { return v > hi ? (hi < lo ? lo : hi) : v < lo ? lo : v; }

static void geometry(Win *w, int *x, int *y, int *ww, int *hh) {
    Mon *m = &X.mon[w->mon < X.nmon ? w->mon : 0];
    int *g = w->margin;                     /* atas kanan bawah kiri */
    int nw = w->root->nw, nh = w->root->nh;
    if (w->kind == W_PANEL) {
        bool hor = w->edge <= E_BOTTOM;
        /* Margin menjadi bagian window (transparan). i3 selalu menempelkan dock
         * ke tepi & melebarkannya; dengan cara ini bar melayang tetap tampak
         * sama di i3 maupun openbox. */
        *ww = hor ? m->w : (w->size > 0 ? w->size : nw) + g[1] + g[3];
        *hh = hor ? (w->size > 0 ? w->size : nh) + g[0] + g[2] : m->h - w->in0 - w->in1;
        *x = w->edge == E_RIGHT ? m->x + m->w - w->offset - *ww : m->x + (hor ? 0 : w->offset);
        *y = w->edge == E_TOP ? m->y + w->offset : w->edge == E_BOTTOM ? m->y + m->h - w->offset - *hh : m->y + w->in0;
    } else if (w->kind == W_LOCK) {
        *x = m->x; *y = m->y; *ww = m->w; *hh = m->h;
    } else if (w->kind == W_FLOAT) {
        *x = w->rx; *y = w->ry; *ww = nw; *hh = nh;   /* posisi urusan WM */
    } else if (w->kind == W_OVERLAY) {
        *ww = nw; *hh = nh;
        *x = w->ax == 0 ? m->x + g[3] : w->ax == 2 ? m->x + m->w - nw - g[1] : m->x + (m->w - nw) / 2;
        *y = w->ay == 0 ? m->y + g[0] : w->ay == 2 ? m->y + m->h - nh - g[2] : m->y + (m->h - nh) / 2;
    } else {
        /* popup: di bawah jangkar; balik ke atas bila tak muat; geser agar di dalam monitor */
        int cx = w->arx + w->arw / 2, cy = w->ary + w->arh / 2;
        for (int i = 0; i < X.nmon; i++)
            if (cx >= X.mon[i].x && cx < X.mon[i].x + X.mon[i].w && cy >= X.mon[i].y && cy < X.mon[i].y + X.mon[i].h) m = &X.mon[i];
        *ww = nw; *hh = nh;
        int gap = g[0], R = m->x + m->w, B = m->y + m->h;
        if (w->side <= E_BOTTOM) {
            int below = w->ary + w->arh + gap, above = w->ary - gap - nh;
            bool dn = w->side == E_BOTTOM ? below + nh <= B || above < m->y : above < m->y && below + nh <= B;
            *y = dn ? below : above;
            *x = clampi(cx - nw / 2, m->x + g[3], R - nw - g[1]);
        } else {
            int right = w->arx + w->arw + gap, left = w->arx - gap - nw;
            bool rt = w->side == E_RIGHT ? right + nw <= R || left < m->x : left < m->x && right + nw <= R;
            *x = rt ? right : left;
            *y = w->ary;
        }
        *x = clampi(*x, m->x, R - nw);
        *y = clampi(*y, m->y, B - nh);
    }
    if (*ww < 1) *ww = 1;
    if (*hh < 1) *hh = 1;
}

static void set_prop32(xcb_window_t w, int a, xcb_atom_t type, uint32_t n, const uint32_t *v) {
    xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w, X.atom[a], type, 32, n, v);
}

static int thickness(Win *w) { return w->edge <= E_BOTTOM ? w->rh : w->rw; }

static void set_strut(Win *w) {
    int zone = w->reserve < 0 ? thickness(w) : w->reserve;
    if (!zone) {
        xcb_delete_property(X.c, w->xid, X.atom[A_NET_WM_STRUT]);
        xcb_delete_property(X.c, w->xid, X.atom[A_NET_WM_STRUT_PARTIAL]);
        return;
    }
    /* Strut diukur dari tepi ROOT, bukan tepi monitor. */
    Mon *m = &X.mon[w->mon < X.nmon ? w->mon : 0];
    static const int side_of[] = { 2, 3, 0, 1 };        /* EWMH: kiri kanan atas bawah */
    int side = side_of[w->edge];
    uint32_t s[12] = {0};
    int base = w->edge == E_TOP ? m->y : w->edge == E_BOTTOM ? X.scr->height_in_pixels - m->y - m->h :
               w->edge == E_LEFT ? m->x : X.scr->width_in_pixels - m->x - m->w;
    s[side] = base + w->offset + zone;
    bool hor = w->edge <= E_BOTTOM;
    s[4 + side * 2] = hor ? w->rx : w->ry;
    s[5 + side * 2] = (hor ? w->rx + w->rw : w->ry + w->rh) - 1;
    set_prop32(w->xid, A_NET_WM_STRUT, XCB_ATOM_CARDINAL, 4, s);
    set_prop32(w->xid, A_NET_WM_STRUT_PARTIAL, XCB_ATOM_CARDINAL, 12, s);
}

/* Tanpa compositor, sudut membulat dipotong dengan ekstensi SHAPE. */
static void set_shape(Win *w) {
    if (!X.has_shape || w->kind == W_PANEL || w->kind >= W_FLOAT || X.cm_owner) return;
    int r = w->root->radius;
    if (r > w->h / 2) r = w->h / 2;
    if (r > 64) r = 64;
    if (r <= 0) return;
    xcb_rectangle_t rc[129]; int n = 0;
    for (int j = 0; j < r; j++) {
        double d = r - j - 0.5;
        int in = lround(r - sqrt(r * (double)r - d * d));
        rc[n++] = (xcb_rectangle_t){ in, j, w->w - 2 * in, 1 };
        rc[n++] = (xcb_rectangle_t){ in, w->h - 1 - j, w->w - 2 * in, 1 };
    }
    rc[n++] = (xcb_rectangle_t){ 0, r, w->w, w->h - 2 * r };
    xcb_shape_rectangles(X.c, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_BOUNDING, XCB_CLIP_ORDERING_UNSORTED, w->xid, 0, 0, n, rc);
}

static void place(Win *w) {
    int x, y, ww, hh;
    geometry(w, &x, &y, &ww, &hh);
    if (x == w->rx && y == w->ry && ww == w->rw && hh == w->rh) return;
    w->rx = x; w->ry = y; w->rw = ww; w->rh = hh;
    bool resized = ww != w->w || hh != w->h;
    w->x = x; w->y = y; w->w = ww; w->h = hh;
    if (w->xid) {
        uint32_t v[] = { x, y, ww, hh };
        if (w->kind == W_FLOAT) xcb_configure_window(X.c, w->xid, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, v + 2);
        else xcb_configure_window(X.c, w->xid, 15, v);
        /* WM_NORMAL_HINTS: posisi & ukuran program, min = max */
        uint32_t sh[18] = { 4 | 8 | 16 | 32, x, y, ww, hh, ww, hh, ww, hh };
        if (w->kind == W_FLOAT) {
            sh[0] = 8 | 16 | (w->resizable ? 0 : 32);
            if (w->resizable) { sh[5] = w->root->minw > 0 ? w->root->minw : 1; sh[6] = w->root->minh > 0 ? w->root->minh : 1; }
        }
        xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS, 32, 18, sh);
        if (w->kind == W_PANEL) set_strut(w);
    }
    if (resized) set_shape(w);
    win_damage_all(w);
}

/* ================= grab ================= */

/* Popup dibuka dari keybinding WM: saat itu tombolnya masih ditekan dan WM masih
 * memegang keyboard, jadi grab pertama hampir pasti ditolak. Coba lagi sebentar. */
/* Super/Alt sedang ditekan = pintasan WM. Selama itu keyboard dan mouse dilepas, supaya
 * WM bisa menerimanya walau popup terbuka, dan program yang dibukanya (scrot -s, rofi, ...)
 * bisa memegang keduanya. Diambil lagi setelah program itu selesai. */
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static bool wm_mod_held(void) {
    xcb_query_pointer_reply_t *r = xcb_query_pointer_reply(X.c, xcb_query_pointer(X.c, X.scr->root), NULL);
    bool held = r && (r->mask & (XCB_MOD_MASK_4 | XCB_MOD_MASK_1));
    free(r);
    return held;
}
/* ada tombol selain modifier yang sedang ditekan? */
static bool plain_key_down(void) {
    xcb_get_modifier_mapping_cookie_t mc = xcb_get_modifier_mapping(X.c);
    xcb_query_keymap_reply_t *k = xcb_query_keymap_reply(X.c, xcb_query_keymap(X.c), NULL);
    xcb_get_modifier_mapping_reply_t *m = xcb_get_modifier_mapping_reply(X.c, mc, NULL);
    bool any = false;
    if (k && m) {
        const xcb_keycode_t *c = xcb_get_modifier_mapping_keycodes(m);
        for (int i = 0; i < m->keycodes_per_modifier * 8; i++) k->keys[c[i] / 8] &= ~(1 << c[i] % 8);
        for (int i = 1; i < 32; i++) any |= k->keys[i] != 0;
    }
    free(k); free(m);
    return any;
}
static xcb_window_t active_window(void) {
    xcb_get_property_reply_t *r = x_prop(X.scr->root, X.atom[A_NET_ACTIVE_WINDOW], XCB_ATOM_WINDOW, 1);
    xcb_window_t w = r && xcb_get_property_value_length(r) >= 4 ? *(xcb_window_t *)xcb_get_property_value(r) : 0;
    free(r);
    return w;
}
static void close_popup(Win *w);
static void grab_retry(Timer *t);
static void try_grab(Win *w) {
    bool wait = !g_lock && wm_mod_held();
    if (wait && w->yielded && !w->used && plain_key_down()) w->used = true;
    if (!wait && w->yielded) {              /* baru dilepas: beri waktu program yang baru dibuka */
        w->yielded = false;
        w->resume = w->used ? mono() + 0.7 : 0;
    }
    if (!wait && w->resume > mono()) wait = true;
    if (w->grab && !w->got_ptr && !wait) {
        xcb_grab_pointer_reply_t *r = xcb_grab_pointer_reply(X.c, xcb_grab_pointer(X.c, 1, w->xid,
            XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION,
            XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, 0, 0, XCB_CURRENT_TIME), NULL);
        w->got_ptr = r && r->status == XCB_GRAB_STATUS_SUCCESS;
        free(r);
    }
    if (w->kbd && !w->got_kbd && !wait) {
        /* owner_events = 0: tanpa ini, window yazna yang sedang fokus ikut menerima tombolnya */
        xcb_grab_keyboard_reply_t *r = xcb_grab_keyboard_reply(X.c, xcb_grab_keyboard(X.c, 0, w->xid,
            XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC), NULL);
        w->got_kbd = r && r->status == XCB_GRAB_STATUS_SUCCESS;
        free(r);
    }
    if ((w->grab && !w->got_ptr) || (w->kbd && !w->got_kbd)) {
        if (!wait && ++w->tries == 200) fprintf(stderr, "yazna: keyboard/mouse sedang dipegang program lain; menunggu\n");
        timer_add(w->tries < 200 ? 15 : 100, false, false, grab_retry, (void *)(intptr_t)w->id);
    }
}
void win_yield(Win *w, bool used) {
    if (!w->kbd || !w->got_kbd || g_lock) return;
    xcb_ungrab_keyboard(X.c, XCB_CURRENT_TIME);
    xcb_ungrab_pointer(X.c, XCB_CURRENT_TIME);
    xcb_flush(X.c);
    w->got_kbd = w->got_ptr = false; w->tries = 0;
    w->yielded = true; w->used = used; w->resume = 0; w->freed = mono();
    w->act = active_window();
    timer_add(15, false, false, grab_retry, (void *)(intptr_t)w->id);
}
/* Pintasan tadi membuka atau memindah fokus ke window lain (Super+Return, ganti workspace):
 * popup menyingkir, bukan merebut ketikan untuk window itu. */
void win_active_changed(void) {
    if (!g_gen || g_lock) return;
    xcb_window_t now = 0;
    int id = 0;
    for (Win *w = g_gen->wins; w; w = w->next)
        if (w->grab && w->freed && mono() - w->freed < 5) {
            if (!now && !(now = active_window())) return;
            if (now != w->act) { id = w->id; break; }
        }
    Win *w = id ? win_by_id(g_gen, id) : NULL;
    if (w) close_popup(w);
}
/* popup bersarang ditutup: kembalikan grab ke popup di bawahnya */
static void win_regrab(Gen *g) {
    Win *top = NULL;
    for (Win *p = g->wins; p; p = p->next) if ((p->grab || p->kbd) && p->xid) top = p;
    if (!top || g != g_gen) return;
    top->got_ptr = top->got_kbd = false; top->tries = 0;
    try_grab(top);
}
static void grab_retry(Timer *t) {
    Win *w = g_gen ? win_by_id(g_gen, (intptr_t)t->ud) : NULL;
    if (w && w->xid && (w->grab || w->kbd)) try_grab(w);
}

/* ================= buat / ambil alih window ================= */

void win_title(Win *w, const char *t) {
    if (w->title != t) { free(w->title); w->title = strdup(t); }
    if (!w->xid) return;
    xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, X.atom[A_NET_WM_NAME], X.atom[AUTF8_STRING], 8, strlen(w->title), w->title);
    xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, XCB_ATOM_WM_NAME, X.atom[AUTF8_STRING], 8, strlen(w->title), w->title);
}

void win_realize(Win *w, Gen *old) {
    if (!w->root || w->xid) return;
    if (w->kind == W_PANEL) {
        int *u = w->gen->used[w->mon < X.nmon ? w->mon : 0];
        w->offset = u[w->edge]; w->in0 = u[E_TOP]; w->in1 = u[E_BOTTOM];
    }
    node_measure(w->root);
    /* Saat reload, window panel lama dipakai ulang supaya WM tidak menata
     * ulang semua window (tidak berkedip). */
    if (old && w->kind == W_PANEL)
        for (Win *o = old->wins; o; o = o->next)
            if (o->kind == W_PANEL && o->xid && o->edge == w->edge && o->mon == w->mon && o->below == w->below) {
                w->xid = o->xid; w->gc = o->gc; w->mapped = o->mapped;
                o->xid = 0; o->gc = 0;
                break;
            }
    /* Window biasa dengan class yang sama juga: ukuran, maximize, workspace, dan fokusnya tetap. */
    if (old && w->kind == W_FLOAT && w->cls)
        for (Win *o = old->wins; o; o = o->next)
            if (o->kind == W_FLOAT && o->xid && o->cls && !strcmp(o->cls, w->cls) && o->resizable == w->resizable) {
                w->xid = o->xid; w->gc = o->gc; w->mapped = o->mapped; w->cursor = o->cursor;
                w->pix = o->pix; w->pixw = o->pixw; w->pixh = o->pixh;
                w->x = o->x; w->y = o->y; w->w = o->w; w->h = o->h;
                w->rx = o->rx; w->ry = o->ry; w->rw = o->rw; w->rh = o->rh;
                o->xid = 0; o->gc = 0; o->pix = 0;
                w->layout = true;
                win_damage_all(w);
                if (w->title) win_title(w, w->title);
                break;
            }
    /* i3 hanya mengenal dock atas/bawah; dock samping akan dijadikan selayar
     * penuh. Jadi di i3 panel samping tidak dikelola WM. */
    bool side = X.i3 && w->kind == W_PANEL && w->edge > E_BOTTOM;
    if (side) fprintf(stderr, "yazna: i3 tidak mendukung dock samping; sediakan ruangnya dengan `gaps %s %d`\n",
        w->edge == E_LEFT ? "left" : "right", (w->size > 0 ? w->size : w->root->nw) + w->margin[1] + w->margin[3]);
    if (!w->xid) {
        w->xid = xcb_generate_id(X.c);
        uint32_t v[] = { XCB_BACK_PIXMAP_NONE, 0, (w->kind != W_PANEL && w->kind != W_FLOAT) || side,
            XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_KEY_PRESS |
            XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_LEAVE_WINDOW |
            (w->kind == W_LOCK ? XCB_EVENT_MASK_VISIBILITY_CHANGE : 0), X.cmap, x_cursor(1) };
        xcb_create_window(X.c, X.depth, w->xid, X.scr->root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
            X.visual->visual_id, XCB_CW_BACK_PIXMAP | XCB_CW_BORDER_PIXEL | XCB_CW_OVERRIDE_REDIRECT |
            XCB_CW_EVENT_MASK | XCB_CW_COLORMAP | XCB_CW_CURSOR, v);
        w->gc = xcb_generate_id(X.c);
        uint32_t off = 0;
        xcb_create_gc(X.c, w->gc, w->xid, XCB_GC_GRAPHICS_EXPOSURES, &off);

        xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8, 12, "yazna\0Yazna");
        uint32_t xdnd = 5;
        xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, X.atom[AXdndAware], XCB_ATOM_ATOM, 32, 1, &xdnd);
        if (w->cls) {
            char c[128];
            int l = snprintf(c, 60, "%s", w->cls);
            if (l > 59) l = 59;
            memcpy(c + l + 1, c, l + 1);
            xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8, 2 * l + 2, c);
        }
        if (w->kind == W_FLOAT) {
            uint32_t del = X.atom[AWM_DELETE_WINDOW];
            set_prop32(w->xid, AWM_PROTOCOLS, XCB_ATOM_ATOM, 1, &del);
        }
        xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, 5, "yazna");
        if (w->title) win_title(w, w->title);
        uint32_t type = X.atom[w->kind == W_PANEL ? A_NET_WM_WINDOW_TYPE_DOCK :
                               w->kind == W_POPUP ? A_NET_WM_WINDOW_TYPE_POPUP_MENU : w->kind == W_FLOAT ? A_NET_WM_WINDOW_TYPE_NORMAL : A_NET_WM_WINDOW_TYPE_NOTIFICATION];
        set_prop32(w->xid, A_NET_WM_WINDOW_TYPE, XCB_ATOM_ATOM, 1, &type);
        uint32_t desk = 0xffffffff, motif[5] = { 2 }, hints[9] = { 1, w->kind == W_FLOAT };
        if (w->kind != W_FLOAT) {
            set_prop32(w->xid, A_NET_WM_DESKTOP, XCB_ATOM_CARDINAL, 1, &desk);
            set_prop32(w->xid, A_MOTIF_WM_HINTS, X.atom[A_MOTIF_WM_HINTS], 5, motif);
        }
        xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, w->xid, XCB_ATOM_WM_HINTS, XCB_ATOM_WM_HINTS, 32, 9, hints);
        uint32_t st[] = { X.atom[A_NET_WM_STATE_STICKY], X.atom[A_NET_WM_STATE_SKIP_TASKBAR],
            X.atom[A_NET_WM_STATE_SKIP_PAGER], X.atom[w->below ? A_NET_WM_STATE_BELOW : A_NET_WM_STATE_ABOVE] };
        if (w->kind != W_FLOAT) set_prop32(w->xid, A_NET_WM_STATE, XCB_ATOM_ATOM, 4, st);
        if (w->through && X.has_shape)
            xcb_shape_rectangles(X.c, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_INPUT, XCB_CLIP_ORDERING_UNSORTED, w->xid, 0, 0, 0, NULL);
    }
    place(w);
    if (w->kind == W_PANEL) {
        int zone = w->reserve < 0 ? thickness(w) : w->reserve;
        w->gen->used[w->mon < X.nmon ? w->mon : 0][w->edge] += zone;
    }
    win_update(w);
    if (!w->mapped) {
        uint32_t mode = w->below ? XCB_STACK_MODE_BELOW : XCB_STACK_MODE_ABOVE;
        xcb_configure_window(X.c, w->xid, XCB_CONFIG_WINDOW_STACK_MODE, &mode);
        xcb_map_window(X.c, w->xid);
        w->mapped = true;
    }
    if ((w->kbd || w->keys) && !key_open()) w->kbd = w->keys = false;
    if (w->grab || w->kbd) try_grab(w);
}

/* ================= paint ================= */

/* Gambar ulang kanvas yang kotor atau berubah ukuran. true = draw() mengubah
 * pohon, jadi penelusuran ini tidak aman dilanjutkan dan harus diulang. */
static bool canvas_walk(Node *n) {
    static int tries;
    if (!n->visible || !n->laid) return false;
    if (n->type == N_CANVAS && n->w > 0 && n->h > 0 && (n->imgdirty || !n->img ||
            cairo_image_surface_get_width(n->img) != n->w || cairo_image_surface_get_height(n->img) != n->h)) {
        Gen *g = n->gen;
        int count = g->count, wid = node_win(n)->id;
        uint32_t serial = g->serial;
        if (tries > 8) { n->imgdirty = false; return false; }
        canvas_draw(n);
        Win *w = win_by_id(g, wid);
        if (!w || g->count != count || g->serial != serial || w->layout) { tries++; return true; }
    }
    for (Node *c = n->first; c; c = c->next) if (canvas_walk(c)) return true;
    if (!n->parent) tries = 0;
    return false;
}

void win_update(Win *w) {
    if (!w->root || !w->xid) return;
    if (w->layout) {
        w->layout = false;
        node_measure(w->root);
        place(w);
        int *g = w->margin;
        if (w->kind == W_PANEL) node_arrange(w->root, g[3], g[0], w->w - g[1] - g[3], w->h - g[0] - g[2]);
        else node_arrange(w->root, 0, 0, w->w, w->h);
    }
    if (canvas_walk(w->root)) { win_update(w); return; }    /* draw() mengubah pohon: ulangi */
    if (cairo_region_is_empty(w->dmg)) return;

    if (!w->pix || w->pixw != w->w || w->pixh != w->h) {
        if (w->pix) xcb_free_pixmap(X.c, w->pix);
        w->pix = xcb_generate_id(X.c);
        w->pixw = w->w; w->pixh = w->h;
        xcb_create_pixmap(X.c, X.depth, w->pix, w->xid, w->w, w->h);
        win_damage_all(w);
    }
    cairo_rectangle_int_t all = { 0, 0, w->w, w->h };
    cairo_region_intersect_rectangle(w->dmg, &all);
    int n = cairo_region_num_rectangles(w->dmg);
    if (!n) return;

    cairo_surface_t *s = cairo_xcb_surface_create(X.c, w->pix, X.visual, w->w, w->h);
    cairo_t *cr = cairo_create(s);
    for (int i = 0; i < n; i++) {
        cairo_rectangle_int_t r;
        cairo_region_get_rectangle(w->dmg, i, &r);
        cairo_rectangle(cr, r.x, r.y, r.width, r.height);
        g_stats.pixels += (uint64_t)r.width * r.height;
    }
    cairo_clip(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    if (X.cm_owner && X.depth == 32) cairo_set_source_rgba(cr, 0, 0, 0, 0);
    else {
        cairo_set_source_rgb(cr, 0, 0, 0);
        if (X.wall) {                       /* pseudo-transparansi: potongan wallpaper */
            cairo_set_source_surface(cr, X.wall, -w->x, -w->y);
            cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_REPEAT);
        }
    }
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    node_paint(w->root, cr, w->dmg);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    cairo_surface_destroy(s);

    for (int i = 0; i < n; i++) {
        cairo_rectangle_int_t r;
        cairo_region_get_rectangle(w->dmg, i, &r);
        xcb_copy_area(X.c, w->pix, w->xid, w->gc, r.x, r.y, r.x, r.y, r.width, r.height);
    }
    cairo_region_destroy(w->dmg);
    w->dmg = cairo_region_create();
    g_stats.frames++;
}

/* ================= input ================= */

static bool inside(Node *n, double x, double y) {
    return n->visible && n->laid && x >= n->x && y >= n->y && x < n->x + n->w && y < n->y + n->h;
}
/* titik di koordinat induk -> koordinat n (membalik transformasinya sendiri saja) */
static void into(Node *n, double *x, double *y) {
    if (!n->xf) return;
    Node *p = n->parent;
    n->parent = NULL;
    node_local(n, x, y);
    n->parent = p;
}
static Node *hit(Node *n, double x, double y) {
    if (!n->visible || !n->laid) return NULL;
    into(n, &x, &y);
    bool in = inside(n, x, y);
    if (!in && (n->clip || !n->spill)) return NULL;
    Node *found = in ? n : NULL;
    for (Node *c = n->first; c; c = c->next) { Node *h = hit(c, x, y); if (h) found = h; }
    return found;
}

/* Callback bisa menghapus node, jadi event dikumpulkan sebagai id dulu. */
typedef struct { double id; int ev; } Pending;
static Pending pend[128];
static int npend;

static void hover_walk(Node *n, bool in, double x, double y) {
    into(n, &x, &y);
    bool can = in;                          /* induk ber-clip menutup jalan ke bawah */
    in = in && inside(n, x, y);
    if (!in && !n->hov && !n->spill) return;
    if (in != n->hov) {
        n->hov = in;
        int ev = in ? EV_ENTER : EV_LEAVE;
        if (n->ev[ev] != LUA_NOREF && npend < 128) pend[npend++] = (Pending){ node_id(n), ev };
    }
    if (in && n->ev[EV_MOTION] != LUA_NOREF && npend < 128) pend[npend++] = (Pending){ node_id(n), EV_MOTION };
    for (Node *c = n->first; c; c = c->next) hover_walk(c, in || (can && n->spill && !n->clip), x, y);
}

static bool fire(Gen *g, double id, int ev, int x, int y, int arg) {
    Node *n = node_get(g, id);
    if (!n || n->ev[ev] == LUA_NOREF) return false;
    lua_State *L = g->L;
    lua_pushnumber(L, id);
    lua_pushinteger(L, arg);
    double lx = x, ly = y;
    node_local(n, &lx, &ly);
    lua_pushnumber(L, floor(lx) - n->x); lua_pushnumber(L, floor(ly) - n->y);
    lua_pushinteger(L, n->w); lua_pushinteger(L, n->h);
    lua_callref(g, n->ev[ev], 6);
    return true;
}

/* Seret-dan-lepas antar aplikasi (XDND). Yazna tidak menerima file-nya, hanya
 * memberi tahu widget yang dilewati, misalnya tombol taskbar yang lalu memunculkan
 * window tujuan. Selama menyeret, pointer dipegang aplikasi asal, jadi tidak ada
 * event hover biasa. */
static double dnd_on[16];                   /* widget yang sedang dilewati, terdalam dulu */
static int dnd_n;

static void dnd_over(Win *w, int x, int y) {        /* w NULL = pergi */
    double now[16] = {0}, old[16];
    int nn = 0, on = dnd_n;
    for (Node *n = w && w->root ? hit(w->root, x, y) : NULL; n && nn < 16; n = n->parent)
        if (n->ev[EV_OVER] != LUA_NOREF || n->ev[EV_AWAY] != LUA_NOREF) now[nn++] = node_id(n);
    memcpy(old, dnd_on, sizeof old);
    memcpy(dnd_on, now, sizeof now); dnd_n = nn;    /* dicatat dulu: callback bisa menghapus node */
    for (int i = 0; i < on; i++) {
        int j = 0;
        while (j < nn && now[j] != old[i]) j++;
        if (j == nn) fire(g_gen, old[i], EV_AWAY, x, y, 0);
    }
    for (int i = nn - 1; i >= 0; i--) {
        int j = 0;
        while (j < on && old[j] != now[i]) j++;
        if (j == on) fire(g_gen, now[i], EV_OVER, x, y, 0);
    }
}

static bool dnd_message(Win *w, xcb_client_message_event_t *m) {
    const uint32_t *d = m->data.data32;
    xcb_client_message_event_t r = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = d[0] };
    r.data.data32[0] = w->xid;
    if (m->type == X.atom[AXdndEnter]) return true;
    if (m->type == X.atom[AXdndPosition]) {
        r.type = X.atom[AXdndStatus];       /* bit 0 mati: file tidak diterima di sini; bit 1: tetap kabari tiap gerakan */
        r.data.data32[1] = 2;
        xcb_send_event(X.c, 0, d[0], 0, (char *)&r);
        dnd_over(w, (int)(d[2] >> 16) - w->x, (int)(d[2] & 0xffff) - w->y);
        return true;
    }
    if (m->type == X.atom[AXdndLeave] || m->type == X.atom[AXdndDrop]) {
        if (m->type == X.atom[AXdndDrop]) {
            r.type = X.atom[AXdndFinished];
            xcb_send_event(X.c, 0, d[0], 0, (char *)&r);
        }
        dnd_over(NULL, -1, -1);
        return true;
    }
    return false;
}

static double drag_id = -1;                 /* node yang sedang digeser */
static xcb_window_t drag_win;

static void motion(Win *w, int x, int y) {
    if (!w->root) return;
    if (drag_id >= 0) {
        if (w->xid == drag_win && !fire(g_gen, drag_id, EV_DRAG, x, y, 1)) drag_id = -1;
        return;
    }
    npend = 0;
    hover_walk(w->root, x >= 0, x, y);
    Node *n = x >= 0 ? hit(w->root, x, y) : NULL;
    int cur = 1;
    for (; n; n = n->parent) {
        if (n->cursor) { cur = n->cursor; break; }
        if (n->ev[EV_CLICK] != LUA_NOREF || n->ev[EV_DRAG] != LUA_NOREF) { cur = 2; break; }
    }
    if (cur != w->cursor) {
        w->cursor = cur;
        xcb_cursor_t c = x_cursor(cur);
        xcb_change_window_attributes(X.c, w->xid, XCB_CW_CURSOR, &c);
    }
    /* yang ditinggalkan diberi tahu lebih dulu, tidak peduli urutan node */
    for (int go = 0; go < 2; go++) for (int i = 0; i < npend; i++) if ((pend[i].ev != EV_LEAVE) == go) fire(g_gen, pend[i].id, pend[i].ev, x, y, 0);
}

/* hanya posisi mouse terakhir dalam satu batch yang diproses */
static xcb_window_t mo_win; static int mo_x, mo_y;
void win_motion_flush(void) {
    Win *w = win_by_xid(mo_win);
    mo_win = 0;
    if (w) motion(w, mo_x, mo_y);
}

static void close_popup(Win *w) {
    int ref = w->close_ref;
    if (ref != LUA_NOREF) lua_callref(w->gen, ref, 0);
}

static void press(xcb_button_press_event_t *e) {
    Win *w = win_by_xid(e->event), *grab = NULL;
    if (!w || !w->root) return;
    for (Win *p = g_gen->wins; p; p = p->next) if (p->grab) grab = p;
    int gid = grab ? grab->id : 0;
    bool in = e->event_x >= 0 && e->event_y >= 0 && e->event_x < w->w && e->event_y < w->h;
    int b = e->detail, ev = b >= 4 && b <= 7 ? EV_SCROLL : EV_CLICK;
    bool handled = false;
    Node *n = in ? hit(w->root, e->event_x, e->event_y) : NULL;
    while (n && (n->ev[ev] == LUA_NOREF || (ev == EV_SCROLL && n->soft_wheel && node_in_scroll(n))) && !(ev == EV_SCROLL && n->scroll_on && node_scroll(n, b == 4 || b == 6 ? -56 : 56)) && (b != 1 || n->ev[EV_DRAG] == LUA_NOREF)) n = n->parent;
    if (n && b == 1 && n->ev[EV_DRAG] != LUA_NOREF) {
        drag_id = node_id(n); drag_win = w->xid;
        fire(g_gen, drag_id, EV_DRAG, e->event_x, e->event_y, 0);
        return;
    }
    bool in_grab = in && w == grab;
    if (n && ev == EV_SCROLL && n->ev[ev] == LUA_NOREF) return;     /* sudah digulir */
    if (n) handled = fire(g_gen, node_id(n), ev, e->event_x, e->event_y, ev == EV_SCROLL ? (b == 4 || b == 6 ? 1 : -1) : b);
    /* klik di luar popup menutupnya, kecuali klik itu sudah ditangani widget lain */
    if (gid && !in_grab && !handled && ev == EV_CLICK) {
        xcb_window_t at = in ? e->event : 0;    /* tutup dari yang teratas sampai popup yang diklik */
        for (int guard = 0; guard < 16; guard++) {
            grab = NULL;
            for (Win *p = g_gen->wins; p; p = p->next) if (p->grab) grab = p;
            if (!grab || grab->xid == at) break;
            close_popup(grab);
        }
    }
}

void win_event(xcb_generic_event_t *e) {
    uint8_t t = e->response_type & 0x7f;
    if (t == XCB_MOTION_NOTIFY) {
        xcb_motion_notify_event_t *m = (void *)e;
        if (mo_win && mo_win != m->event) win_motion_flush();
        mo_win = m->event; mo_x = m->event_x; mo_y = m->event_y;
        return;
    }
    win_motion_flush();
    switch (t) {
    case XCB_EXPOSE: {
        xcb_expose_event_t *x = (void *)e;
        Win *w = win_by_xid(x->window);
        if (w && w->pix) xcb_copy_area(X.c, w->pix, w->xid, w->gc, x->x, x->y, x->x, x->y, x->width, x->height);
        break; }
    case XCB_CONFIGURE_NOTIFY: {
        xcb_configure_notify_event_t *c = (void *)e;
        Win *w = win_by_xid(c->window);
        if (!w) break;
        if (c->width != w->w || c->height != w->h) {     /* WM punya keputusan akhir atas ukuran */
            w->w = c->width; w->h = c->height;
            w->layout = true;
            win_damage_all(w);
        }
        int nx = c->x, ny = c->y;
        if (w->kind == W_PANEL && !(e->response_type & 0x80)) {   /* bisa di-reparent: cari posisi root */
            xcb_translate_coordinates_reply_t *r = xcb_translate_coordinates_reply(X.c,
                xcb_translate_coordinates(X.c, w->xid, X.scr->root, 0, 0), NULL);
            if (r) { nx = r->dst_x; ny = r->dst_y; }
            free(r);
        }
        if (nx != w->x || ny != w->y) { w->x = nx; w->y = ny; if (X.wall) win_damage_all(w); }
        break; }
    case XCB_BUTTON_PRESS: press((void *)e); break;
    case XCB_BUTTON_RELEASE: {
        xcb_button_release_event_t *r = (void *)e;
        if (drag_id < 0 || r->detail != 1) break;
        double id = drag_id;
        drag_id = -1;
        fire(g_gen, id, EV_RELEASE, r->event_x, r->event_y, 0);
        Win *w = win_by_xid(r->event);
        if (w) motion(w, r->event_x, r->event_y);
        break; }
    case XCB_CLIENT_MESSAGE: {
        xcb_client_message_event_t *m = (void *)e;
        Win *w = win_by_xid(m->window);
        if (w && dnd_message(w, m)) break;
        if (w && m->type == X.atom[AWM_PROTOCOLS] && m->data.data32[0] == X.atom[AWM_DELETE_WINDOW]) close_popup(w);
        break; }
    case XCB_KEY_PRESS: key_event((void *)e); break;
    case XCB_SELECTION_NOTIFY: paste_event((void *)e); break;
    case XCB_LEAVE_NOTIFY: {
        xcb_leave_notify_event_t *l = (void *)e;
        Win *w = win_by_xid(l->event);
        /* LeaveNotify karena grab popup bukan berarti mouse benar-benar pergi */
        if (w && l->mode == XCB_NOTIFY_MODE_NORMAL) motion(w, -1, -1);
        break; }
    }
}
