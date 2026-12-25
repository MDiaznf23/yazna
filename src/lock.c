/* lock.c — `yazna lock`: pengunci sesi. Proses sendiri, terpisah dari bar.
 *
 *   peluncur ──fork──> pengawas ──fork──> pengunci
 *
 * - Peluncur kembali ke shell setelah layar BENAR-BENAR terkunci, sehingga
 *   `yazna lock && systemctl suspend` aman.
 * - Pengawas menjalankan ulang pengunci (tampilan polos, tanpa Lua) bila ia mati
 *   tidak wajar. Di X11 matinya pengunci berarti layar terbuka.
 * - Ada window hitam milik C di bawah tampilan Lua: config yang error atau
 *   lambat tidak pernah memperlihatkan desktop.
 * - Password hanya ada di buffer C ini dan di proses pemeriksa PAM. Lua cuma
 *   menerima panjang dan status. */
#define _GNU_SOURCE
#include "yazna.h"
#include <cairo/cairo-xcb.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

bool g_lock, g_lock_plain;
cairo_surface_t *g_shot;                    /* desktop sebelum terkunci: 1/8 ukuran, sudah diblur */
static int ready_fd = -1;
static xcb_window_t base;
static bool unlocked;
static struct { char s[512]; int n; } pw;
static const char *status = "idle";         /* idle | checking | wrong */
static int fails, chars;
static bool caps;
static pid_t checker;
static uint32_t reset_id;
extern char **environ;

enum { EX_LOCK_FAILED = 2, EX_X_GONE = 3, EX_ABNORMAL = 4 };

/* ================= PAM (proses `yazna __pam`, password lewat stdin) ================= */

static int converse(int n, const struct pam_message **m, struct pam_response **r, void *ud) {
    if (n <= 0 || n > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
    struct pam_response *a = calloc(n, sizeof *a);
    if (!a) return PAM_BUF_ERR;
    for (int i = 0; i < n; i++)
        if (m[i]->msg_style == PAM_PROMPT_ECHO_OFF || m[i]->msg_style == PAM_PROMPT_ECHO_ON) a[i].resp = strdup(ud);
    *r = a;
    return PAM_SUCCESS;
}

/* Layanan yang tidak punya file jatuh ke "other", yang biasanya menolak semua:
 * pengguna akan terkunci di luar. Jadi hanya layanan yang benar-benar ada. */
static const char *pam_service(void) {
    static const char *const s[] = { "yazna", "i3lock", "system-auth", "common-auth", "login" };
    static const char *const d[] = { "/etc/pam.d/", "/usr/lib/pam.d/" };
    char p[64];
    for (size_t i = 0; i < sizeof s / sizeof *s; i++)
        for (int j = 0; j < 2; j++) {
            snprintf(p, sizeof p, "%s%s", d[j], s[i]);
            if (access(p, R_OK) == 0) return s[i];
        }
    return NULL;
}

int lock_pam_main(void) {
    static char b[513];
    struct rlimit no = { 0, 0 };
    setrlimit(RLIMIT_CORE, &no);
    mlock(b, sizeof b);
    size_t n = 0;
    ssize_t k;
    while (n < sizeof b - 1 && (k = read(0, b + n, sizeof b - 1 - n)) > 0) n += k;
    struct passwd *u = getpwuid(getuid());
    const char *svc = pam_service();
    pam_handle_t *h = NULL;
    struct pam_conv c = { converse, b };
    int r = u && svc ? pam_start(svc, u->pw_name, &c, &h) : PAM_ABORT;
    if (r == PAM_SUCCESS) r = pam_authenticate(h, 0);
    if (h) pam_end(h, r);
    explicit_bzero(b, sizeof b);
    return r == PAM_SUCCESS ? 0 : 1;
}

/* ================= peluncur & pengawas ================= */

/* Kembali hanya di proses pengunci. */
void lock_launch(void) {
    if (!pam_service()) { fprintf(stderr, "yazna lock: tidak ada layanan PAM yang bisa dipakai, layar TIDAK dikunci\n"); exit(1); }
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) { perror("yazna lock"); exit(1); }
    pid_t sup = fork();
    if (sup < 0) { perror("yazna lock"); exit(1); }
    if (sup > 0) {
        close(p[1]);
        char c;
        ssize_t n;
        while ((n = read(p[0], &c, 1)) < 0 && errno == EINTR) {}
        if (n == 1) exit(0);
        fprintf(stderr, "yazna lock: gagal, layar TIDAK dikunci\n");
        exit(1);
    }
    close(p[0]);
    setsid();
    /* Pengawas harus hidup selama layar terkunci: abaikan semua sinyal yang bisa diabaikan. */
    for (int s = 1; s < NSIG; s++) if (s != SIGCHLD && s != SIGKILL && s != SIGSTOP) signal(s, SIG_IGN);
    for (bool first = true;; first = false) {
        pid_t w = fork();
        if (w == 0) {
            /* crash harus tetap crash supaya pengawas menggantinya; sisanya tetap diabaikan */
            static const int fatal[] = { SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL, SIGTRAP };
            for (size_t i = 0; i < sizeof fatal / sizeof *fatal; i++) signal(fatal[i], SIG_DFL);
            ready_fd = first ? p[1] : -1;
            g_lock_plain = g_lock_plain || !first;
            g_lock = true;
            return;
        }
        int st = 0;
        if (first) close(p[1]);
        if (w > 0) while (waitpid(w, &st, 0) < 0 && errno == EINTR) {}
        if (w > 0 && WIFEXITED(st) && (WEXITSTATUS(st) == 0 || WEXITSTATUS(st) == EX_LOCK_FAILED || WEXITSTATUS(st) == EX_X_GONE)) _exit(0);
        struct timespec t = { 0, first ? 0 : 200 * 1000000 };
        nanosleep(&t, NULL);
    }
}

