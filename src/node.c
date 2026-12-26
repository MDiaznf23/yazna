/* node.c — scene tree. Node hidup terus (retained); hanya bagian yang berubah
 * yang diukur ulang dan digambar ulang. */
#include "yazna.h"
#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================= penyimpanan ================= */
/* Lua memegang id, bukan pointer. id = serial*2^20 + slot, jadi id milik node
 * yang sudah dihapus tidak pernah menunjuk node lain. */
#define SLOT_BITS 20
#define SLOT(id) ((uint32_t)((uint64_t)(id) & ((1u << SLOT_BITS) - 1)))

double node_id(const Node *n) { return (double)(((uint64_t)n->serial << SLOT_BITS) | n->idx); }

Node *node_get(Gen *g, double id) {
    if (!(id >= 0)) return NULL;
    uint32_t i = SLOT(id);
    Node *n = i < (uint32_t)g->cap ? g->nodes[i] : NULL;
    return n && node_id(n) == id ? n : NULL;
}

Node *node_new(Gen *g, int type) {
    int i = g->freehead;
    while (i < g->cap && g->nodes[i]) i++;
    if (i >= g->cap) {
        int nc = g->cap ? g->cap * 2 : 64;
        if (nc > 1 << SLOT_BITS) return NULL;
        g->nodes = realloc(g->nodes, nc * sizeof *g->nodes);
        memset(g->nodes + g->cap, 0, (nc - g->cap) * sizeof *g->nodes);
        g->cap = nc;
    }
    g->freehead = i + 1;
    Node *n = calloc(1, sizeof *n);
    g->nodes[i] = n;
    g->count++;
    n->idx = i; n->serial = ++g->serial; n->gen = g; n->type = type;
    n->visible = true; n->maxh = -1; n->p[P_SCALE] = 1;
    n->dir = D_ROW; n->align = AL_CENTER; n->justify = AL_START; n->place = PL_FILL; n->plx = n->ply = AL_CENTER;
    n->p[P_W] = n->p[P_H] = -1;
    n->p[P_OPACITY] = 1;
    for (int k = 0; k < 4; k++) n->p[P_FG + k] = 1;
    n->minw = n->minh = n->maxw = -1;
    n->size = 13; n->weight = 400; n->thick = 3; n->caret = -1;
    n->tdirty = true;
    if (type == N_ARC || type == N_BAR) n->dir = D_STACK;
    if (type == N_TRAY) { n->size = 18; n->gap = 6; g->tray = n; }
    for (int k = 0; k < EV_N; k++) n->ev[k] = LUA_NOREF;
    return n;
}

static void relayout(Node *n) { Win *w = node_win(n); if (w) w->layout = true; }

static void xform(const Node *n, cairo_matrix_t *m) {
    double cx = n->x + n->w / 2.0, cy = n->y + n->h / 2.0;
    cairo_matrix_init_translate(m, cx + n->p[P_TX], cy + n->p[P_TY]);
    cairo_matrix_rotate(m, n->p[P_ROT] * M_PI / 180);
    cairo_matrix_scale(m, n->p[P_SCALE], n->p[P_SCALE]);
    cairo_matrix_translate(m, -cx, -cy);
}

/* Kotak yang benar-benar tersentuh di layar, setelah semua transformasi & clip induk. */
static void damage(Node *n) {
    Win *w = node_win(n);
    if (!w || !n->laid) return;
    double x0 = n->x - 1, y0 = n->y - 1, x1 = n->x + n->w + 1, y1 = n->y + n->h + 1;
    if (n->sh_blur > 0) {
        double e = n->sh_blur * 2;
        x0 -= e + fabs(n->sh_x); x1 += e + fabs(n->sh_x); y0 -= e + fabs(n->sh_y); y1 += e + fabs(n->sh_y);
    } else if (n->spill) { win_damage_all(w); return; }   /* isinya di mana saja: jangan menebak */
    for (Node *a = n; a; a = a->parent) {
        if (a != n && a->clip) {
            x0 = fmax(x0, a->x); y0 = fmax(y0, a->y); x1 = fmin(x1, a->x + a->w); y1 = fmin(y1, a->y + a->h);
            if (x0 >= x1 || y0 >= y1) return;
        }
        if (!a->xf) continue;
        cairo_matrix_t m;
        xform(a, &m);
        double px[4] = { x0, x1, x0, x1 }, py[4] = { y0, y0, y1, y1 };
        for (int i = 0; i < 4; i++) cairo_matrix_transform_point(&m, &px[i], &py[i]);
        x0 = fmin(fmin(px[0], px[1]), fmin(px[2], px[3])) - 1; x1 = fmax(fmax(px[0], px[1]), fmax(px[2], px[3])) + 1;
        y0 = fmin(fmin(py[0], py[1]), fmin(py[2], py[3])) - 1; y1 = fmax(fmax(py[0], py[1]), fmax(py[2], py[3])) + 1;
    }
    x0 = fmax(x0, -8); y0 = fmax(y0, -8); x1 = fmin(x1, w->w + 8); y1 = fmin(y1, w->h + 8);
    if (x0 < x1 && y0 < y1) win_damage(w, floor(x0), floor(y0), ceil(x1) - floor(x0), ceil(y1) - floor(y0));
}
void node_damage(Node *n) { damage(n); }

void node_local(Node *n, double *x, double *y) {
    if (n->parent) node_local(n->parent, x, y);
    if (!n->xf) return;
    cairo_matrix_t m;
    xform(n, &m);
    if (cairo_matrix_invert(&m) == CAIRO_STATUS_SUCCESS) cairo_matrix_transform_point(&m, x, y);
    else *x = *y = -1e6;                    /* skala nol: tidak bisa disentuh */
}

/* tandai leluhur: isinya bisa keluar kotak, jadi jangan dilewati saat paint/klik */
static void mark_spill(Node *n) { for (; n && !n->spill; n = n->parent) n->spill = true; }

Win *node_win(Node *n) { while (n->parent) n = n->parent; return n->win; }

void node_unlink(Node *n) {
    Node *p = n->parent;
    if (!p) return;
    damage(n); relayout(n);
    Node *prev = NULL, *c = p->first;
    while (c != n) { prev = c; c = c->next; }
    if (prev) prev->next = n->next; else p->first = n->next;
    if (p->last == n) p->last = prev;
    n->parent = n->next = NULL;
}

