/* preview.c — gambar kecil isi window milik aplikasi lain.
 *
 * Saat compositor berjalan, isi tiap window punya pixmap sendiri di server X.
 * Yazna hanya memegang rujukannya, jadi tidak ada salinan dan tidak ada biaya
 * selama pratinjau tidak dibuka. Rujukan itu tetap sah sesaat setelah window
 * diminimize: di situlah gambar terakhirnya disimpan (kecil), lalu dilepas.
 * Pengecilan dikerjakan server X, isi window tidak pernah dikirim ke sini. */
#include "yazna.h"
#include <cairo-xcb.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/composite.h>

typedef struct {
    xcb_window_t client, frame;             /* frame = bingkai buatan WM, anak langsung root */
    xcb_pixmap_t pix;
    xcb_visualtype_t *vis;
    int w, h, cx, cy, cw, ch;               /* saat pix diambil: ukuran frame, letak isi */
    bool stale;                             /* ukurannya berubah, pix menunggu diganti */
    cairo_surface_t *last; int lw, lh;      /* gambar terakhir sebelum disembunyikan */
    bool keep;
} Pv;
static Pv *pv;
static int n, cap, want_w = 220, want_h = 130;
static bool on;

static void drop_pix(Pv *p) { if (p->pix) xcb_free_pixmap(X.c, p->pix); p->pix = 0; }
static void drop_last(Pv *p) { if (p->last) cairo_surface_destroy(p->last); p->last = NULL; }

static void grab_pix(Pv *p) {
    drop_pix(p);
    p->stale = false;
    if (!X.cm_owner || !p->frame) return;
    xcb_translate_coordinates_cookie_t tc = xcb_translate_coordinates(X.c, p->client, p->frame, 0, 0);
    xcb_get_geometry_cookie_t cc = xcb_get_geometry(X.c, p->client);
    xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(X.c, xcb_get_geometry(X.c, p->frame), NULL);
    xcb_translate_coordinates_reply_t *t = xcb_translate_coordinates_reply(X.c, tc, NULL);
    xcb_get_geometry_reply_t *c = xcb_get_geometry_reply(X.c, cc, NULL);
    if (g) {
        p->w = g->width + 2 * g->border_width; p->h = g->height + 2 * g->border_width;
        p->cx = p->cy = 0; p->cw = p->w; p->ch = p->h;
        if (t && c && p->client != p->frame) {      /* isi saja, tanpa bingkai dan judul */
            p->cx = fmax(0, t->dst_x + g->border_width); p->cy = fmax(0, t->dst_y + g->border_width);
            p->cw = fmin(c->width, p->w - p->cx); p->ch = fmin(c->height, p->h - p->cy);
        }
    } else p->frame = 0;
    free(g); free(t); free(c);
    if (!p->frame) return;
    xcb_pixmap_t x = xcb_generate_id(X.c);
    xcb_generic_error_t *e = xcb_request_check(X.c, xcb_composite_name_window_pixmap_checked(X.c, p->frame, x));
    if (e) free(e); else p->pix = x;
}

static void find_frame(Pv *p) {
    xcb_window_t w = p->client;
    for (int i = 0; i < 8; i++) {
        xcb_query_tree_reply_t *t = xcb_query_tree_reply(X.c, xcb_query_tree(X.c, w), NULL);
        if (!t) return;
        xcb_window_t up = t->parent;
        free(t);
        if (up == X.scr->root) break;
        w = up;
    }
    /* window yang tak dibingkai: sekaligus tetap dengarkan perubahan propertinya */
    uint32_t m = XCB_EVENT_MASK_STRUCTURE_NOTIFY | (w == p->client ? XCB_EVENT_MASK_PROPERTY_CHANGE : 0);
    xcb_change_window_attributes(X.c, w, XCB_CW_EVENT_MASK, &m);
    xcb_get_window_attributes_reply_t *a = xcb_get_window_attributes_reply(X.c, xcb_get_window_attributes(X.c, w), NULL);
    if (!a) return;
    uint8_t depth;
    p->frame = w;
    p->vis = x_visual(a->visual, &depth);
    if (a->map_state == XCB_MAP_STATE_VIEWABLE) grab_pix(p);
    free(a);
}

static cairo_surface_t *scaled(cairo_surface_t *s, double x, double y, double w, double h, int tw, int th) {
    cairo_surface_t *d = cairo_surface_create_similar(s, CAIRO_CONTENT_COLOR_ALPHA, tw, th);
    cairo_t *cr = cairo_create(d);
    cairo_scale(cr, tw / w, th / h);
    cairo_set_source_surface(cr, s, -x, -y);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);
    cairo_destroy(cr);
    return d;
}