/* ================= pengunci ================= */

/* Tangkapan kecil untuk latar blur: 1/8 ukuran, jadi ringan di RAM dan CPU. */
static void take_shot(void) {
    int w = X.scr->width_in_pixels, h = X.scr->height_in_pixels, sw = (w + 7) / 8, sh = (h + 7) / 8;
    cairo_surface_t *r = cairo_xcb_surface_create(X.c, X.scr->root, X.root_visual, w, h);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, sw, sh);
    uint32_t inc = XCB_SUBWINDOW_MODE_INCLUDE_INFERIORS;
    xcb_pixmap_t p = xcb_generate_id(X.c);
    xcb_gcontext_t gc = xcb_generate_id(X.c);
    xcb_create_pixmap(X.c, X.scr->root_depth, p, X.scr->root, w, h);
    xcb_create_gc(X.c, gc, X.scr->root, XCB_GC_SUBWINDOW_MODE, &inc);
    xcb_copy_area(X.c, X.scr->root, p, gc, 0, 0, 0, 0, w, h);
    cairo_surface_destroy(r);
    r = cairo_xcb_surface_create(X.c, p, X.root_visual, w, h);
    cairo_t *cr = cairo_create(s);
    cairo_scale(cr, 0.125, 0.125);
    cairo_set_source_surface(cr, r, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(r);
    xcb_free_pixmap(X.c, p);
    xcb_free_gc(X.c, gc);
    cairo_surface_flush(s);
    unsigned char *d = cairo_image_surface_get_data(s);
    int st = cairo_image_surface_get_stride(s), N = sw > sh ? sw : sh;
    unsigned char *t = malloc(N);
    for (int pass = 0; pass < 6; pass++)
        for (int ch = 0; ch < 3; ch++) {
            bool v = pass & 1;
            int len = v ? sh : sw, lines = v ? sw : sh, step = v ? st : 4, lst = v ? 4 : st, R = 2;
            for (int l = 0; l < lines; l++) {
                unsigned char *q = d + ch + (size_t)l * lst;
                for (int i = 0; i < len; i++) {
                    int sum = 0;
                    for (int j = -R; j <= R; j++) { int e = i + j < 0 ? 0 : i + j >= len ? len - 1 : i + j; sum += q[(size_t)e * step]; }
                    t[i] = sum / (2 * R + 1);
                }
                for (int i = 0; i < len; i++) q[(size_t)i * step] = t[i];
            }
        }
    free(t);
    cairo_surface_mark_dirty(s);
    g_shot = s;
}

static bool has_view(void) {
    if (g_gen) for (Win *w = g_gen->wins; w; w = w->next) if (w->kind == W_LOCK && w->mapped) return true;
    return false;
}