void node_append(Node *p, Node *c) {
    for (Node *a = p; a; a = a->parent) if (a == c) return;   /* cegah siklus */
    node_unlink(c);
    c->parent = p;
    if (p->last) p->last->next = c; else p->first = c;
    p->last = c;
    if (c->spill || c->xf || c->place == PL_FREE) mark_spill(p);
    relayout(p);
}

static void anim_drop_node(Node *n);

void node_free(Node *n) {
    node_unlink(n);
    while (n->first) node_free(n->first);
    anim_drop_node(n);
    Gen *g = n->gen;
    if (n->win) n->win->root = NULL;
    if (g->tray == n) g->tray = NULL;
    for (int k = 0; k < EV_N; k++) luaL_unref(g->L, LUA_REGISTRYINDEX, n->ev[k]);
    if (n->pl) g_object_unref(n->pl);
    if (n->img) cairo_surface_destroy(n->img);
    if (n->sh) cairo_surface_destroy(n->sh);
    free(n->family); free(n->src); free(n->hist);
    g->nodes[n->idx] = NULL;
    if (n->idx < g->freehead) g->freehead = n->idx;
    g->count--;
    free(n);
}

/* ================= animasi ================= */
typedef struct { Node *n; int prop, cnt; float from[4], to[4]; double t0; float dur; } Anim;
static Anim *an; static int nan_, capan;
static Timer *frame;

int anim_count(void) { return nan_; }

static void anim_drop_node(Node *n) {
    for (int i = 0; i < nan_;) if (an[i].n == n) an[i] = an[--nan_]; else i++;
}
void anim_drop_gen(Gen *g) {
    for (int i = 0; i < nan_;) if (an[i].n->gen == g) an[i] = an[--nan_]; else i++;
}

static void touched(Node *n, int prop) {
    if (prop == P_SCROLL) damage(n);     /* scrollbar-nya ikut bergerak, padahal ia di luar area isi yang bergeser */
    if (prop == P_W || prop == P_H || prop == P_X || prop == P_Y || prop == P_SCROLL) relayout(n); else damage(n);
}
static bool moves(int prop) { return prop >= P_ROT && prop <= P_TY; }   /* tempat lamanya juga harus digambar ulang */

static float ease(int kind, float t) {
    float u = 1 - t;
    switch (kind) {
    case 1: return t;                                                   /* linear */
    case 2: return t * t * t;                                           /* in */
    case 3: return t < 0.5f ? 4 * t * t * t : 1 - 4 * u * u * u;        /* in-out */
    case 4: return 1 - u * u * (2.7f * u - 1.7f);                       /* back: kelewat sedikit lalu kembali */
    case 5: return t >= 1 ? 1 : 1 - powf(2, -9 * t) * cosf(t * 12);     /* spring */
    default: return 1 - u * u * u;                                      /* out */
    }
}

static void anim_tick(Timer *t) {
    (void)t;
    frame = NULL;
    double now = now_ms();
    for (int i = 0; i < nan_;) {
        Anim *a = &an[i];
        float k = (now - a->t0) / a->dur;
        bool done = k >= 1;
        k = done ? 1 : ease(a->n->ease, k);
        if (moves(a->prop)) damage(a->n);
        for (int j = 0; j < a->cnt; j++) a->n->p[a->prop + j] = a->from[j] + (a->to[j] - a->from[j]) * k;
        touched(a->n, a->prop);
        if (done) an[i] = an[--nan_]; else i++;
    }
}

/* Dipanggil setelah paint: frame berikutnya baru dijadwalkan sesudah server X
 * selesai dengan frame ini, sehingga mesin lambat menurunkan fps alih-alih
 * menumpuk antrian. Tidak ada animasi = tidak ada timer sama sekali. */
void anim_after_paint(void) {
    if (!nan_ || frame) return;
    free(xcb_get_input_focus_reply(X.c, xcb_get_input_focus(X.c), NULL));
    frame = timer_add(1000.0 / (g_gen ? g_gen->fps : 60), false, false, anim_tick, NULL);
}

static void set_floats(Node *n, int prop, const float *to, int cnt) {
    float cur[4]; bool same = true;
    int i = 0;
    while (i < nan_ && !(an[i].n == n && an[i].prop == prop)) i++;
    const float *target = i < nan_ ? an[i].to : &n->p[prop];
    for (int j = 0; j < cnt; j++) { cur[j] = n->p[prop + j]; if (target[j] != to[j]) same = false; }
    if (same) return;
    if (prop == P_W && cur[0] < 0) cur[0] = n->w;   /* dari "auto" */
    if (prop == P_H && cur[0] < 0) cur[0] = n->h;
    bool can = n->trans > 0 && n->laid && !((prop == P_W || prop == P_H) && to[0] < 0);
    if (!can) {
        if (moves(prop)) damage(n);
        if (i < nan_) an[i] = an[--nan_];
        memcpy(&n->p[prop], to, cnt * sizeof *to);
        touched(n, prop);
        return;
    }
    if (i == nan_) {
        if (nan_ == capan) an = realloc(an, (capan = capan ? capan * 2 : 16) * sizeof *an);
        nan_++;
    }
    an[i] = (Anim){ .n = n, .prop = prop, .cnt = cnt, .t0 = now_ms(), .dur = n->trans };
    memcpy(an[i].from, cur, sizeof cur);
    memcpy(an[i].to, to, cnt * sizeof *to);
    if (!frame) frame = timer_add(0, false, false, anim_tick, NULL);
}

/* ================= properti ================= */

bool color_parse(const char *s, float *c) {
    if (*s != '#') return false;
    unsigned v[8]; int l = 0;
    for (s++; *s; s++) {
        if (l == 8 || !g_ascii_isxdigit(*s)) return false;
        v[l++] = g_ascii_xdigit_value(*s);
    }
    if (l == 3 || l == 4) { for (int i = 0; i < l; i++) c[i] = v[i] * 17 / 255.f; if (l == 3) c[3] = 1; return true; }
    if (l == 6 || l == 8) { for (int i = 0; i < l / 2; i++) c[i] = (v[i * 2] * 16 + v[i * 2 + 1]) / 255.f; if (l == 6) c[3] = 1; return true; }
    return false;
}

static void set_color(lua_State *L, Node *n, int prop, const char *key, int vi) {
    float c[4] = {0};
    if (!lua_isnil(L, vi) && !color_parse(luaL_checkstring(L, vi), c))
        luaL_error(L, "%s: warna '%s' tidak valid (pakai #rgb, #rrggbb, atau #rrggbbaa)", key, lua_tostring(L, vi));
    set_floats(n, prop, c, 4);
}

