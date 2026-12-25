/* x11.c — semua yang berhubungan dengan server X & window manager. */
#include "yazna.h"
#include <cairo/cairo-xcb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/randr.h>
#include <xcb/shape.h>
#include <xcb/xfixes.h>

X11 X;

static xcb_visualtype_t *find_visual(uint8_t depth, xcb_visualid_t id) {
    xcb_depth_iterator_t d = xcb_screen_allowed_depths_iterator(X.scr);
    for (; d.rem; xcb_depth_next(&d)) {
        if (depth && d.data->depth != depth) continue;
        xcb_visualtype_iterator_t v = xcb_depth_visuals_iterator(d.data);
        for (; v.rem; xcb_visualtype_next(&v))
            if (id ? v.data->visual_id == id : v.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR)
                return v.data;
    }
    return NULL;
}

xcb_visualtype_t *x_visual(xcb_visualid_t id, uint8_t *depth) {
    xcb_depth_iterator_t d = xcb_screen_allowed_depths_iterator(X.scr);
    for (; d.rem; xcb_depth_next(&d)) {
        xcb_visualtype_iterator_t v = xcb_depth_visuals_iterator(d.data);
        for (; v.rem; xcb_visualtype_next(&v)) if (v.data->visual_id == id) { *depth = d.data->depth; return v.data; }
    }
    return NULL;
}

xcb_get_property_reply_t *x_prop(xcb_window_t w, xcb_atom_t a, xcb_atom_t type, uint32_t len) {
    return xcb_get_property_reply(X.c, xcb_get_property(X.c, 0, w, a, type, 0, len), NULL);
}
static uint32_t prop_u32(xcb_get_property_reply_t *r, uint32_t def) {
    uint32_t v = r && xcb_get_property_value_length(r) >= 4 ? *(uint32_t *)xcb_get_property_value(r) : def;
    free(r);
    return v;
}

static void select_mask(xcb_window_t w, uint32_t mask) {
    xcb_change_window_attributes(X.c, w, XCB_CW_EVENT_MASK, &mask);
}

static void find_compositor(void) {
    xcb_get_selection_owner_reply_t *r =
        xcb_get_selection_owner_reply(X.c, xcb_get_selection_owner(X.c, X.cm_atom), NULL);
    X.cm_owner = r ? r->owner : 0;
    free(r);
}

void x_wallpaper(void) {
    if (X.wall) cairo_surface_destroy(X.wall);
    X.wall = NULL;
    if (X.cm_owner) return;                 /* ada compositor: alpha asli, tak perlu ini */
    xcb_pixmap_t p = prop_u32(x_prop(X.scr->root, X.atom[A_XROOTPMAP_ID], XCB_ATOM_PIXMAP, 1), 0);
    if (!p) return;
    xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(X.c, xcb_get_geometry(X.c, p), NULL);
    if (g && g->depth == X.scr->root_depth)
        X.wall = cairo_xcb_surface_create(X.c, p, X.root_visual, g->width, g->height);
    free(g);
}

void x_monitors(void) {
    xcb_get_property_reply_t *i3 = x_prop(X.scr->root, X.atom[AI3_SOCKET_PATH], XCB_ATOM_ANY, 1);
    X.i3 = i3 && i3->type;
    free(i3);
    X.nmon = 0;
    xcb_randr_get_monitors_reply_t *r = !X.randr_event ? NULL :
        xcb_randr_get_monitors_reply(X.c, xcb_randr_get_monitors(X.c, X.scr->root, 1), NULL);
    if (r) {
        xcb_randr_monitor_info_iterator_t it = xcb_randr_get_monitors_monitors_iterator(r);
        for (; it.rem && X.nmon < MAX_MON; xcb_randr_monitor_info_next(&it)) {
            Mon *m = &X.mon[X.nmon];
            if (!it.data->width || !it.data->height) continue;
            *m = (Mon){ it.data->x, it.data->y, it.data->width, it.data->height, "", it.data->primary };
            xcb_get_atom_name_reply_t *n =
                xcb_get_atom_name_reply(X.c, xcb_get_atom_name(X.c, it.data->name), NULL);
            if (n) snprintf(m->name, sizeof m->name, "%.*s", xcb_get_atom_name_name_length(n), xcb_get_atom_name_name(n));
            free(n);
            X.nmon++;
        }
        free(r);
    }
    xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(X.c, xcb_get_geometry(X.c, X.scr->root), NULL);
    if (g) { X.scr->width_in_pixels = g->width; X.scr->height_in_pixels = g->height; }
    free(g);
    if (!X.nmon) {
        X.nmon = 1;
        X.mon[0] = (Mon){ 0, 0, X.scr->width_in_pixels, X.scr->height_in_pixels, "screen", true };
    }
}