/* tampilan darurat: cincin status di tengah layar hitam */
static void draw_plain(void) {
    if (has_view()) return;
    int w = X.scr->width_in_pixels, h = X.scr->height_in_pixels;
    cairo_surface_t *s = cairo_xcb_surface_create(X.c, base, X.root_visual, w, h);
    cairo_t *cr = cairo_create(s);
    for (int i = 0; i < X.nmon; i++) {
        double cx = X.mon[i].x + X.mon[i].w / 2.0, cy = X.mon[i].y + X.mon[i].h / 2.0;
        cairo_rectangle(cr, cx - 80, cy - 80, 160, 160);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_fill(cr);
        if (*status == 'w') cairo_set_source_rgb(cr, 0.9, 0.35, 0.3);
        else if (*status == 'c') cairo_set_source_rgb(cr, 0.35, 0.6, 0.9);
        else cairo_set_source_rgb(cr, 0.5, 0.5, 0.55);
        cairo_set_line_width(cr, 6);
        cairo_arc(cr, cx, cy, 60, 0, 2 * M_PI);
        cairo_stroke(cr);
        for (int j = 0; j < chars && j < 24; j++) {
            double a = -M_PI_2 + j * 2 * M_PI / 24;
            cairo_arc(cr, cx + 40 * cos(a), cy + 40 * sin(a), 3.5, 0, 2 * M_PI);
            cairo_fill(cr);
        }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

/* Lua diberi tahu sekali per putaran event loop, bukan sekali per ketikan */
static bool dirty;
static void changed(void) { dirty = true; }
void lock_refresh(void) {
    if (!dirty) return;
    dirty = false;
    draw_plain();
    if (!g_gen || g_gen->ref_lock == LUA_NOREF) return;
    lua_State *L = g_gen->L;
    lua_pushinteger(L, chars);
    lua_pushstring(L, status);
    lua_pushinteger(L, fails);
    lua_pushboolean(L, caps);
    lua_callref(g_gen, g_gen->ref_lock, 4);
}
void lock_dirty(void) { changed(); }

/* Keluar dengan status "gagal mengunci" hanya bila memang belum pernah terkunci. */
static bool grab_all(void) {
    for (int i = 0; i < 300 || ready_fd < 0; i++) {
        xcb_grab_keyboard_reply_t *k = xcb_grab_keyboard_reply(X.c, xcb_grab_keyboard(X.c, 0, base,
            XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC), NULL);
        xcb_grab_pointer_reply_t *p = xcb_grab_pointer_reply(X.c, xcb_grab_pointer(X.c, 1, base,
            XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION,
            XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, 0, x_cursor(1), XCB_CURRENT_TIME), NULL);
        bool ok = k && p && k->status == XCB_GRAB_STATUS_SUCCESS && p->status == XCB_GRAB_STATUS_SUCCESS;
        free(k); free(p);
        if (ok) return true;
        if (xcb_connection_has_error(X.c)) return false;
        struct timespec t = { 0, 10 * 1000000 };
        nanosleep(&t, NULL);
    }
    return false;
}

void lock_setup(void) {
    struct rlimit no = { 0, 0 };
    setrlimit(RLIMIT_CORE, &no);
    mlock(&pw, sizeof pw);
    /* popup bar yang terbuka memegang keyboard; minta ditutup dulu */
    ipc_quiet("close-popups");
    if (ready_fd >= 0 && !g_lock_plain) take_shot();
    base = xcb_generate_id(X.c);
    uint32_t v[] = { X.scr->black_pixel, 1, XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_BUTTON_PRESS |
        XCB_EVENT_MASK_VISIBILITY_CHANGE | XCB_EVENT_MASK_EXPOSURE };
    xcb_create_window(X.c, X.scr->root_depth, base, X.scr->root, 0, 0, X.scr->width_in_pixels, X.scr->height_in_pixels,
        0, XCB_WINDOW_CLASS_INPUT_OUTPUT, X.scr->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK, v);
    xcb_change_property(X.c, XCB_PROP_MODE_REPLACE, base, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, 10, "yazna-lock");
    uint32_t rm = XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY;
    xcb_change_window_attributes(X.c, X.scr->root, XCB_CW_EVENT_MASK, &rm);
    xcb_map_window(X.c, base);
    lock_raise();
    if (!grab_all()) _exit(xcb_connection_has_error(X.c) ? EX_X_GONE : EX_LOCK_FAILED);
    if (!key_open()) _exit(ready_fd >= 0 ? EX_LOCK_FAILED : EX_ABNORMAL);
    if (ready_fd >= 0) {                    /* sejak titik ini layar terkunci */
        if (write(ready_fd, "1", 1) < 0) { /* peluncur sudah pergi */ }
        close(ready_fd);
        ready_fd = -1;
    }
}

void lock_raise(void) {
    uint32_t above = XCB_STACK_MODE_ABOVE;
    if (g_gen && has_view()) {
        for (Win *w = g_gen->wins; w; w = w->next)
            if (w->kind == W_LOCK && w->xid) xcb_configure_window(X.c, w->xid, XCB_CONFIG_WINDOW_STACK_MODE, &above);
        uint32_t v[2] = { 0, XCB_STACK_MODE_BELOW };
        for (Win *w = g_gen->wins; w; w = w->next)
            if (w->kind == W_LOCK && w->xid) { v[0] = w->xid; xcb_configure_window(X.c, base, XCB_CONFIG_WINDOW_SIBLING | XCB_CONFIG_WINDOW_STACK_MODE, v); }
    } else xcb_configure_window(X.c, base, XCB_CONFIG_WINDOW_STACK_MODE, &above);
}
void lock_resize(void) {
    if (!base) return;
    uint32_t v[] = { X.scr->width_in_pixels, X.scr->height_in_pixels };
    xcb_configure_window(X.c, base, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, v);
}

static void wipe(void) { explicit_bzero(&pw, sizeof pw); chars = 0; }

static void back_to_idle(Timer *t) { (void)t; if (*status == 'w') { status = "idle"; changed(); } }

static void check(void) {
    int p[2];
    if (!pw.n || checker) return;
    if (pipe2(p, O_CLOEXEC) < 0) return;
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    sigset_t none, all;
    sigemptyset(&none); sigfillset(&all);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[0], 0);
    posix_spawnattr_init(&at);
    posix_spawnattr_setsigmask(&at, &none);
    posix_spawnattr_setsigdefault(&at, &all);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    char *av[] = { "yazna", "__pam", NULL };
    pid_t pid = -1;
    int e = posix_spawn(&pid, "/proc/self/exe", &fa, &at, av, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    close(p[0]);
    if (!e && write(p[1], pw.s, pw.n) == pw.n) { checker = pid; status = "checking"; }
    else { fprintf(stderr, "yazna lock: pemeriksa gagal dijalankan: %s\n", strerror(e)); status = "wrong"; }
    close(p[1]);
    wipe();
    changed();
}

bool lock_reap(pid_t pid, int st) {
    if (!checker || pid != checker) return false;
    checker = 0;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) { unlocked = true; g_quit = true; return true; }
    fails++;
    status = "wrong";
    changed();
    timer_del(timer_find(reset_id));
    reset_id = timer_add(1800, false, false, back_to_idle, NULL)->id;
    return true;
}

/* true = event sudah ditangani di sini dan tidak pernah sampai ke Lua */
bool lock_event(xcb_generic_event_t *e) {
    uint8_t t = e->response_type & 0x7f;
    /* Window apa pun yang muncul atau naik (notifikasi, OSD, popup) langsung
     * ditutupi lagi, supaya isinya tidak terbaca di layar yang terkunci. */
    if (t == XCB_MAP_NOTIFY || t == XCB_CONFIGURE_NOTIFY || t == XCB_VISIBILITY_NOTIFY) {
        xcb_window_t w = t == XCB_MAP_NOTIFY ? ((xcb_map_notify_event_t *)e)->window
                       : t == XCB_CONFIGURE_NOTIFY ? ((xcb_configure_notify_event_t *)e)->window : 0;
        bool ours = w == base || win_by_xid(w);
        if (t == XCB_VISIBILITY_NOTIFY) {
            xcb_visibility_notify_event_t *v = (void *)e;
            if (v->state != XCB_VISIBILITY_UNOBSCURED && (v->window != base || !has_view())) lock_raise();
            return true;
        }
        if (!ours) lock_raise();
        return !ours;
    }
    if (t == XCB_EXPOSE && ((xcb_expose_event_t *)e)->window == base) { draw_plain(); return true; }
    if (t == XCB_KEY_RELEASE) return true;
    if (t != XCB_KEY_PRESS) return false;
    char name[64], text[16];
    uint16_t mods = key_decode((void *)e, name, text);
    caps = mods & XCB_MOD_MASK_LOCK;
    if (checker) { explicit_bzero(text, sizeof text); return true; }
    bool ctrl = mods & XCB_MOD_MASK_CONTROL;
    if (!strcmp(name, "Return") || !strcmp(name, "KP_Enter") || (ctrl && (!strcmp(name, "j") || !strcmp(name, "m")))) { check(); return true; }
    if (!strcmp(name, "Escape") || (ctrl && !strcmp(name, "u"))) wipe();
    else if (!strcmp(name, "BackSpace")) {
        if (pw.n) { do pw.n--; while (pw.n && ((unsigned char)pw.s[pw.n] & 0xc0) == 0x80); chars--; }
        pw.s[pw.n] = 0;
    } else if (!ctrl && (unsigned char)text[0] >= 32 && text[0] != 127) {
        int l = strlen(text);
        if (pw.n + l < (int)sizeof pw.s) { memcpy(pw.s + pw.n, text, l); pw.n += l; chars++; }
    }
    explicit_bzero(text, sizeof text);
    if (*status == 'w') status = "idle";
    changed();
    return true;
}

int lock_exit(void) {
    wipe();
    return unlocked ? 0 : xcb_connection_has_error(X.c) ? EX_X_GONE : EX_ABNORMAL;
}