static int enum_of(lua_State *L, const char *key, int vi, const char *const *opt) {
    const char *s = luaL_checkstring(L, vi);
    for (int i = 0; opt[i]; i++) if (!strcmp(opt[i], s)) return i;
    return luaL_error(L, "%s: nilai '%s' tidak dikenal", key, s);
}

static PangoContext *text_ctx(void) {       /* satu untuk semua teks */
    static PangoContext *ctx;
    if (!ctx) {
        ctx = pango_font_map_create_context(pango_cairo_font_map_get_default());
        pango_cairo_context_set_resolution(ctx, 96);
    }
    return ctx;
}
static PangoFontDescription *font_desc(const char *family, float size, int weight) {
    PangoFontDescription *d = pango_font_description_new();
    pango_font_description_set_family(d, family ? family : "Sans");
    pango_font_description_set_absolute_size(d, size * PANGO_SCALE);
    pango_font_description_set_weight(d, weight);
    return d;
}
void text_draw(cairo_t *cr, double x, double y, const char *s, size_t len, const char *font, double size, int weight, double align, int *w, int *h) {
    PangoLayout *l = pango_layout_new(text_ctx());
    PangoFontDescription *d = font_desc(font, size, weight);
    char *v = g_utf8_make_valid(s, len);
    pango_layout_set_font_description(l, d);
    pango_layout_set_text(l, v, -1);
    pango_layout_get_pixel_size(l, w, h);
    cairo_move_to(cr, x - *w * align, y);
    pango_cairo_show_layout(cr, l);
    cairo_new_path(cr);
    g_free(v);
    pango_font_description_free(d);
    g_object_unref(l);
}

static void replace_str(char **dst, const char *s) { free(*dst); *dst = s ? strdup(s) : NULL; }

static double num(lua_State *L, const char *key, int vi) {
    if (!lua_isnumber(L, vi)) luaL_error(L, "%s: harus angka, bukan %s", key, luaL_typename(L, vi));
    double v = lua_tonumber(L, vi);
    if (!(fabs(v) < 1e6)) luaL_error(L, "%s: angka di luar batas", key);
    return v;
}