static cairo_surface_t *shoot(Pv *p, int mw, int mh, int *ow, int *oh) {
    if (!p->pix || !p->vis) return NULL;
    double x = p->cx, y = p->cy, w = p->cw, h = p->ch;
    if (w < 2 || h < 2) return NULL;
    double k = fmin(1, fmin(mw / w, mh / h));
    int tw = fmax(1, round(w * k)), th = fmax(1, round(h * k));
    cairo_surface_t *s = cairo_xcb_surface_create(X.c, p->pix, p->vis, p->w, p->h);
    /* dibagi dua berulang supaya teks kecil tidak pecah */
    while (w >= tw * 2 && h >= th * 2) {
        int hw = w / 2, hh = h / 2;
        cairo_surface_t *d = scaled(s, x, y, w, h, hw, hh);
        cairo_surface_destroy(s);
        s = d; x = y = 0; w = hw; h = hh;
    }
    cairo_surface_t *d = scaled(s, x, y, w, h, tw, th);
    cairo_surface_destroy(s);
    cairo_surface_flush(d);
    *ow = tw; *oh = th;
    return d;
}

/* gambar baru (milik pemanggil), atau NULL bila belum pernah terlihat */
cairo_surface_t *preview_get(xcb_window_t c, int mw, int mh, int *w, int *h) {
    want_w = mw; want_h = mh;
    for (int i = 0; i < n; i++) if (pv[i].client == c) {
        cairo_surface_t *s = shoot(&pv[i], mw, mh, w, h);
        if (s) return s;
        if (!pv[i].last) return NULL;
        double k = fmin(1, fmin((double)mw / pv[i].lw, (double)mh / pv[i].lh));
        *w = fmax(1, round(pv[i].lw * k)); *h = fmax(1, round(pv[i].lh * k));
        return scaled(pv[i].last, 0, 0, pv[i].lw, pv[i].lh, *w, *h);
    }
    return NULL;
}
bool preview_has(xcb_window_t c) {
    for (int i = 0; i < n; i++) if (pv[i].client == c) return pv[i].pix || pv[i].last;
    return false;
}

static void forget(int i) { drop_pix(&pv[i]); drop_last(&pv[i]); pv[i] = pv[--n]; }
void preview_stop(void) { while (n) forget(n - 1); on = false; }
void preview_start(void) {
    if (on) return;
    const xcb_query_extension_reply_t *q = xcb_get_extension_data(X.c, &xcb_composite_id);
    if (!q || !q->present) return;
    free(xcb_composite_query_version_reply(X.c, xcb_composite_query_version(X.c, 0, 4), NULL));
    on = true;
    X.wm_dirty = true;
}

/* dipanggil dengan daftar window terbaru */
void preview_track(const xcb_window_t *c, int nc) {
    if (!on) return;
    for (int i = 0; i < n; i++) pv[i].keep = false;
    for (int k = 0; k < nc; k++) {
        int i = 0;
        while (i < n && pv[i].client != c[k]) i++;
        if (i == n) {
            if (n == cap) { cap = cap ? cap * 2 : 16; pv = realloc(pv, cap * sizeof *pv); }
            pv[n++] = (Pv){ .client = c[k] };
        }
        pv[i].keep = true;
        if (!pv[i].frame) find_frame(&pv[i]);
    }
    for (int i = n - 1; i >= 0; i--) if (!pv[i].keep) forget(i);
}

/* Gambar lama dipegang sampai ukurannya tenang: openbox mengempiskan bingkai saat
 * minimize, dan yang ingin diingat adalah isi sebelum itu. */
static Timer *wait_;
static void settled(Timer *t) {
    (void)t;
    wait_ = NULL;
    for (int i = 0; i < n; i++) if (pv[i].stale) grab_pix(&pv[i]);
}
static void settle(void) {
    if (wait_) timer_del(wait_);
    wait_ = timer_add(400, false, false, settled, NULL);
}

bool preview_event(xcb_generic_event_t *e) {
    if (!n) return false;
    uint8_t t = e->response_type & 0x7f;
    xcb_window_t w = t == XCB_CONFIGURE_NOTIFY ? ((xcb_configure_notify_event_t *)e)->window :
                     t == XCB_MAP_NOTIFY ? ((xcb_map_notify_event_t *)e)->window :
                     t == XCB_UNMAP_NOTIFY ? ((xcb_unmap_notify_event_t *)e)->window :
                     t == XCB_DESTROY_NOTIFY ? ((xcb_destroy_notify_event_t *)e)->window : 0;
    if (!w) return false;
    for (int i = 0; i < n; i++) {
        Pv *p = &pv[i];
        if (p->frame != w) continue;
        if (t == XCB_CONFIGURE_NOTIFY) {
            xcb_configure_notify_event_t *c = (void *)e;
            if (!p->pix || (c->width + 2 * c->border_width == p->w && c->height + 2 * c->border_width == p->h)) p->stale = false;
            else { p->stale = true; settle(); }
        } else if (t == XCB_MAP_NOTIFY) grab_pix(p);
        else if (t == XCB_UNMAP_NOTIFY) {
            int lw, lh;
            cairo_surface_t *s = shoot(p, want_w, want_h, &lw, &lh);
            if (s) { drop_last(p); p->last = s; p->lw = lw; p->lh = lh; }
            drop_pix(p); p->stale = false;
        } else { drop_pix(p); p->frame = 0; }
        return !win_by_xid(w);
    }
    return false;
}
