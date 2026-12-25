/* canvas.c — gambar bebas dari Lua. Callback draw() menggambar ke surface milik
 * node SEBELUM window di-paint, jadi kode Lua bebas mengubah apa pun tanpa
 * mengganggu pohon yang sedang digambar. Hasilnya disimpan sampai diminta ulang. */
#include "yazna.h"
#include <math.h>
#include <string.h>

typedef struct { cairo_t *cr; } Cv;         /* cr = NULL setelah draw() selesai */

static cairo_t *CR(lua_State *L) {
    Cv *c = luaL_checkudata(L, 1, "yazna.canvas");
    if (!c->cr) luaL_error(L, "kanvas hanya bisa dipakai di dalam draw()");
    return c->cr;
}
#define N(i) luaL_checknumber(L, i)
#define SELF lua_settop(L, 1); return 1     /* semua metode bisa dirantai */
#define F0(name, call) static int cv_##name(lua_State *L) { cairo_t *cr = CR(L); call; SELF; }

F0(move_to, cairo_move_to(cr, N(2), N(3)))
F0(line_to, cairo_line_to(cr, N(2), N(3)))
F0(curve_to, cairo_curve_to(cr, N(2), N(3), N(4), N(5), N(6), N(7)))
F0(rect, cairo_rectangle(cr, N(2), N(3), N(4), N(5)))
F0(rrect, path_rrect(cr, N(2), N(3), N(4), N(5), N(6)))
F0(new_path, cairo_new_path(cr))
F0(close, cairo_close_path(cr))
F0(fill, if (lua_toboolean(L, 2)) cairo_fill_preserve(cr); else cairo_fill(cr))
F0(stroke, if (lua_toboolean(L, 2)) cairo_stroke_preserve(cr); else cairo_stroke(cr))
F0(clip, cairo_clip(cr))
F0(paint, cairo_paint_with_alpha(cr, luaL_optnumber(L, 2, 1)))
F0(save, cairo_save(cr))
F0(restore, cairo_restore(cr))
F0(translate, cairo_translate(cr, N(2), N(3)))
F0(scale, double k = N(2); double q = luaL_optnumber(L, 3, k); if (k != 0 && q != 0) cairo_scale(cr, k, q))
F0(rotate, cairo_rotate(cr, N(2) * M_PI / 180))
F0(line_width, cairo_set_line_width(cr, N(2)))
/* sudut dalam derajat, 0 = kanan, searah jarum jam */
F0(arc, double a = N(5) * M_PI / 180; double b = N(6) * M_PI / 180;
    if (a <= b) cairo_arc(cr, N(2), N(3), N(4), a, b); else cairo_arc_negative(cr, N(2), N(3), N(4), a, b))
F0(circle, cairo_new_sub_path(cr); cairo_arc(cr, N(2), N(3), N(4), 0, 2 * M_PI))

static int cv_cap(lua_State *L) {
    static const char *const o[] = { "butt", "round", "square", NULL };
    cairo_set_line_cap(CR(L), luaL_checkoption(L, 2, NULL, o)); SELF;
}
static int cv_join(lua_State *L) {
    static const char *const o[] = { "miter", "round", "bevel", NULL };
    cairo_set_line_join(CR(L), luaL_checkoption(L, 2, NULL, o)); SELF;
}
static int cv_operator(lua_State *L) {
    static const char *const o[] = { "over", "clear", "source", "add", "in", "out", "atop", "xor", "multiply", "screen", NULL };
    static const cairo_operator_t v[] = { CAIRO_OPERATOR_OVER, CAIRO_OPERATOR_CLEAR, CAIRO_OPERATOR_SOURCE, CAIRO_OPERATOR_ADD, CAIRO_OPERATOR_IN,
        CAIRO_OPERATOR_OUT, CAIRO_OPERATOR_ATOP, CAIRO_OPERATOR_XOR, CAIRO_OPERATOR_MULTIPLY, CAIRO_OPERATOR_SCREEN };
    cairo_set_operator(CR(L), v[luaL_checkoption(L, 2, NULL, o)]); SELF;
}
static int cv_dash(lua_State *L) {
    double d[8]; int n = 0;
    cairo_t *cr = CR(L);
    for (int i = 2; i <= lua_gettop(L) && n < 8; i++) if ((d[n] = N(i)) > 0) n++;
    cairo_set_dash(cr, d, n, 0); SELF;
}
static void color(lua_State *L, int i, float *c) {
    if (!color_parse(luaL_checkstring(L, i), c)) luaL_error(L, "warna '%s' tidak valid", lua_tostring(L, i));
}
static int cv_color(lua_State *L) {
    float c[4]; cairo_t *cr = CR(L);
    color(L, 2, c);
    cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3]); SELF;
}
/* linear(x0,y0,x1,y1, warna...) dan radial(x,y,r, warna...): warna berjarak rata */
static int gradient(lua_State *L, bool radial) {
    cairo_t *cr = CR(L);
    int first = radial ? 5 : 6, n = lua_gettop(L) - first + 1;
    if (n < 2) return luaL_error(L, "gradasi butuh minimal dua warna");
    float c[16][4];
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) color(L, first + i, c[i]);
    cairo_pattern_t *p = radial ? cairo_pattern_create_radial(N(2), N(3), 0, N(2), N(3), N(4))
                                : cairo_pattern_create_linear(N(2), N(3), N(4), N(5));
    for (int i = 0; i < n; i++) cairo_pattern_add_color_stop_rgba(p, i / (n - 1.0), c[i][0], c[i][1], c[i][2], c[i][3]);
    cairo_set_source(cr, p);
    cairo_pattern_destroy(p); SELF;
}
static int cv_linear(lua_State *L) { return gradient(L, false); }
static int cv_radial(lua_State *L) { return gradient(L, true); }