static void image_refresh(Node *n);
void node_set(lua_State *L, Node *n, const char *k, int vi) {
    static const char *const aligns[] = { "start", "center", "end", "stretch", "between", NULL };
    static const struct { const char *s; uint8_t p, x, y; } places[] = {
        { "fill", PL_FILL, 0, 0 }, { "free", PL_FREE, 0, 0 }, { "center", PL_AT, AL_CENTER, AL_CENTER },
        { "left", PL_AT, AL_START, AL_CENTER }, { "right", PL_AT, AL_END, AL_CENTER },
        { "top", PL_AT, AL_CENTER, AL_START }, { "bottom", PL_AT, AL_CENTER, AL_END },
        { "top-left", PL_AT, AL_START, AL_START }, { "top-right", PL_AT, AL_END, AL_START },
        { "bottom-left", PL_AT, AL_START, AL_END }, { "bottom-right", PL_AT, AL_END, AL_END },
    };
    static const char *const eases[] = { "out", "linear", "in", "in-out", "back", "spring", NULL };
    static const char *const cursors[] = { "", "default", "hand", "text", "move", "cross", "resize-h", "resize-v", "wait", NULL };
    static const char *const dirs[] = { "row", "column", "stack", NULL };
#define IS(s) (!strcmp(k, s))
#define LAYOUT(field, val) do { int v_ = (val); if ((field) != v_) { (field) = v_; relayout(n); } } while (0)
    float f;
    if (IS("text")) {
        size_t len;
        const char *s = lua_isnil(L, vi) ? (len = 0, "") : luaL_checklstring(L, vi, &len);
        if (!n->pl) n->pl = pango_layout_new(text_ctx());
        char *fixed = g_utf8_validate(s, len, NULL) ? NULL : g_utf8_make_valid(s, len);
        if (fixed) s = fixed;
        /* markup dibandingkan dengan sumbernya, bukan teks hasil urainya */
        if (strcmp(n->src ? n->src : pango_layout_get_text(n->pl), s)) {
            int ow = n->tw, oh = n->th;
            damage(n);
            if (n->markup) replace_str(&n->src, s);
            if (n->markup && pango_parse_markup(s, -1, 0, NULL, NULL, NULL, NULL)) pango_layout_set_markup(n->pl, s, -1);
            else { pango_layout_set_attributes(n->pl, NULL); pango_layout_set_text(n->pl, s, -1); }
            n->tdirty = true;
            if (n->laid && !n->wrap) node_measure(n);
            /* ukuran tetap sama (mis. jam 12:01 -> 12:02)? cukup gambar ulang */
            if (!n->laid || n->wrap || ow != n->tw || oh != n->th) relayout(n);
        }
        g_free(fixed);
    }
    else if (IS("markup")) n->markup = lua_toboolean(L, vi);
    else if (IS("bg")) set_color(L, n, P_BG, k, vi);
    else if (IS("bg2")) { n->has_bg2 = !lua_isnil(L, vi); set_color(L, n, P_BG2, k, vi); }
    else if (IS("fg")) set_color(L, n, P_FG, k, vi);
    else if (IS("border")) { set_color(L, n, P_BORDER, k, vi); if (n->bw == 0) n->bw = 1; }
    else if (IS("border_width")) { n->bw = num(L, k, vi); damage(n); }
    else if (IS("opacity")) { f = num(L, k, vi); set_floats(n, P_OPACITY, &f, 1); }
    else if (IS("value")) { f = lua_isnil(L, vi) ? 0 : num(L, k, vi); f = f < 0 ? 0 : f > 1 ? 1 : f; set_floats(n, P_VALUE, &f, 1); }
    else if (IS("width") || IS("height")) { f = lua_isnil(L, vi) ? -1 : num(L, k, vi); set_floats(n, IS("width") ? P_W : P_H, &f, 1); }
    else if (IS("radius")) { n->radius = num(L, k, vi); damage(n); }
    else if (IS("visible")) {
        bool v = lua_toboolean(L, vi);
        if (v != n->visible) { damage(n); n->visible = v; relayout(n); }
    }
    else if (IS("padding")) {
        int p[4];
        if (lua_istable(L, vi)) {                    /* {vertikal, horizontal} atau {atas,kanan,bawah,kiri} */
            int cnt = lua_objlen(L, vi) >= 4 ? 4 : 2;
            for (int i = 0; i < 4; i++) {
                lua_rawgeti(L, vi, i % cnt + 1);
                p[i] = num(L, k, -1);
                lua_pop(L, 1);
            }
        } else p[0] = p[1] = p[2] = p[3] = num(L, k, vi);
        if (memcmp(p, n->pad, sizeof p)) { memcpy(n->pad, p, sizeof p); relayout(n); }
    }
    else if (IS("gap")) LAYOUT(n->gap, num(L, k, vi));
    else if (IS("grow")) { f = lua_isboolean(L, vi) ? lua_toboolean(L, vi) : num(L, k, vi); if (f != n->grow) { n->grow = f; relayout(n); } }
    else if (IS("min_width")) LAYOUT(n->minw, num(L, k, vi));
    else if (IS("min_height")) LAYOUT(n->minh, num(L, k, vi));
    else if (IS("max_width")) LAYOUT(n->maxw, num(L, k, vi));
    else if (IS("align")) LAYOUT(n->align, enum_of(L, k, vi, aligns));
    else if (IS("justify")) LAYOUT(n->justify, enum_of(L, k, vi, aligns));
    else if (IS("place")) {
        const char *s = luaL_checkstring(L, vi);
        size_t i = 0;
        while (i < sizeof places / sizeof *places && strcmp(places[i].s, s)) i++;
        if (i == sizeof places / sizeof *places) luaL_error(L, "place: nilai '%s' tidak dikenal", s);
        n->place = places[i].p; n->plx = places[i].x; n->ply = places[i].y;
        if (n->place == PL_FREE) mark_spill(n->parent);
        relayout(n);
    }
    else if (IS("x") || IS("y")) {
        f = num(L, k, vi);
        if (n->place != PL_FREE) { n->place = PL_FREE; mark_spill(n->parent); relayout(n); }
        set_floats(n, IS("x") ? P_X : P_Y, &f, 1);
    }
    else if (IS("rotate") || IS("scale") || IS("shift_x") || IS("shift_y")) {
        f = num(L, k, vi);
        n->xf = true;
        mark_spill(n->parent);
        set_floats(n, IS("rotate") ? P_ROT : IS("scale") ? P_SCALE : IS("shift_x") ? P_TX : P_TY, &f, 1);
    }
    else if (IS("easing")) n->ease = enum_of(L, k, vi, eases);
    else if (IS("cursor")) n->cursor = enum_of(L, k, vi, cursors);
    else if (IS("clip")) { n->clip = lua_toboolean(L, vi); damage(n); }
    else if (IS("scroll")) { n->scroll_on = lua_toboolean(L, vi); if (n->scroll_on) n->clip = true; relayout(n); }
    else if (IS("soft_wheel")) n->soft_wheel = lua_toboolean(L, vi);
    else if (IS("scroll_to")) { f = num(L, k, vi); set_floats(n, P_SCROLL, &f, 1); }
    else if (IS("uniform")) { n->uniform = lua_toboolean(L, vi); relayout(n); }
    else if (IS("max_height")) LAYOUT(n->maxh, num(L, k, vi));
    else if (IS("tint")) { n->tint = lua_toboolean(L, vi); damage(n); }
    else if (IS("fit")) { n->cover = !strcmp(luaL_checkstring(L, vi), "cover"); n->imgdirty = true; relayout(n); }
    else if (IS("shadow")) {                         /* angka, atau { blur=, x=, y=, color= } */
        float c[4] = { 0, 0, 0, 0.45f };
        damage(n);
        n->sh_x = n->sh_y = 0; n->sh_blur = 0;
        if (lua_istable(L, vi)) {
            lua_getfield(L, vi, "blur"); n->sh_blur = luaL_optnumber(L, -1, 12);
            lua_getfield(L, vi, "x"); n->sh_x = luaL_optnumber(L, -1, 0);
            lua_getfield(L, vi, "y"); n->sh_y = luaL_optnumber(L, -1, 0);
            lua_getfield(L, vi, "color");
            if (lua_isstring(L, -1) && !color_parse(lua_tostring(L, -1), c)) luaL_error(L, "shadow: warna tidak valid");
            lua_pop(L, 4);
        } else if (!lua_isnil(L, vi)) { n->sh_blur = num(L, k, vi); n->sh_y = n->sh_blur / 3; }
        if (!(n->sh_blur >= 0 && n->sh_blur <= 80)) luaL_error(L, "shadow: blur 0..80");
        memcpy(&n->p[P_SHADOW], c, sizeof c);
        if (n->sh_blur > 0) mark_spill(n);
        damage(n);
    }
    else if (IS("dir")) LAYOUT(n->dir, enum_of(L, k, vi, dirs));
    else if (IS("transition")) n->trans = num(L, k, vi);
    else if (IS("thickness")) { n->thick = num(L, k, vi); damage(n); }
    else if (IS("gradient")) { n->grad_v = !strcmp(luaL_checkstring(L, vi), "vertical"); damage(n); }
    else if (IS("font")) { replace_str(&n->family, luaL_checkstring(L, vi)); n->tdirty = true; relayout(n); }
    else if (IS("size")) { n->size = num(L, k, vi); n->tdirty = true; relayout(n); }
    else if (IS("weight")) { n->weight = lua_isnumber(L, vi) ? lua_tonumber(L, vi) : !strcmp(luaL_checkstring(L, vi), "bold") ? 700 : 400; n->tdirty = true; relayout(n); }
    else if (IS("wrap")) { n->wrap = lua_toboolean(L, vi); n->tdirty = true; relayout(n); }
    else if (IS("knob")) { n->knob = num(L, k, vi); relayout(n); }
    else if (IS("caret")) { int c = lua_isnil(L, vi) ? -1 : (int)num(L, k, vi); if (c != n->caret) { n->caret = c; damage(n); } }
    else if (IS("src")) {
        const char *s = lua_isnil(L, vi) ? NULL : luaL_checkstring(L, vi);
        if (g_strcmp0(s, n->src)) { replace_str(&n->src, s); n->imgdirty = true; relayout(n); damage(n); }
    }
    else if (IS("preview")) {                        /* diisi ulang dengan id yang sama = segarkan */
        xcb_window_t id = lua_isnil(L, vi) ? 0 : (xcb_window_t)luaL_checknumber(L, vi);
        if (id == n->preview && n->laid && !n->imgdirty) { image_refresh(n); damage(n); }
        else { n->preview = id; n->imgdirty = true; relayout(n); damage(n); }
    }
    else if (IS("push")) {                           /* graph: tambah satu titik */
        f = num(L, k, vi);
        if (!n->histcap) n->histcap = 60;
        if (!n->hist) n->hist = calloc(n->histcap, sizeof *n->hist);
        if (n->nhist == n->histcap) memmove(n->hist, n->hist + 1, --n->nhist * sizeof *n->hist);
        n->hist[n->nhist++] = f < 0 ? 0 : f > 1 ? 1 : f;
        damage(n);
    }
    else if (IS("points")) {
        int c = num(L, k, vi);
        if (n->hist || c < 2 || c > 4096) luaL_error(L, "points: 2..4096, hanya saat dibuat");
        n->histcap = c;
    }
    else luaL_error(L, "properti '%s' tidak dikenal", k);
}

