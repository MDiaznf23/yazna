/* tray.c — system tray XEmbed (yang dipakai i3bar juga).
 *
 * Ikon tray adalah window milik aplikasi lain yang ditanam di panel. Window anak
 * menimpa induknya apa adanya, sehingga latar transparan ikon akan melubangi
 * panel. Karena itu tiap ikon di-redirect dengan Composite: server menyimpannya
 * di pixmap, dan kita yang menumpuknya di atas panel. Klik tetap langsung
 * diterima window aplikasinya. Tidak butuh compositor seperti picom. */
#include "yazna.h"
#include <cairo/cairo-xcb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/composite.h>
#include <xcb/damage.h>
#include <xcb/xfixes.h>

#define MAX_ICON 32
typedef struct { xcb_window_t w; xcb_visualtype_t *vis; xcb_damage_damage_t dmg; bool shown; int x, y, s; } Icon;
static Icon ic[MAX_ICON];
static int n;
static xcb_window_t owner, host;            /* host = panel yang sedang ditempati */
static uint8_t damage_event;
static bool composite, probed, waiting;

static int shown(void) { int c = 0; for (int i = 0; i < n; i++) c += ic[i].shown; return c; }
int tray_width(Node *t) { int c = shown(); return c ? c * (int)t->size + (c - 1) * t->gap : 0; }

int tray_count(void) { return shown(); }

static void touch(bool layout) {
    if (layout) X.wm_dirty = true;          /* perbarui y.wm.tray */
    Node *t = g_gen ? g_gen->tray : NULL;
    Win *w = t ? node_win(t) : NULL;
    if (!w) return;
    if (layout) w->layout = true;
    node_damage(t);
}

static void probe(void) {
    probed = true;
    const xcb_query_extension_reply_t *q = xcb_get_extension_data(X.c, &xcb_composite_id);
    const xcb_query_extension_reply_t *d = xcb_get_extension_data(X.c, &xcb_damage_id);
    if (!q || !q->present || !d || !d->present) return;
    free(xcb_composite_query_version_reply(X.c, xcb_composite_query_version(X.c, 0, 4), NULL));
    free(xcb_damage_query_version_reply(X.c, xcb_damage_query_version(X.c, 1, 1), NULL));
    damage_event = d->first_event;
    composite = true;
}

static xcb_window_t park(void) { return host ? host : owner; }

static void start(void) {
    xcb_get_selection_owner_reply_t *r =
        xcb_get_selection_owner_reply(X.c, xcb_get_selection_owner(X.c, X.tray_atom), NULL);
    xcb_window_t o = r ? r->owner : 0;
    free(r);
    if (o) {
        if (!waiting) fprintf(stderr, "yazna: tray masih dipakai program lain (i3bar?); menunggu sampai dilepas\n");
        waiting = true;
        return;
    }
    waiting = false;
    if (!probed) probe();
    owner = xcb_generate_id(X.c);
    uint32_t v[] = { 0, 1, X.cmap };
    xcb_create_window(X.c, X.depth, owner, X.scr->root, -10, -10, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
        X.visual->visual_id, XCB_CW_BORDER_PIXEL | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_COLORMAP, v);
    uint32_t zero = 0, vis = composite ? X.visual->visual_id : X.scr->root_visual;
    xcb_change_property(X.c, 0, owner, X.atom[A_NET_SYSTEM_TRAY_ORIENTATION], XCB_ATOM_CARDINAL, 32, 1, &zero);
    xcb_change_property(X.c, 0, owner, X.atom[A_NET_SYSTEM_TRAY_VISUAL], XCB_ATOM_VISUALID, 32, 1, &vis);
    xcb_set_selection_owner(X.c, owner, X.tray_atom, XCB_CURRENT_TIME);
    /* umumkan: aplikasi yang sudah jalan akan memasang ikonnya */
    xcb_client_message_event_t m = { .response_type = XCB_CLIENT_MESSAGE, .format = 32,
        .window = X.scr->root, .type = X.atom[AMANAGER] };
    m.data.data32[1] = X.tray_atom; m.data.data32[2] = owner;
    xcb_send_event(X.c, 0, X.scr->root, XCB_EVENT_MASK_STRUCTURE_NOTIFY, (char *)&m);
}

/* Kembalikan ikon ke root SEBELUM panel dihancurkan; kalau tidak, window milik
 * aplikasi ikut hancur dan ikonnya tidak pernah kembali. */