xcb_cursor_t x_cursor(int kind) {
    static const uint8_t glyph[] = { 68, 68, 60, 152, 52, 34, 108, 116, 150 };
    static xcb_cursor_t made[sizeof glyph];
    if (kind < 0 || kind >= (int)sizeof glyph) kind = 0;
    if (!made[kind]) {
        xcb_font_t f = xcb_generate_id(X.c);
        xcb_open_font(X.c, f, 6, "cursor");
        made[kind] = xcb_generate_id(X.c);
        xcb_create_glyph_cursor(X.c, made[kind], f, f, glyph[kind], glyph[kind] + 1, 0, 0, 0, 65535, 65535, 65535);
        xcb_close_font(X.c, f);
    }
    return made[kind];
}

bool x_init(void) {
    int sn;
    X.c = xcb_connect(NULL, &sn);
    if (xcb_connection_has_error(X.c)) return false;
    int num = sn;
    xcb_screen_iterator_t si = xcb_setup_roots_iterator(xcb_get_setup(X.c));
    while (sn-- > 0 && si.rem > 1) xcb_screen_next(&si);
    X.scr = si.data;
    X.debug = getenv("YAZNA_DEBUG");

    /* Nama atom + panjangnya dihasilkan makro. Panjang tidak pernah ditulis
     * tangan, jadi tidak bisa salah hitung. Semua request dikirim sekaligus. */
    static const struct { const char *s; uint16_t n; } names[] = {
#define X(a) { #a, sizeof #a - 1 },
        ATOMS(X)
#undef X
    };
    xcb_intern_atom_cookie_t ck[ATOM_N];
    for (int i = 0; i < ATOM_N; i++) ck[i] = xcb_intern_atom(X.c, 0, names[i].n, names[i].s);
    char cm[32];
    int cn = snprintf(cm, sizeof cm, "_NET_WM_CM_S%d", num);
    xcb_intern_atom_cookie_t cc = xcb_intern_atom(X.c, 0, cn, cm);
    cn = snprintf(cm, sizeof cm, "_NET_SYSTEM_TRAY_S%d", num);
    xcb_intern_atom_cookie_t tc = xcb_intern_atom(X.c, 0, cn, cm);
    for (int i = 0; i < ATOM_N; i++) {
        xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(X.c, ck[i], NULL);
        X.atom[i] = r ? r->atom : 0;
        free(r);
    }
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(X.c, cc, NULL);
    X.cm_atom = r ? r->atom : 0;
    free(r);
    r = xcb_intern_atom_reply(X.c, tc, NULL);
    X.tray_atom = r ? r->atom : 0;
    free(r);

    X.root_visual = find_visual(0, X.scr->root_visual);
    X.visual = find_visual(32, 0);
    X.depth = 32;
    if (!X.visual) { X.visual = X.root_visual; X.depth = X.scr->root_depth; }
    X.cmap = xcb_generate_id(X.c);
    xcb_create_colormap(X.c, XCB_COLORMAP_ALLOC_NONE, X.cmap, X.scr->root, X.visual->visual_id);


    const xcb_query_extension_reply_t *q = xcb_get_extension_data(X.c, &xcb_randr_id);
    if (q && q->present) {
        X.randr_event = q->first_event;
        free(xcb_randr_query_version_reply(X.c, xcb_randr_query_version(X.c, 1, 5), NULL));
        xcb_randr_select_input(X.c, X.scr->root, XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE);
    }
    q = xcb_get_extension_data(X.c, &xcb_xfixes_id);
    if (q && q->present) {                  /* compositor menyala/mati saat yazna berjalan */
        X.xfixes_event = q->first_event;
        free(xcb_xfixes_query_version_reply(X.c, xcb_xfixes_query_version(X.c, 5, 0), NULL));
        for (int i = 0; i < 2; i++) xcb_xfixes_select_selection_input(X.c, X.scr->root, i ? X.tray_atom : X.cm_atom, XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
            XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY | XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE);
    }
    q = xcb_get_extension_data(X.c, &xcb_shape_id);
    X.has_shape = q && q->present;

    select_mask(X.scr->root, XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY);
    find_compositor();
    x_wallpaper();
    x_monitors();
    X.wm_dirty = true;
    return true;
}