/* ================= ukur & susun ================= */

static void text_measure(Node *n) {
    if (!n->tdirty) return;
    n->tdirty = false;
    PangoFontDescription *d = font_desc(n->family, n->size, n->weight);
    const PangoFontDescription *old = pango_layout_get_font_description(n->pl);
    if (!old || !pango_font_description_equal(old, d)) pango_layout_set_font_description(n->pl, d);
    pango_font_description_free(d);
    if (n->wrap && n->p[P_W] > 0) {
        pango_layout_set_ellipsize(n->pl, PANGO_ELLIPSIZE_NONE);
        pango_layout_set_wrap(n->pl, PANGO_WRAP_WORD_CHAR);
        pango_layout_set_width(n->pl, n->p[P_W] * PANGO_SCALE);
    } else {
        pango_layout_set_width(n->pl, -1);
        pango_layout_set_single_paragraph_mode(n->pl, !n->wrap);
    }
    pango_layout_get_pixel_size(n->pl, &n->tw, &n->th);
}

static void image_refresh(Node *n) {
    n->imgdirty = false;
    if (n->preview) {                       /* isi window lain; gagal = gambar sebelumnya dipertahankan */
        int w, h;
        cairo_surface_t *s = preview_get(n->preview, n->p[P_W] > 0 ? n->p[P_W] : 220, n->p[P_H] > 0 ? n->p[P_H] : 130, &w, &h);
        if (!s) return;
        if (n->img) cairo_surface_destroy(n->img);
        n->img = s; n->tw = w; n->th = h;
        return;
    }
    if (n->img) cairo_surface_destroy(n->img);
    n->shot = n->src && !strcmp(n->src, "screenshot");
    n->img = n->src && !n->shot ? image_load(n->src, n->p[P_W], n->p[P_H], n->cover) : NULL;
    n->tw = n->img ? cairo_image_surface_get_width(n->img) : 0;
    n->th = n->img ? cairo_image_surface_get_height(n->img) : 0;
}

void node_measure(Node *n) {
    int cw = 0, ch = 0, cnt = 0;
    if (n->type == N_TEXT && n->pl) { text_measure(n); cw = n->caret < 0 ? n->tw : 0; ch = n->th; }
    else if (n->type == N_TRAY) { cw = tray_width(n); ch = n->size; }
    else if (n->type == N_IMAGE) { if (n->imgdirty) image_refresh(n); cw = n->tw; ch = n->th; }
    else if (n->type == N_GRAPH) { cw = 60; ch = 18; }
    else {
        for (Node *c = n->first; c; c = c->next) {
            if (!c->visible) continue;
            node_measure(c);
            cnt++;
            if (n->dir == D_ROW) { cw += c->nw; if (c->nh > ch) ch = c->nh; }
            else if (n->dir == D_COL) { ch += c->nh; if (c->nw > cw) cw = c->nw; }
            else { if (c->nw > cw) cw = c->nw; if (c->nh > ch) ch = c->nh; }
        }
        if (n->uniform && cnt) {            /* semua anak selebar yang terlebar */
            int m = 0;
            for (Node *c = n->first; c; c = c->next) if (c->visible && c->nw > m) m = c->nw;
            for (Node *c = n->first; c; c = c->next) if (c->visible) c->nw = m;
            cw = n->dir == D_ROW ? m * cnt : m;
        }
        if (cnt > 1) { if (n->dir == D_ROW) cw += n->gap * (cnt - 1); else if (n->dir == D_COL) ch += n->gap * (cnt - 1); }
        if (n->type == N_ARC && !cnt) cw = ch = 22;
        if (n->type == N_BAR && !cnt) { cw = 60; ch = n->knob > 6 ? n->knob : 6; }
    }
    n->nw = n->p[P_W] >= 0 ? (int)lroundf(n->p[P_W]) : cw + n->pad[1] + n->pad[3];
    n->nh = n->p[P_H] >= 0 ? (int)lroundf(n->p[P_H]) : ch + n->pad[0] + n->pad[2];
    if (n->nw < n->minw) n->nw = n->minw;
    if (n->nh < n->minh) n->nh = n->minh;
    if (n->maxw >= 0 && n->nw > n->maxw) n->nw = n->maxw;
    if (n->maxh >= 0 && n->nh > n->maxh) n->nh = n->maxh;
    if (n->type == N_IMAGE && n->cover) { if (n->p[P_W] >= 0) n->nw = lroundf(n->p[P_W]); if (n->p[P_H] >= 0) n->nh = lroundf(n->p[P_H]); }
}

/* posisi+ukuran pada satu sumbu */
static void fit(int al, int pos, int avail, int natural, bool fixed, int *o, int *os) {
    if (al == AL_STRETCH && !fixed) { *o = pos; *os = avail; return; }
    if (natural > avail) natural = avail;
    *os = natural;
    *o = pos + (al == AL_END ? avail - natural : al == AL_CENTER || al == AL_STRETCH ? (avail - natural) / 2 : 0);
}

