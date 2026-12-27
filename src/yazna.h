/* yazna.h — tipe & fungsi yang dipakai lintas modul.
 *
 *   main.c   argumen, generasi config (hot reload), event loop utama
 *   loop.c   epoll + timer (satu timerfd untuk semua timer)
 *   x11.c    koneksi, atom, monitor, wallpaper, EWMH
 *   win.c    panel / overlay / popup, layout & paint per-window, input
 *   node.c   scene tree: properti, ukur, susun, gambar, animasi
 *   canvas.c gambar bebas dari Lua
 *   image.c  PNG / JPEG / SVG / piksel mentah
 *   io.c     socket, proses dua arah, pantau file, dll.
 *   lock.c   pengunci layar (`yazna lock`)
 *   key.c    keyboard & tempel
 *   tray.c   system tray XEmbed
 *   bus.c    D-Bus
 *   proc.c   spawn/listen/exec tanpa thread
 *   ipc.c    `yazna msg ...`
 *   api.c    jembatan C <-> Lua (tabel _c); API publik ada di folder runtime/
 */
#ifndef YAZNA_H
#define YAZNA_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <cairo/cairo.h>
#include <pango/pangocairo.h>
#include <xcb/xcb.h>
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#define YAZNA_VERSION "0.4.15"
#define MAX_MON 8

typedef struct Gen Gen;
typedef struct Node Node;
typedef struct Win Win;

/* ---------- loop.c ---------- */
typedef struct Source Source;
typedef struct Timer Timer;
typedef void (*FdFn)(void *ud);
typedef void (*TimerFn)(Timer *t);
struct Timer {
    Timer *next;
    double due, every;      /* ms, CLOCK_BOOTTIME; every=0 -> sekali jalan */
    bool aligned, dead;     /* aligned: jatuh tepat di kelipatan jam dinding */
    TimerFn fn;
    void *ud;
    Gen *gen;
    int ref;
    uint32_t id;
};
void    loop_init(void);
void    loop_wait(void);                 /* tidur sampai ada event, lalu dispatch */
Source *src_add(int fd, FdFn fn, void *ud);
Source *src_add_out(int fd, FdFn fn, void *ud);   /* bangun saat fd siap ditulis */
void    src_del(Source *s);              /* tidak menutup fd */
double  now_ms(void);
Timer  *timer_add(double ms, bool repeat, bool aligned, TimerFn fn, void *ud);
void    timer_del(Timer *t);
Timer  *timer_find(uint32_t id);
void    timer_del_gen(Gen *g);

/* ---------- x11.c ---------- */
#define ATOMS(X) \
    X(_NET_WM_WINDOW_TYPE) X(_NET_WM_WINDOW_TYPE_DOCK) X(_NET_WM_WINDOW_TYPE_POPUP_MENU) \
    X(_NET_WM_WINDOW_TYPE_NOTIFICATION) X(_NET_WM_STRUT) X(_NET_WM_STRUT_PARTIAL) \
    X(_NET_WM_DESKTOP) X(_NET_WM_STATE) X(_NET_WM_STATE_STICKY) X(_NET_WM_STATE_ABOVE) \
    X(_NET_WM_STATE_BELOW) X(_NET_WM_STATE_SKIP_TASKBAR) X(_NET_WM_STATE_SKIP_PAGER) \
    X(_NET_WM_STATE_DEMANDS_ATTENTION) X(_NET_WM_NAME) X(_NET_CURRENT_DESKTOP) \
    X(_NET_NUMBER_OF_DESKTOPS) X(_NET_DESKTOP_NAMES) X(_NET_ACTIVE_WINDOW) \
    X(_NET_CLIENT_LIST) X(_MOTIF_WM_HINTS) X(_XROOTPMAP_ID) X(UTF8_STRING) X(I3_SOCKET_PATH) \
    X(MANAGER) X(_NET_SYSTEM_TRAY_OPCODE) X(_NET_SYSTEM_TRAY_ORIENTATION) X(_NET_SYSTEM_TRAY_VISUAL) \
    X(XdndAware) X(XdndEnter) X(XdndPosition) X(XdndStatus) X(XdndLeave) X(XdndDrop) X(XdndFinished) \
    X(_XEMBED) X(_XEMBED_INFO) X(WM_PROTOCOLS) X(WM_DELETE_WINDOW) X(WM_CHANGE_STATE) \
    X(_NET_WM_WINDOW_TYPE_NORMAL) X(_NET_CLOSE_WINDOW) X(_NET_WM_STATE_HIDDEN) X(CLIPBOARD) X(YAZNA_PASTE)