void x_root_msg(xcb_window_t w, xcb_atom_t type, uint32_t a, uint32_t b) {
    xcb_client_message_event_t e = {
        .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = w, .type = type };
    e.data.data32[0] = a; e.data.data32[1] = b;
    xcb_send_event(X.c, 0, X.scr->root,
        XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT, (char *)&e);
}

/* ---------- EWMH: berlaku sama untuk i3, openbox, bspwm, dll. ---------- */

#define MAX_DESK 64
#define MAX_CLI 256

static void push_str(lua_State *L, const char *k, xcb_get_property_reply_t *r) {
    if (r && xcb_get_property_value_length(r) > 0)
        lua_pushlstring(L, xcb_get_property_value(r), xcb_get_property_value_length(r));
    else lua_pushliteral(L, "");
    lua_setfield(L, -2, k);
}

void x_push_wm(lua_State *L, bool want_windows) {
    xcb_window_t root = X.scr->root;
    int count[MAX_DESK] = {0};
    bool urgent[MAX_DESK] = {0};
    static xcb_window_t seen[MAX_CLI];
    static int nseen;

    uint32_t cur = prop_u32(x_prop(root, X.atom[A_NET_CURRENT_DESKTOP], XCB_ATOM_CARDINAL, 1), 0);
    uint32_t n = prop_u32(x_prop(root, X.atom[A_NET_NUMBER_OF_DESKTOPS], XCB_ATOM_CARDINAL, 1), 1);
    if (n > MAX_DESK) n = MAX_DESK;

    /* properti semua client diminta sekaligus: satu round-trip, bukan 3 x N */
    xcb_get_property_reply_t *cl = x_prop(root, X.atom[A_NET_CLIENT_LIST], XCB_ATOM_WINDOW, MAX_CLI);
    int nc = cl ? xcb_get_property_value_length(cl) / 4 : 0;
    xcb_window_t *cw = cl ? xcb_get_property_value(cl) : NULL;
    xcb_get_property_cookie_t kd[MAX_CLI], kh[MAX_CLI], kt[MAX_CLI], kc[MAX_CLI], kst[MAX_CLI];
    bool list = want_windows;
    for (int i = 0; i < nc; i++) {
        bool known = false;
        for (int j = 0; j < nseen; j++) if (seen[j] == cw[i]) { known = true; break; }
        if (!known && !win_by_xid(cw[i])) select_mask(cw[i], XCB_EVENT_MASK_PROPERTY_CHANGE);
        kd[i] = xcb_get_property(X.c, 0, cw[i], X.atom[A_NET_WM_DESKTOP], XCB_ATOM_CARDINAL, 0, 1);
        if (list) {
            kt[i] = xcb_get_property(X.c, 0, cw[i], X.atom[A_NET_WM_NAME], X.atom[AUTF8_STRING], 0, 128);
            kc[i] = xcb_get_property(X.c, 0, cw[i], XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 0, 64);
            kst[i] = xcb_get_property(X.c, 0, cw[i], X.atom[A_NET_WM_STATE], XCB_ATOM_ATOM, 0, 16);
        }
        kh[i] = xcb_get_property(X.c, 0, cw[i], XCB_ATOM_WM_HINTS, XCB_ATOM_WM_HINTS, 0, 1);
    }
    if (list) lua_createtable(L, nc, 0);
    int nl = 0;
    for (int i = 0; i < nc; i++) {
        uint32_t d = prop_u32(xcb_get_property_reply(X.c, kd[i], NULL), ~0u);
        uint32_t h = prop_u32(xcb_get_property_reply(X.c, kh[i], NULL), 0);
        if (d < n && !win_by_xid(cw[i])) { count[d]++; if (h & 256) urgent[d] = true; }
        if (!list) continue;
        xcb_get_property_reply_t *t = xcb_get_property_reply(X.c, kt[i], NULL), *k = xcb_get_property_reply(X.c, kc[i], NULL), *s = xcb_get_property_reply(X.c, kst[i], NULL);
        if (!win_by_xid(cw[i]) || win_by_xid(cw[i])->kind == W_FLOAT) {
            bool hidden = false, skip = false;
            for (int j = 0; s && j < xcb_get_property_value_length(s) / 4; j++) {
                xcb_atom_t a = ((xcb_atom_t *)xcb_get_property_value(s))[j];
                hidden |= a == X.atom[A_NET_WM_STATE_HIDDEN]; skip |= a == X.atom[A_NET_WM_STATE_SKIP_TASKBAR];
            }
            if (!skip) {
                lua_createtable(L, 0, 6);
                if (!t || !xcb_get_property_value_length(t)) { free(t); t = x_prop(cw[i], XCB_ATOM_WM_NAME, XCB_ATOM_ANY, 128); }
                push_str(L, "title", t);
                int kl = k ? xcb_get_property_value_length(k) : 0;
                const char *kp = k ? xcb_get_property_value(k) : "";
                int sk = kl ? (int)strnlen(kp, kl) + 1 : 0;
                if (sk < kl) lua_pushlstring(L, kp + sk, strnlen(kp + sk, kl - sk)); else lua_pushliteral(L, "");
                lua_setfield(L, -2, "class");
                lua_pushnumber(L, cw[i]); lua_setfield(L, -2, "id");
                lua_pushinteger(L, d == ~0u ? 0 : (int)d + 1); lua_setfield(L, -2, "desktop");   /* 0 = di semua desktop */
                lua_pushboolean(L, h & 256); lua_setfield(L, -2, "urgent");
                lua_pushboolean(L, hidden); lua_setfield(L, -2, "minimized");
                lua_rawseti(L, -2, ++nl);
            }
        }
        free(t); free(k); free(s);
    }
    if (list) preview_track(cw, nc);
    nseen = nc;
    if (nc > 0) memcpy(seen, cw, nc * sizeof *cw);
    free(cl);

    lua_newtable(L);
    if (list) { lua_insert(L, -2); lua_setfield(L, -2, "windows"); }
    lua_pushinteger(L, cur + 1);
    lua_setfield(L, -2, "current");
    lua_pushinteger(L, tray_count());
    lua_setfield(L, -2, "tray");

    xcb_get_property_reply_t *nm = x_prop(root, X.atom[A_NET_DESKTOP_NAMES], X.atom[AUTF8_STRING], 1024);
    const char *p = nm ? xcb_get_property_value(nm) : NULL, *end = p ? p + xcb_get_property_value_length(nm) : NULL;
    lua_createtable(L, n, 0);
    for (uint32_t i = 0; i < n; i++) {
        lua_createtable(L, 0, 5);
        size_t l = p && p < end ? strnlen(p, end - p) : 0;
        if (l) lua_pushlstring(L, p, l); else lua_pushfstring(L, "%d", (int)i + 1);
        lua_setfield(L, -2, "name");
        if (p) p += l + 1;
        lua_pushinteger(L, i + 1);     lua_setfield(L, -2, "index");
        lua_pushboolean(L, i == cur);  lua_setfield(L, -2, "current");
        lua_pushinteger(L, count[i]);  lua_setfield(L, -2, "windows");
        lua_pushboolean(L, urgent[i]); lua_setfield(L, -2, "urgent");
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "desktops");
    free(nm);

    xcb_window_t act = prop_u32(x_prop(root, X.atom[A_NET_ACTIVE_WINDOW], XCB_ATOM_WINDOW, 1), 0);
    xcb_get_property_reply_t *t = NULL, *k = NULL;
    if (act) {
        t = x_prop(act, X.atom[A_NET_WM_NAME], X.atom[AUTF8_STRING], 256);
        if (!t || !xcb_get_property_value_length(t)) { free(t); t = x_prop(act, XCB_ATOM_WM_NAME, XCB_ATOM_ANY, 256); }
        k = x_prop(act, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 128);
    }
    push_str(L, "title", t);
    lua_pushnumber(L, act); lua_setfield(L, -2, "active");
    int kl = k ? xcb_get_property_value_length(k) : 0;
    const char *ks = k ? xcb_get_property_value(k) : "";
    int skip = kl ? (int)strnlen(ks, kl) + 1 : 0;      /* "instance\0Class\0" */
    if (skip < kl) lua_pushlstring(L, ks + skip, strnlen(ks + skip, kl - skip)); else lua_pushliteral(L, "");
    lua_setfield(L, -2, "class");
    free(t); free(k);
}