void node_arrange(Node *n, int x, int y, int w, int h) {
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    if (!n->laid || x != n->x || y != n->y || w != n->w || h != n->h) {
        damage(n);
        n->x = x; n->y = y; n->w = w; n->h = h;
        n->laid = true;
        damage(n);
    }
    if (n->type == N_TEXT && n->caret >= 0) return;     /* kolom teks bergeser, tidak dielipsis */
    if (n->type == N_TEXT && n->pl && !n->wrap) {
        int iw = w - n->pad[1] - n->pad[3];
        pango_layout_set_ellipsize(n->pl, iw < n->tw ? PANGO_ELLIPSIZE_END : PANGO_ELLIPSIZE_NONE);
        pango_layout_set_width(n->pl, iw < n->tw ? (iw > 0 ? iw : 0) * PANGO_SCALE : -1);
        return;
    }
    int ix = x + n->pad[3], iy = y + n->pad[0];
    int iw = w - n->pad[1] - n->pad[3], ih = h - n->pad[0] - n->pad[2];
    if (iw < 0) iw = 0;
    if (ih < 0) ih = 0;

    if (n->dir == D_STACK) {
        for (Node *c = n->first; c; c = c->next) {
            if (!c->visible) continue;
            int cx, cy, cw, ch;
            if (c->place == PL_FREE) {
                cx = ix + lroundf(c->p[P_X]); cy = iy + lroundf(c->p[P_Y]); cw = c->nw; ch = c->nh;
            } else {
                bool fill = c->place == PL_FILL;
                fit(fill ? AL_STRETCH : c->plx, ix, iw, c->nw, c->p[P_W] >= 0, &cx, &cw);
                fit(fill ? AL_STRETCH : c->ply, iy, ih, c->nh, c->p[P_H] >= 0, &cy, &ch);
            }
            node_arrange(c, cx, cy, cw, ch);
        }
        return;
    }
    bool row = n->dir == D_ROW;
    int main = row ? iw : ih, used = 0, cnt = 0, texts = 0;
    float grow = 0;
    for (Node *c = n->first; c; c = c->next) {
        if (!c->visible) continue;
        used += row ? c->nw : c->nh; grow += c->grow; cnt++;
        if (row && c->type == N_TEXT) texts += c->nw;
    }
    if (!cnt) {
        if (n->scroll_on && n->content) { n->content = 0; n->p[P_SCROLL] = 0; damage(n); }
        return;
    }
    int left = main - used - n->gap * (cnt - 1);
    float pos = 0, extra = 0;
    if (n->scroll_on) {
        float max = used + n->gap * (cnt - 1) - main;
        if (max < 0) max = 0;
        /* bekas penunjuk posisi di sela-sela isi ikut dibersihkan */
        if (n->content != used + n->gap * (cnt - 1) || n->p[P_SCROLL] > max) damage(n);
        n->content = used + n->gap * (cnt - 1);
        if (n->p[P_SCROLL] > max) n->p[P_SCROLL] = max;
        if (n->p[P_SCROLL] < 0) n->p[P_SCROLL] = 0;
        pos = -n->p[P_SCROLL];
        if (left < 0) { left = 0; grow = 0; }   /* isi tidak disusutkan, tapi digulir */
    }
    if (grow <= 0 && left > 0) {
        if (n->justify == AL_CENTER) pos = left / 2.f;
        else if (n->justify == AL_END) pos = left;
        else if (n->justify == AL_BETWEEN && cnt > 1) extra = (float)left / (cnt - 1);
    }
    for (Node *c = n->first; c; c = c->next) {
        if (!c->visible) continue;
        /* anak ber-grow menyerap sisa ruang, dan juga yang menyusut bila kurang */
        float sz = (row ? c->nw : c->nh) + (grow > 0 && c->grow > 0 ? left * c->grow / grow : 0);
        /* ruang kurang & tak ada yang ber-grow: teks yang mengalah (elipsis) */
        if (left < 0 && grow <= 0 && row && c->type == N_TEXT) sz += (float)left * c->nw / texts;
        if (sz < 0) sz = 0;
        int a = lroundf(pos), b = lroundf(pos + sz), co, cs;
        fit(n->align, row ? iy : ix, row ? ih : iw, row ? c->nh : c->nw, c->p[row ? P_H : P_W] >= 0, &co, &cs);
        if (row) node_arrange(c, ix + a, co, b - a, cs); else node_arrange(c, co, iy + a, cs, b - a);
        pos += sz + n->gap + extra;
    }
}

/* ================= scroll ================= */

static float scroll_max(Node *n) {
    int view = n->dir == D_ROW ? n->w - n->pad[1] - n->pad[3] : n->h - n->pad[0] - n->pad[2];
    return n->content > view ? n->content - view : 0;
}
static float scroll_target(Node *n) {
    for (int i = 0; i < nan_; i++) if (an[i].n == n && an[i].prop == P_SCROLL) return an[i].to[0];
    return n->p[P_SCROLL];
}
static bool scroll_go(Node *n, float to) {
    float max = scroll_max(n);
    to = to < 0 ? 0 : to > max ? max : to;
    if (to == scroll_target(n)) return false;
    int t = n->trans, e = n->ease;
    n->trans = 140; n->ease = 0;
    set_floats(n, P_SCROLL, &to, 1);
    n->trans = t; n->ease = e;
    return true;
}
bool node_in_scroll(Node *n) {
    while ((n = n->parent)) if (n->scroll_on) return true;
    return false;
}
bool node_scroll(Node *n, float px) { return scroll_go(n, scroll_target(n) + px); }

/* gulir induk terdekat secukupnya supaya n terlihat */
void node_reveal(Node *n) {
    Node *s = n->parent;
    while (s && !s->scroll_on) s = s->parent;
    if (!s || !n->laid || !s->laid) return;
    bool row = s->dir == D_ROW;
    float view = row ? s->w - s->pad[1] - s->pad[3] : s->h - s->pad[0] - s->pad[2];
    float a = (row ? n->x - s->x - s->pad[3] : n->y - s->y - s->pad[0]) + s->p[P_SCROLL], b = a + (row ? n->w : n->h);
    float t = scroll_target(s);
    if (a < t) scroll_go(s, a); else if (b > t + view) scroll_go(s, b - view);
}

/* ================= bayangan ================= */

static void box_blur(uint8_t *d, uint8_t *tmp, int s, int st, int r, bool vert) {
    int step = vert ? st : 1, line = vert ? 1 : st;
    for (int l = 0; l < s; l++) {
        uint8_t *p = d + l * line;
        int sum = 0;
        for (int i = -r; i <= r; i++) sum += i >= 0 && i < s ? p[i * step] : 0;
        for (int i = 0; i < s; i++) {
            tmp[i] = sum / (2 * r + 1);
            sum += (i + r + 1 < s ? p[(i + r + 1) * step] : 0) - (i - r >= 0 ? p[(i - r) * step] : 0);
        }
        for (int i = 0; i < s; i++) p[i * step] = tmp[i];
    }
}

/* Blur hanya dihitung untuk ubin kecil (sudut + 1px tengah), lalu direntangkan
 * 9 bagian. Kartu selebar layar sama murahnya dengan tombol. */