enum {
#define X(a) A##a,
    ATOMS(X)
#undef X
    ATOM_N
};
typedef struct { int x, y, w, h; char name[32]; bool primary; } Mon;
typedef struct {
    xcb_connection_t *c;
    xcb_screen_t *scr;
    xcb_visualtype_t *visual, *root_visual;
    uint8_t depth;
    xcb_colormap_t cmap;
    xcb_atom_t atom[ATOM_N], cm_atom, tray_atom;
    xcb_window_t cm_owner;          /* compositor aktif? 0 = tidak ada */
    uint8_t randr_event, xfixes_event;
    bool has_shape;
    bool i3, debug;
    Mon mon[MAX_MON];
    int nmon;
    cairo_surface_t *wall;          /* wallpaper, untuk pseudo-transparansi */
    bool wm_dirty;
} X11;
extern X11 X;
bool x_init(void);
xcb_visualtype_t *x_visual(xcb_visualid_t id, uint8_t *depth);
void x_pump(void);                       /* proses semua event yang antri */
bool x_pending(void);
xcb_cursor_t x_cursor(int kind);         /* indeks sama dengan daftar `cursor` di node.c */
void x_monitors(void);
void x_wallpaper(void);
void x_push_wm(lua_State *L, bool want_windows);          /* push tabel status EWMH */
void x_root_msg(xcb_window_t w, xcb_atom_t type, uint32_t a, uint32_t b);
xcb_get_property_reply_t *x_prop(xcb_window_t w, xcb_atom_t a, xcb_atom_t type, uint32_t len);

/* ---------- node.c ---------- */
enum { N_BOX, N_TEXT, N_IMAGE, N_BAR, N_ARC, N_GRAPH, N_TRAY, N_CANVAS };
enum { D_ROW, D_COL, D_STACK };
enum { AL_START, AL_CENTER, AL_END, AL_STRETCH, AL_BETWEEN };
enum { EV_CLICK, EV_SCROLL, EV_ENTER, EV_LEAVE, EV_DRAG, EV_RELEASE, EV_MOTION, EV_DRAW, EV_OVER, EV_AWAY, EV_N };
/* properti yang bisa dianimasikan disimpan berurutan sebagai float */
enum { P_W, P_H, P_OPACITY, P_VALUE, P_BG, P_BG2 = P_BG + 4, P_FG = P_BG2 + 4,
       P_BORDER = P_FG + 4, P_X = P_BORDER + 4, P_Y, P_ROT, P_SCALE, P_TX, P_TY, P_SCROLL, P_SHADOW, P_N = P_SHADOW + 4 };