void tray_stop(void) {
    if (!owner) return;
    for (int i = 0; i < n; i++) {
        /* Begitu lepas, ikon GTK memetakan diri sebagai window biasa. override_redirect
         * mencegah i3 menatanya sebagai ubin. Jangan dipasang sejak dock(): bila
         * yazna mati mendadak, aplikasi GTK-nya ikut mati (sudah diuji). */
        uint32_t at[] = { 1, 0 };
        xcb_change_window_attributes(X.c, ic[i].w, XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK, at);
        if (ic[i].dmg) xcb_damage_destroy(X.c, ic[i].dmg);
        xcb_unmap_window(X.c, ic[i].w);
        if (composite) xcb_composite_unredirect_window(X.c, ic[i].w, XCB_COMPOSITE_REDIRECT_MANUAL);
        xcb_reparent_window(X.c, ic[i].w, X.scr->root, -200, -200);
        xcb_change_save_set(X.c, XCB_SET_MODE_DELETE, ic[i].w);
    }
    n = 0; host = 0;
    /* tunggu server selesai; tanpa jeda ini aplikasi GTK bisa mati karena BadWindow */
    free(xcb_get_input_focus_reply(X.c, xcb_get_input_focus(X.c), NULL));
    xcb_destroy_window(X.c, owner);
    owner = 0;
}

static void embedded_notify(Icon *k) {
    xcb_client_message_event_t m = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = k->w, .type = X.atom[A_XEMBED] };
    m.data.data32[3] = park();
    xcb_send_event(X.c, 0, k->w, 0, (char *)&m);
}

static void read_info(Icon *k) {
    xcb_get_property_reply_t *r = x_prop(k->w, X.atom[A_XEMBED_INFO], XCB_ATOM_ANY, 2);
    bool want = !(r && xcb_get_property_value_length(r) >= 8) || (((uint32_t *)xcb_get_property_value(r))[1] & 1);
    free(r);
    if (want == k->shown) return;
    k->shown = want;
    if (want) xcb_map_window(X.c, k->w); else xcb_unmap_window(X.c, k->w);
    touch(true);
}

/* Aplikasi boleh menyembunyikan ikonnya dengan unmap, tanpa mengubah _XEMBED_INFO. Tempatnya harus ikut
 * hilang. Keadaannya ditanyakan ke server, karena reparent juga mengirim unmap lalu map. */
static void read_map(Icon *k) {
    xcb_get_window_attributes_reply_t *a = xcb_get_window_attributes_reply(X.c, xcb_get_window_attributes(X.c, k->w), NULL);
    if (!a) return;                         /* DestroyNotify menyusul */
    bool mapped = a->map_state != XCB_MAP_STATE_UNMAPPED;
    free(a);
    if (mapped == k->shown) return;
    k->shown = mapped;
    k->x = -999;
    touch(true);
}

static void dock(xcb_window_t w) {
    for (int i = 0; i < n; i++) if (ic[i].w == w) return;
    if (n == MAX_ICON || !w) return;
    xcb_get_window_attributes_reply_t *a = xcb_get_window_attributes_reply(X.c, xcb_get_window_attributes(X.c, w), NULL);
    if (!a) return;
    Icon *k = &ic[n];
    uint8_t depth;
    *k = (Icon){ .w = w, .vis = x_visual(a->visual, &depth), .x = -999 };
    free(a);
    if (!k->vis) return;
    n++;
    uint32_t at[] = { 0, XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE }, black = 0;
    xcb_change_window_attributes(X.c, w, XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK, at);
    xcb_change_save_set(X.c, XCB_SET_MODE_INSERT, w);      /* selamat walau yazna mati mendadak */
    /* latar ParentRelative dengan depth berbeda membuat reparent ditolak server */
    if (depth != X.depth) xcb_change_window_attributes(X.c, w, XCB_CW_BACK_PIXEL, &black);
    /* Pindahkan dulu, baru redirect. Selama masih anak root, window ini sudah di-redirect
     * manual oleh compositor (picom), dan permintaan kedua ditolak dengan BadAccess:
     * ikonnya lalu menimpa panel apa adanya dan latarnya berlubang. */
    xcb_reparent_window(X.c, w, park(), 0, 0);
    if (composite) {
        xcb_composite_redirect_window(X.c, w, XCB_COMPOSITE_REDIRECT_MANUAL);
        k->dmg = xcb_generate_id(X.c);
        xcb_damage_create(X.c, k->dmg, w, XCB_DAMAGE_REPORT_LEVEL_NON_EMPTY);
    }
    embedded_notify(k);
    read_info(k);
}

static void drop(int i) {
    if (ic[i].dmg) xcb_damage_destroy(X.c, ic[i].dmg);
    memmove(&ic[i], &ic[i + 1], (--n - i) * sizeof *ic);
    touch(true);
}

/* Cocokkan window ikon dengan node tray di config yang aktif. */
void tray_sync(void) {
    Node *t = g_gen ? g_gen->tray : NULL;
    if (!t) { tray_stop(); waiting = false; return; }
    if (!owner) { if (!waiting) start(); if (!owner) return; }
    Win *w = node_win(t);
    xcb_window_t h = w ? w->xid : 0;
    if (h != host) {
        host = h;
        for (int i = 0; i < n; i++) {
            xcb_reparent_window(X.c, ic[i].w, park(), 0, 0);
            embedded_notify(&ic[i]);
            if (ic[i].shown) xcb_map_window(X.c, ic[i].w);
            ic[i].x = -999;
        }
    }
    if (!h || !t->laid) return;
    int x = t->x, s = t->size, y = t->y + (t->h - s) / 2;
    for (int i = 0; i < n; i++) {
        if (!ic[i].shown) continue;
        if (ic[i].x != x || ic[i].y != y || ic[i].s != s) {
            uint32_t v[] = { x, y, s, s };
            xcb_configure_window(X.c, ic[i].w, 15, v);
            ic[i].x = x; ic[i].y = y; ic[i].s = s;
            touch(false);
        }
        x += s + t->gap;
    }
}