static void shadow_paint(Node *n, cairo_t *cr) {
    int b = lroundf(n->sh_blur), r = lroundf(n->radius);
    if (r > n->w / 2) r = n->w / 2;
    if (r > n->h / 2) r = n->h / 2;
    int c = r + 2 * b, s = 2 * c + 1, key = b << 16 | r;
    if (2 * (r + b) > n->w || 2 * (r + b) > n->h) {   /* terlalu kecil untuk 9 bagian */
        c = b + (n->w < n->h ? n->w : n->h) / 2;
        s = 2 * c + 1;
        key |= c << 24;
    }
    if (!n->sh || n->sh_key != key) {
        if (n->sh) cairo_surface_destroy(n->sh);
        n->sh = cairo_image_surface_create(CAIRO_FORMAT_A8, s, s);
        n->sh_key = key;
        cairo_t *t = cairo_create(n->sh);
        path_rrect(t, b, b, s - 2 * b, s - 2 * b, r);
        cairo_fill(t);
        cairo_destroy(t);
        cairo_surface_flush(n->sh);
        uint8_t *d = cairo_image_surface_get_data(n->sh), *tmp = malloc(s);
        int st = cairo_image_surface_get_stride(n->sh), q = b / 3 > 0 ? b / 3 : 1;
        for (int i = 0; i < 3; i++) { box_blur(d, tmp, s, st, q, false); box_blur(d, tmp, s, st, q, true); }
        free(tmp);
        cairo_surface_mark_dirty(n->sh);
    }
    const float *k = &n->p[P_SHADOW];
    double X0 = n->x - b + n->sh_x, Y0 = n->y - b + n->sh_y, W = n->w + 2 * b, H = n->h + 2 * b;
    double dx[4] = { 0, c, W - c, W }, dy[4] = { 0, c, H - c, H }, sx[4] = { 0, c, c + 1, s };
    if (dx[2] < dx[1]) dx[1] = dx[2] = W / 2;
    if (dy[2] < dy[1]) dy[1] = dy[2] = H / 2;
    cairo_pattern_t *p = cairo_pattern_create_for_surface(n->sh);
    cairo_pattern_set_filter(p, CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
    cairo_set_source_rgba(cr, k[0], k[1], k[2], k[3]);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
        double w = dx[i + 1] - dx[i], h = dy[j + 1] - dy[j];
        if (w <= 0 || h <= 0) continue;
        cairo_save(cr);
        cairo_rectangle(cr, X0 + dx[i], Y0 + dy[j], w, h);
        cairo_clip(cr);
        cairo_matrix_t m;
        /* tengah: ambil satu piksel, tanpa interpolasi ke tetangganya */
        double kx = i == 1 ? 0 : 1, ky = j == 1 ? 0 : 1;
        double ox = i == 1 ? c + 0.5 : i == 0 ? 0 : sx[3] - (W - (X0 + dx[2] - X0)), oy = j == 1 ? c + 0.5 : j == 0 ? 0 : sx[3] - (H - dy[2]);
        cairo_matrix_init(&m, kx ? 1 : 1e-6, 0, 0, ky ? 1 : 1e-6, ox - (kx ? X0 + dx[i] : 0), oy - (ky ? Y0 + dy[j] : 0));
        cairo_pattern_set_matrix(p, &m);
        cairo_mask(cr, p);
        cairo_restore(cr);
    }
    cairo_pattern_destroy(p);
}

/* ================= gambar ================= */

void path_rrect(cairo_t *cr, double x, double y, double w, double h, double r) {
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { cairo_rectangle(cr, x, y, w, h); return; }
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI_2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI_2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI_2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI_2);
    cairo_close_path(cr);
}
static void src_rgba(cairo_t *cr, const float *c) { cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3]); }