/* text(x, y, teks, { font, size, weight, align = "left|center|right" }) -> lebar, tinggi; y = atas teks */
static int cv_text(lua_State *L) {
    cairo_t *cr = CR(L);
    double x = N(2), y = N(3);
    size_t len;
    const char *s = luaL_checklstring(L, 4, &len);
    const char *font = "Sans", *al = "left";
    double size = 13; int weight = 400;
    if (lua_istable(L, 5)) {
        lua_getfield(L, 5, "font"); font = luaL_optstring(L, -1, font);
        lua_getfield(L, 5, "align"); al = luaL_optstring(L, -1, al);
        lua_getfield(L, 5, "size"); size = luaL_optnumber(L, -1, size);
        lua_getfield(L, 5, "weight"); weight = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "bold") ? 700 : 400;
    }
    int w, h;
    text_draw(cr, x, y, s, len, font, size, weight, *al == 'c' ? 0.5 : *al == 'r' ? 1 : 0, &w, &h);
    lua_pushinteger(L, w); lua_pushinteger(L, h);
    return 2;
}
static int cv_image(lua_State *L) {         /* image(path, x, y, w, h) */
    cairo_t *cr = CR(L);
    cairo_surface_t *s = image_load(luaL_checkstring(L, 2), luaL_optnumber(L, 5, 0), luaL_optnumber(L, 6, 0), false);
    if (s) {
        cairo_save(cr);
        cairo_set_source_surface(cr, s, N(3), N(4));
        cairo_paint(cr);
        cairo_restore(cr);
        cairo_surface_destroy(s);
    }
    SELF;
}

void canvas_open(lua_State *L) {
    static const luaL_Reg m[] = {
#define M(n) { #n, cv_##n }
        M(move_to), M(line_to), M(curve_to), M(rect), M(rrect), M(new_path), M(close), M(fill), M(stroke), M(clip), M(paint),
        M(save), M(restore), M(translate), M(scale), M(rotate), M(line_width), M(arc), M(circle), M(cap), M(join), M(operator),
        M(dash), M(color), M(linear), M(radial), M(text), M(image), { NULL, NULL }
#undef M
    };
    luaL_newmetatable(L, "yazna.canvas");
    lua_newtable(L);
    luaL_register(L, NULL, m);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);
}

/* dipanggil per node kanvas yang kotor */
void canvas_draw(Node *n) {
    Gen *g = n->gen;
    lua_State *L = g->L;
    double id = node_id(n);
    n->imgdirty = false;
    if (n->img) cairo_surface_destroy(n->img);
    n->img = NULL;
    if (n->w < 1 || n->h < 1 || n->w > 8192 || n->h > 8192 || n->ev[EV_DRAW] == LUA_NOREF) return;
    int w = n->w, h = n->h;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(s);
    Cv *c = lua_newuserdata(L, sizeof *c);
    c->cr = cr;
    luaL_getmetatable(L, "yazna.canvas");
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);                   /* salinan menahan userdata sampai selesai */
    lua_insert(L, -2);
    lua_pushinteger(L, w); lua_pushinteger(L, h);
    g->drawing = true;
    lua_callref(g, n->ev[EV_DRAW], 3);
    g->drawing = false;
    c->cr = NULL;
    lua_pop(L, 1);
    cairo_destroy(cr);
    n = node_get(g, id);                    /* bisa saja dihapus oleh draw() */
    if (n && !n->img) { n->img = s; node_damage(n); } else cairo_surface_destroy(s);
}
