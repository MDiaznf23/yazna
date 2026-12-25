/* image.c — PNG, JPEG, SVG, dan piksel mentah. Semua dikecilkan ke ukuran tampil
 * lalu sumbernya dilepas: ikon 24px tidak pernah menyimpan gambar 512px. */
#define _GNU_SOURCE
#include "yazna.h"
#include <dlfcn.h>
#include <glib.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

#define SIDE_MAX 16384

static bool cover_;                         /* penuhi kotak (sisa terpotong), bukan muat di dalamnya */
static double fit_scale(double iw, double ih, double fw, double fh) {
    double kx = fw > 0 ? fw / iw : 0, ky = fh > 0 ? fh / ih : 0;
    return kx && ky ? (cover_ ? fmax(kx, ky) : fmin(kx, ky)) : kx ? kx : ky ? ky : 1;
}

/* ambil alih `s`; kembalikan versi terskala */
static cairo_surface_t *shrink(cairo_surface_t *s, float fw, float fh) {
    double iw = cairo_image_surface_get_width(s), ih = cairo_image_surface_get_height(s);
    double k = fit_scale(iw, ih, fw, fh);
    int w = fmax(1, round(iw * k)), h = fmax(1, round(ih * k));
    if (w == iw && h == ih) return s;
    cairo_surface_t *d = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(d);
    cairo_scale(cr, w / iw, h / ih);
    cairo_set_source_surface(cr, s, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    return d;
}

/* ---------- JPEG: libjpeg bisa langsung mendekode di 1/8..8/8 ukuran ---------- */
typedef struct { struct jpeg_error_mgr m; jmp_buf jb; } JErr;
static void j_exit(j_common_ptr c) { longjmp(((JErr *)c->err)->jb, 1); }
static void j_quiet(j_common_ptr c) { (void)c; }

static cairo_surface_t *load_jpeg(FILE *f, float fw, float fh) {
    struct jpeg_decompress_struct c;
    JErr err;
    cairo_surface_t *volatile s = NULL;
    c.err = jpeg_std_error(&err.m);
    err.m.error_exit = j_exit;
    err.m.output_message = j_quiet;
    if (setjmp(err.jb)) {
        jpeg_destroy_decompress(&c);
        if (s) cairo_surface_destroy(s);
        return NULL;
    }
    jpeg_create_decompress(&c);
    jpeg_stdio_src(&c, f);
    jpeg_read_header(&c, TRUE);
    if (c.image_width > SIDE_MAX || c.image_height > SIDE_MAX) longjmp(err.jb, 1);
    double k = fit_scale(c.image_width, c.image_height, fw, fh);
    c.scale_denom = 8;
    c.scale_num = k >= 1 ? 8 : (int)fmax(1, ceil(k * 8));
    c.out_color_space = JCS_EXT_BGRX;       /* = CAIRO_FORMAT_RGB24 di little-endian */
    jpeg_start_decompress(&c);
    s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, c.output_width, c.output_height);
    if (cairo_surface_status(s)) longjmp(err.jb, 1);
    unsigned char *px = cairo_image_surface_get_data(s);
    int st = cairo_image_surface_get_stride(s);
    while (c.output_scanline < c.output_height) {
        JSAMPROW row = px + (size_t)c.output_scanline * st;
        jpeg_read_scanlines(&c, &row, 1);
    }
    cairo_surface_mark_dirty(s);
    jpeg_finish_decompress(&c);
    jpeg_destroy_decompress(&c);
    return s;
}

/* ---------- SVG: librsvg dibuka hanya saat SVG pertama muncul ----------
 * Library-nya besar, jadi config tanpa SVG tidak perlu menanggungnya, dan
 * Yazna tetap jalan di sistem yang tidak memilikinya. */
typedef struct { double x, y, w, h; } RRect;
static struct {
    int state;                              /* 0 belum dicoba, 1 ada, -1 tidak ada */
    void *(*open)(const char *, GError **);
    int (*size)(void *, double *, double *);
    int (*render)(void *, cairo_t *, const RRect *, GError **);
} R;