void node_paint(Node *n, cairo_t *cr, const cairo_region_t *reg) {
    if (!n->visible || !n->laid || n->w <= 0 || n->h <= 0 || n->p[P_OPACITY] <= 0.002f) return;
    /* reg = NULL di bawah transformasi: koordinatnya tidak lagi sama dengan window */
    if (reg && !n->xf && !n->spill) {
        cairo_rectangle_int_t box = { n->x, n->y, n->w, n->h };
        if (cairo_region_contains_rectangle(reg, &box) == CAIRO_REGION_OVERLAP_OUT) return;
    }
    if (n->xf) {
        cairo_matrix_t m;
        xform(n, &m);
        if (n->p[P_SCALE] == 0) return;
        cairo_save(cr);
        cairo_transform(cr, &m);
        reg = NULL;
    }
    bool group = n->p[P_OPACITY] < 0.998f;
    if (group) cairo_push_group(cr);

    const float *bg = &n->p[P_BG], *fg = &n->p[P_FG], *bd = &n->p[P_BORDER];
    double x = n->x, y = n->y, w = n->w, h = n->h;
    if (n->sh_blur > 0) shadow_paint(n, cr);
    if (n->type != N_ARC && !(n->type == N_BAR && n->knob > 0) && (bg[3] > 0 || n->has_bg2)) {
        path_rrect(cr, x, y, w, h, n->radius);
        if (n->has_bg2) {
            const float *b2 = &n->p[P_BG2];
            cairo_pattern_t *p = cairo_pattern_create_linear(x, y, n->grad_v ? x : x + w, n->grad_v ? y + h : y);
            cairo_pattern_add_color_stop_rgba(p, 0, bg[0], bg[1], bg[2], bg[3]);
            cairo_pattern_add_color_stop_rgba(p, 1, b2[0], b2[1], b2[2], b2[3]);
            cairo_set_source(cr, p);
            cairo_pattern_destroy(p);
        } else src_rgba(cr, bg);
        cairo_fill(cr);
    }
    switch (n->type) {
    case N_TEXT:
        if (!n->pl) break;
        src_rgba(cr, fg);
        if (n->caret >= 0) {
            /* teks digeser secukupnya supaya kursor selalu terlihat */
            int len = strlen(pango_layout_get_text(n->pl)), iw = w - n->pad[1] - n->pad[3] - 2;
            PangoRectangle r;
            pango_layout_index_to_pos(n->pl, n->caret < len ? n->caret : len, &r);
            int cx = PANGO_PIXELS(r.x), top = y + (h - n->th) / 2;
            if (cx - n->scroll > iw) n->scroll = cx - iw;
            if (cx < n->scroll) n->scroll = cx;
            if (n->tw <= iw) n->scroll = 0;
            cairo_save(cr);
            cairo_rectangle(cr, x + n->pad[3], y, iw + 2, h); cairo_clip(cr);
            cairo_move_to(cr, x + n->pad[3] - n->scroll, top);
            pango_cairo_show_layout(cr, n->pl);
            cairo_rectangle(cr, x + n->pad[3] + cx - n->scroll, top, 1.5, n->th); cairo_fill(cr);
            cairo_restore(cr);
            break;
        }
        {
            int iw = w - n->pad[1] - n->pad[3], ih = h - n->pad[0] - n->pad[2];
            int ox = n->tw < iw && !n->wrap ? (n->justify == AL_CENTER ? (iw - n->tw) / 2 : n->justify == AL_END ? iw - n->tw : 0) : 0;
            cairo_move_to(cr, x + n->pad[3] + ox, y + n->pad[0] + (ih - n->th) / 2);
        }
        pango_cairo_show_layout(cr, n->pl);
        break;
    case N_IMAGE:
        if (n->shot && g_shot) {            /* desktop yang diblur, disejajarkan dengan posisi monitor */
            Win *w_ = node_win(n);
            cairo_save(cr);
            path_rrect(cr, x, y, w, h, n->radius); cairo_clip(cr);
            cairo_translate(cr, w_ ? -w_->x : 0, w_ ? -w_->y : 0);
            cairo_scale(cr, 8, 8);
            cairo_set_source_surface(cr, g_shot, 0, 0);
            cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
            cairo_paint(cr);
            cairo_restore(cr);
            break;
        }
        if (!n->img) break;
        if (n->tint) {                      /* ikon satu warna: pakai bentuknya, warnanya fg */
            src_rgba(cr, fg);
            cairo_mask_surface(cr, n->img, floor(x + (w - n->tw) / 2), floor(y + (h - n->th) / 2));
            break;
        }
        cairo_set_source_surface(cr, n->img, floor(x + (w - n->tw) / 2), floor(y + (h - n->th) / 2));
        if (n->radius > 0 || n->cover) { path_rrect(cr, x, y, w, h, n->radius); cairo_fill(cr); } else cairo_paint(cr);
        break;
    case N_CANVAS:
        if (n->img) { cairo_set_source_surface(cr, n->img, x, y); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
        break;
    case N_TRAY: tray_paint(n, cr); break;
    case N_BAR: {
        if (n->knob > 0) {                  /* slider: jalur tipis + kenop */
            double k = n->knob, cx = x + k / 2 + (w - k) * n->p[P_VALUE], t = n->thick, ty = y + (h - t) / 2;
            path_rrect(cr, x, ty, w, t, t / 2); src_rgba(cr, bg); cairo_fill(cr);
            path_rrect(cr, x, ty, cx - x, t, t / 2); src_rgba(cr, fg); cairo_fill(cr);
            cairo_arc(cr, cx, y + h / 2, k / 2, 0, 2 * M_PI); cairo_fill(cr);
            break;
        }
        double vw = w * n->p[P_VALUE];
        if (vw < 0.5) break;
        cairo_save(cr);
        path_rrect(cr, x, y, w, h, n->radius); cairo_clip(cr);
        path_rrect(cr, x, y, vw, h, n->radius); src_rgba(cr, fg); cairo_fill(cr);
        cairo_restore(cr);
        break; }
    case N_ARC: {
        double r = (w < h ? w : h) / 2 - n->thick / 2, cx = x + w / 2, cy = y + h / 2;
        if (r <= 0) break;
        cairo_set_line_width(cr, n->thick);
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx, cy, r, 0, 2 * M_PI); src_rgba(cr, bg); cairo_stroke(cr);
        if (n->p[P_VALUE] > 0.002f) {
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_arc(cr, cx, cy, r, -M_PI_2, -M_PI_2 + 2 * M_PI * n->p[P_VALUE]);
            src_rgba(cr, fg); cairo_stroke(cr);
        }
        break; }
    case N_GRAPH: {
        if (n->nhist < 2) break;
        double st = w / (n->histcap - 1), x0 = x + w - st * (n->nhist - 1);
        for (int i = 0; i < n->nhist; i++) cairo_line_to(cr, x0 + st * i, y + h - 1 - n->hist[i] * (h - 2));
        cairo_path_t *line = cairo_copy_path(cr);
        cairo_line_to(cr, x + w, y + h); cairo_line_to(cr, x0, y + h); cairo_close_path(cr);
        cairo_set_source_rgba(cr, fg[0], fg[1], fg[2], fg[3] * 0.25); cairo_fill(cr);
        cairo_append_path(cr, line); cairo_path_destroy(line);
        cairo_set_line_width(cr, 1.5); src_rgba(cr, fg); cairo_stroke(cr);
        break; }
    }
    if (n->clip && n->first) {
        cairo_save(cr);
        path_rrect(cr, x, y, w, h, n->radius);
        cairo_clip(cr);
        for (Node *c = n->first; c; c = c->next)
            if (c->xf || c->spill || (c->x < n->x + n->w && c->y < n->y + n->h && c->x + c->w > n->x && c->y + c->h > n->y))
                node_paint(c, cr, reg);
        cairo_restore(cr);
    } else for (Node *c = n->first; c; c = c->next) node_paint(c, cr, reg);
    if (n->scroll_on && scroll_max(n) > 0) {        /* penunjuk posisi tipis */
        bool row = n->dir == D_ROW;
        double len = (row ? w : h) - 8, max = scroll_max(n), sz = fmax(24, len * len / (len + max)), at = 4 + (len - sz) * n->p[P_SCROLL] / max;
        cairo_set_source_rgba(cr, fg[0], fg[1], fg[2], 0.3 * fg[3]);
        if (row) path_rrect(cr, x + at, y + h - 5, sz, 3, 1.5); else path_rrect(cr, x + w - 5, y + at, 3, sz, 1.5);
        cairo_fill(cr);
    }
    if (bd[3] > 0 && n->bw > 0) {
        path_rrect(cr, x + n->bw / 2, y + n->bw / 2, w - n->bw, h - n->bw, n->radius - n->bw / 2);
        cairo_set_line_width(cr, n->bw);
        src_rgba(cr, bd);
        cairo_stroke(cr);
    }
    if (group) { cairo_pop_group_to_source(cr); cairo_paint_with_alpha(cr, n->p[P_OPACITY]); }
    if (n->xf) cairo_restore(cr);
}