static void on_property(xcb_property_notify_event_t *e) {
    xcb_atom_t a = e->atom;
    if (e->window == X.scr->root) {
        if (a == X.atom[A_XROOTPMAP_ID]) {
            x_wallpaper();
            if (g_gen) for (Win *w = g_gen->wins; w; w = w->next) win_damage_all(w);
        } else if (a == X.atom[A_NET_ACTIVE_WINDOW]) {
            X.wm_dirty = true;
            win_active_changed();
        } else if (a == X.atom[A_NET_CURRENT_DESKTOP] || a == X.atom[A_NET_NUMBER_OF_DESKTOPS] ||
                   a == X.atom[A_NET_DESKTOP_NAMES] || a == X.atom[A_NET_ACTIVE_WINDOW] ||
                   a == X.atom[A_NET_CLIENT_LIST]) X.wm_dirty = true;
    } else if (a == X.atom[A_NET_WM_NAME] || a == XCB_ATOM_WM_NAME ||
               a == X.atom[A_NET_WM_DESKTOP] || a == XCB_ATOM_WM_HINTS || (a == X.atom[A_NET_WM_STATE] && g_gen && g_gen->want_windows)) X.wm_dirty = true;
}

static void compositor_changed(void) {
    bool had = X.cm_owner;
    find_compositor();
    x_wallpaper();
    if (had != !!X.cm_owner) preview_stop();
    if (had != !!X.cm_owner) g_reload = true;   /* cara gambar & shape berubah total */
}