void tray_host_gone(xcb_window_t x) {       /* panel ini akan dihancurkan */
    if (!owner || x != host) return;
    host = 0;
    for (int i = 0; i < n; i++) xcb_reparent_window(X.c, ic[i].w, owner, 0, 0);
}

void tray_paint(Node *t, cairo_t *cr) {
    if (!composite) return;                 /* ikon tampil sendiri sebagai window anak */
    /* Posisi diambil dari node, bukan dari ic[].x: window ikonnya baru dipindah tray_sync()
     * setelah bar digambar, jadi ic[].x masih posisi lama dan ikonnya tertinggal di sana. */
    int x = t->x, y = t->y + (t->h - (int)t->size) / 2;
    for (int i = 0; i < n; i++) {
        if (!ic[i].shown) continue;
        int at = x;
        x += (int)t->size + t->gap;
        if (ic[i].x == -999) continue;
        /* Pixmap diminta baru tiap kali: server menggantinya saat resize/remap.
         * Bila ikon baru saja hilang, permintaannya gagal tanpa akibat. */
        xcb_pixmap_t p = xcb_generate_id(X.c);
        xcb_composite_name_window_pixmap(X.c, ic[i].w, p);
        cairo_surface_t *s = cairo_xcb_surface_create(X.c, p, ic[i].vis, ic[i].s, ic[i].s);
        cairo_set_source_surface(cr, s, at, y);
        cairo_paint(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_surface_finish(s);
        cairo_surface_destroy(s);
        xcb_free_pixmap(X.c, p);
    }
}

void tray_owner_changed(void) { waiting = false; }

bool tray_event(xcb_generic_event_t *e) {
    uint8_t t = e->response_type & 0x7f;
    if (!owner) return false;
    if (composite && t == damage_event + XCB_DAMAGE_NOTIFY) {
        xcb_damage_subtract(X.c, ((xcb_damage_notify_event_t *)e)->damage, 0, 0);
        touch(false);
        return true;
    }
    xcb_window_t w = 0;
    switch (t) {
    case XCB_CLIENT_MESSAGE: {
        xcb_client_message_event_t *m = (void *)e;
        if (m->window != owner || m->type != X.atom[A_NET_SYSTEM_TRAY_OPCODE]) return false;
        if (m->data.data32[1] == 0) dock(m->data.data32[2]);
        return true; }
    case XCB_SELECTION_CLEAR:
        if (((xcb_selection_clear_event_t *)e)->owner == owner) { tray_stop(); waiting = true; }
        return true;
    case XCB_DESTROY_NOTIFY: w = ((xcb_destroy_notify_event_t *)e)->window; break;
    case XCB_PROPERTY_NOTIFY: w = ((xcb_property_notify_event_t *)e)->window; break;
    case XCB_CONFIGURE_NOTIFY: w = ((xcb_configure_notify_event_t *)e)->window; break;
    case XCB_REPARENT_NOTIFY: w = ((xcb_reparent_notify_event_t *)e)->window; break;
    case XCB_UNMAP_NOTIFY: w = ((xcb_unmap_notify_event_t *)e)->window; break;
    case XCB_MAP_NOTIFY: w = ((xcb_map_notify_event_t *)e)->window; break;
    default: return false;
    }
    for (int i = 0; i < n; i++) {
        if (ic[i].w != w) continue;
        if (t == XCB_DESTROY_NOTIFY) drop(i);
        else if (t == XCB_REPARENT_NOTIFY) {
            /* induknya sekarang, bukan yang di event: panelnya bisa sudah berganti lagi sejak itu */
            xcb_query_tree_reply_t *q = xcb_query_tree_reply(X.c, xcb_query_tree(X.c, w), NULL);
            if (q && q->parent != host && q->parent != owner) {      /* aplikasi menarik ikonnya sendiri */
                if (composite) xcb_composite_unredirect_window(X.c, w, XCB_COMPOSITE_REDIRECT_MANUAL);
                drop(i);
            }
            free(q);
        } else if (t == XCB_PROPERTY_NOTIFY) {
            if (((xcb_property_notify_event_t *)e)->atom == X.atom[A_XEMBED_INFO]) read_info(&ic[i]);
        } else if (t == XCB_UNMAP_NOTIFY || t == XCB_MAP_NOTIFY) read_map(&ic[i]);
        else {
            xcb_configure_notify_event_t *c = (void *)e;
            if (ic[i].x != -999 && (c->width != ic[i].s || c->height != ic[i].s)) ic[i].x = -999;
        }
        return true;
    }
    return false;
}