enum { PL_FILL, PL_FREE, PL_AT };           /* PL_AT: sejajar plx, ply */
struct Node {
    uint8_t type, dir, align, justify, place, plx, ply, ease, cursor;
    bool xf;                             /* punya transformasi (putar/skala/geser) */
    bool spill;                          /* gambarnya atau isinya bisa keluar kotaknya */
    bool soft_wheel;                     /* on_scroll mengalah kepada y.scroll di atasnya */
    bool clip, scroll_on, markup, tint, cover, shot, uniform;
    int content, maxh;                   /* scroll: panjang isi; maxh: batas tinggi */
    float sh_blur, sh_x, sh_y; cairo_surface_t *sh; int sh_key;
    bool visible, hov, laid, grad_v, has_bg2, wrap, tdirty, imgdirty;
    int idx; uint32_t serial;
    Gen *gen; Win *win;                  /* win hanya diisi di root */
    Node *parent, *first, *last, *next;
    int x, y, w, h;                      /* hasil layout, koordinat window */
    int nw, nh, tw, th;                  /* ukuran alami; tw/th = teks */
    int pad[4], gap, minw, maxw, minh;   /* pad: atas kanan bawah kiri */
    float grow, radius, bw, thick, knob;
    float p[P_N];
    int caret, scroll;                   /* teks: posisi kursor (byte), -1 = tidak ada */
    int trans;                           /* durasi transisi, ms */
    PangoLayout *pl;
    char *family; float size; int weight;
    char *src; cairo_surface_t *img; xcb_window_t preview;
    float *hist; int nhist, histcap;
    int ev[EV_N];
};
Node  *node_new(Gen *g, int type);
Node  *node_get(Gen *g, double id);
double node_id(const Node *n);
void   node_free(Node *n);
void   node_unlink(Node *n);
void   node_append(Node *p, Node *c);
void   node_set(lua_State *L, Node *n, const char *key, int vi);
void   node_measure(Node *n);
void   node_arrange(Node *n, int x, int y, int w, int h);
void   node_damage(Node *n);
void   node_local(Node *n, double *x, double *y);  /* titik window -> koordinat node (tanpa transformasi) */
bool   node_scroll(Node *n, float px);  /* true bila posisinya berubah */
bool   node_in_scroll(Node *n);         /* berada di dalam y.scroll? */
void   node_reveal(Node *n);
bool   color_parse(const char *s, float *c);
void   path_rrect(cairo_t *cr, double x, double y, double w, double h, double r);
void   text_draw(cairo_t *cr, double x, double y, const char *s, size_t len, const char *font, double size, int weight, double align, int *w, int *h);
void   canvas_open(lua_State *L);
void   canvas_draw(Node *n);
void   node_paint(Node *n, cairo_t *cr, const cairo_region_t *reg);
Win   *node_win(Node *n);
void   anim_after_paint(void);
void   anim_drop_gen(Gen *g);
int    anim_count(void);

/* ---------- image.c ---------- */
cairo_surface_t *image_load(const char *path, float fw, float fh, bool cover);
cairo_surface_t *image_pixels(const unsigned char *d, size_t len, int w, int h, int stride, int ch, float fw, float fh);

/* ---------- key.c ---------- */
bool key_open(void);
uint16_t key_decode(xcb_key_press_event_t *e, char name[64], char text[16]);
void key_bind(Gen *g, const char *spec, int ref);
void key_bind_apply(Gen *g);
void key_bind_drop(Gen *g);
void win_yield(Win *w, bool used);
void win_active_changed(void);
void key_close(void);
bool key_layout_event(xcb_generic_event_t *e);
void key_event(xcb_key_press_event_t *e);
void paste_request(Gen *g, xcb_window_t w, int ref);
void paste_event(xcb_selection_notify_event_t *e);
void paste_drop_gen(Gen *g);

/* ---------- io.c ---------- */
extern const luaL_Reg io_funcs[];
bool io_reap(pid_t pid, int code);
void io_drop_gen(Gen *g);

/* ---------- lock.c ---------- */
extern bool g_lock, g_lock_plain;
extern cairo_surface_t *g_shot;
int  lock_pam_main(void);
void lock_launch(void);
void lock_setup(void);
void lock_raise(void);
void lock_resize(void);
void lock_dirty(void);
void lock_refresh(void);
bool lock_event(xcb_generic_event_t *e);
bool lock_reap(pid_t pid, int status);
int  lock_exit(void);

/* ---------- tray.c ---------- */
void tray_sync(void);
void tray_stop(void);
void tray_host_gone(xcb_window_t x);
void tray_owner_changed(void);
int  tray_count(void);
int  tray_width(Node *t);
void tray_paint(Node *t, cairo_t *cr);
bool tray_event(xcb_generic_event_t *e);

/* ---------- preview.c ---------- */
void preview_start(void);
void preview_stop(void);
void preview_track(const xcb_window_t *c, int nc);
bool preview_event(xcb_generic_event_t *e);
bool preview_has(xcb_window_t c);
cairo_surface_t *preview_get(xcb_window_t c, int mw, int mh, int *w, int *h);