static cairo_surface_t *load_svg(const char *path, float fw, float fh) {
    if (!R.state) {
        void *l = dlopen("librsvg-2.so.2", RTLD_LAZY | RTLD_LOCAL);
        if (l) {
            *(void **)&R.open = dlsym(l, "rsvg_handle_new_from_file");
            *(void **)&R.size = dlsym(l, "rsvg_handle_get_intrinsic_size_in_pixels");
            *(void **)&R.render = dlsym(l, "rsvg_handle_render_document");
        }
        R.state = R.open && R.render ? 1 : -1;
        if (R.state < 0) fprintf(stderr, "yazna: librsvg tidak ada, gambar SVG dilewati\n");
    }
    if (R.state < 0) return NULL;
    GError *e = NULL;
    void *h = R.open(path, &e);
    if (!h) { g_clear_error(&e); return NULL; }
    double iw = 0, ih = 0;
    if (!R.size || !R.size(h, &iw, &ih) || iw <= 0 || ih <= 0) iw = ih = 48;
    double k = fit_scale(iw, ih, fw, fh);
    int w = fmin(SIDE_MAX, fmax(1, round(iw * k))), hh = fmin(SIDE_MAX, fmax(1, round(ih * k)));
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, hh);
    cairo_t *cr = cairo_create(s);
    RRect vp = { 0, 0, w, hh };
    bool ok = R.render(h, cr, &vp, &e);
    cairo_destroy(cr);
    g_object_unref(h);
    g_clear_error(&e);
    if (ok) return s;
    cairo_surface_destroy(s);
    return NULL;
}

cairo_surface_t *image_load(const char *path, float fw, float fh, bool cover) {
    cover_ = cover;
    FILE *f = fopen(path, "rbe");
    if (!f) { fprintf(stderr, "yazna: gambar '%s' tidak bisa dibuka\n", path); return NULL; }
    unsigned char m[8] = {0};
    size_t n = fread(m, 1, sizeof m, f);
    cairo_surface_t *s = NULL;
    if (n == 8 && !memcmp(m, "\x89PNG", 4)) {
        s = cairo_image_surface_create_from_png(path);
        if (cairo_surface_status(s)) { cairo_surface_destroy(s); s = NULL; }
    } else if (n >= 2 && m[0] == 0xff && m[1] == 0xd8) {
        rewind(f);
        s = load_jpeg(f, fw, fh);
    } else if (strcasestr(path, ".svg")) s = load_svg(path, fw, fh);
    fclose(f);
    if (!s) { fprintf(stderr, "yazna: gambar '%s' rusak atau formatnya tidak didukung\n", path); return NULL; }
    return shrink(s, fw, fh);
}

/* piksel RGB/RGBA mentah (hint image-data notifikasi) */
cairo_surface_t *image_pixels(const unsigned char *d, size_t len, int w, int h, int stride, int ch, float fw, float fh) {
    cover_ = false;
    if (w < 1 || h < 1 || w > 4096 || h > 4096 || (ch != 3 && ch != 4) || stride < w * ch ||
        (size_t)stride * (h - 1) + (size_t)w * ch > len) return NULL;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(s)) { cairo_surface_destroy(s); return NULL; }
    unsigned char *o = cairo_image_surface_get_data(s);
    int st = cairo_image_surface_get_stride(s);
    for (int y = 0; y < h; y++) {
        const unsigned char *p = d + (size_t)y * stride;
        uint32_t *q = (uint32_t *)(o + (size_t)y * st);
        for (int x = 0; x < w; x++, p += ch) {
            uint32_t a = ch == 4 ? p[3] : 255;
            q[x] = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | p[2] * a / 255;
        }
    }
    cairo_surface_mark_dirty(s);
    return shrink(s, fw, fh);
}