static void handle(xcb_generic_event_t *e) {
    uint8_t t = e->response_type & 0x7f;
    if (t == 0) {                           /* biasanya window yang baru saja hilang: aman diabaikan */
        xcb_generic_error_t *x = (void *)e;
        if (X.debug) fprintf(stderr, "yazna: X error %d, request %d.%d, resource 0x%x\n", x->error_code, x->major_code, x->minor_code, x->resource_id);
        return;
    }
    if (X.randr_event && t == X.randr_event + XCB_RANDR_SCREEN_CHANGE_NOTIFY) {
        g_reload = true;                    /* monitor berubah: susun ulang semua panel */
        return;
    }
    if (X.xfixes_event && t == X.xfixes_event + XCB_XFIXES_SELECTION_NOTIFY) {
        if (((xcb_xfixes_selection_notify_event_t *)e)->selection == X.tray_atom) tray_owner_changed();
        else compositor_changed();
        return;
    }
    if (g_lock && lock_event(e)) return;
    if (tray_event(e) || key_layout_event(e) || preview_event(e)) return;
    switch (t) {
    case XCB_PROPERTY_NOTIFY: on_property((void *)e); break;
    default: win_event(e);
    }
}

void x_pump(void) {
    xcb_generic_event_t *e;
    while ((e = xcb_poll_for_event(X.c))) { handle(e); free(e); }
    win_motion_flush();
    if (xcb_connection_has_error(X.c)) { fprintf(stderr, "yazna: koneksi X terputus\n"); g_quit = true; }
}

/* event yang ikut terbaca saat menunggu reply; true = ada yang diproses */
bool x_pending(void) {
    xcb_generic_event_t *e = xcb_poll_for_queued_event(X.c);
    if (!e) return false;
    handle(e);
    free(e);
    return true;
}