/* ---------- bus.c ---------- */
void bus_pump(void);
void bus_retry(void);
void bus_close(void);
void bus_drop_gen(Gen *g);
int  bus_call(lua_State *L);
int  bus_emit(lua_State *L);
int  bus_match(lua_State *L);
int  bus_name(lua_State *L);

/* ---------- win.c ---------- */
enum { W_PANEL, W_OVERLAY, W_POPUP, W_FLOAT, W_LOCK };
enum { E_TOP, E_BOTTOM, E_LEFT, E_RIGHT };
struct Win {
    Win *next;
    Gen *gen;
    int kind, id;
    xcb_window_t xid; xcb_pixmap_t pix; xcb_gcontext_t gc;
    int pixw, pixh;
    int x, y, w, h;                      /* geometri aktual */
    int rx, ry, rw, rh;                  /* geometri terakhir yang diminta */
    int mon, edge, reserve, size;        /* reserve: -1 auto, 0 tidak, >0 px */
    int margin[4], offset;
    int in0, in1;                        /* panel kiri/kanan: ruang milik panel atas/bawah */
    bool below, grab, layout, mapped;
    int cursor;
    int ax, ay;                          /* overlay: 0 kiri/atas 1 tengah 2 kanan/bawah */
    int arx, ary, arw, arh;              /* popup: kotak jangkar di root */
    Node *root;
    cairo_region_t *dmg;
    int side;                            /* popup: sisi jangkar, seperti E_* (E_BOTTOM bawaan) */
    bool through, resizable, keys;       /* tembus klik / boleh diubah ukurannya / terima tombol lewat fokus */
    char *title, *cls;
    bool kbd, got_ptr, got_kbd;          /* grab yang diminta / didapat */
    bool capture;                        /* semua tombol ke on_key, termasuk Super dan pintasan program lain */
    int tries;
    bool yielded, used; double freed, resume;   /* dilepas untuk pintasan WM; pintasannya dipakai; kapan dilepas; kapan boleh diambil lagi */
    xcb_window_t act;                    /* window aktif saat dilepas */
    int close_ref, key_ref;
};
Win  *win_new(Gen *g, int kind);
void  win_free(Win *w);
void  win_realize(Win *w, Gen *old);
void  win_title(Win *w, const char *t);
void  win_damage(Win *w, int x, int y, int ww, int hh);
void  win_damage_all(Win *w);
void  win_update(Win *w);                /* layout + paint bila perlu */
Win  *win_by_xid(xcb_window_t x);
Win  *win_by_id(Gen *g, int id);
void  win_event(xcb_generic_event_t *e);
void  win_motion_flush(void);

/* ---------- proc.c ---------- */
void proc_start(Gen *g, const char *cmd, int ref, bool lines);
void proc_exec(const char *cmd);
pid_t proc_launch(const char *cmd, int in, int out, bool session);
void proc_reap(void);
void proc_kill_gen(Gen *g);

/* ---------- ipc.c ---------- */
bool ipc_serve(void);
void ipc_close(void);
int  ipc_send(int argc, char **argv);
void ipc_quiet(const char *msg);          /* kirim ke bar yang berjalan, bila ada */

/* ---------- api.c / main.c ---------- */
struct Gen {
    lua_State *L;
    size_t mem, mem_limit;
    Node **nodes; int cap, count, freehead; uint32_t serial;
    Win *wins; int win_serial;
    int used[MAX_MON][4];                /* px yang sudah dipakai panel per sisi */
    int ref_flush, ref_wm, ref_msg, ref_bus, ref_save, ref_lock;
    bool want_windows;                   /* config memakai y.wm.windows */
    Node *tray;
    bool drawing;                        /* draw() kanvas sedang berjalan */
    int guard;                           /* >0: sedang di dalam pcall */
    int fps;
    bool live;
};
typedef struct { uint64_t frames, pixels, wakeups; } Stats;
extern Stats g_stats;
extern Gen *g_gen;
extern bool g_quit, g_reload;
bool api_open(Gen *g);
bool lua_docall(Gen *g, int nargs, int nret);   /* pcall + traceback ke stderr */
bool lua_callref(Gen *g, int ref, int nargs);   /* fungsi dari registry; args sudah di-push */
#endif
