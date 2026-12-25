/* ipc.c — kontrol dari keybinding:  yazna msg <nama> [arg...]
 * SOCK_SEQPACKET menjaga batas pesan, jadi tidak perlu protokol framing. */
#define _GNU_SOURCE
#include "yazna.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static int lfd = -1;
static struct sockaddr_un addr = { .sun_family = AF_UNIX };

static bool set_path(void) {
    char dir[64];
    const char *run = getenv("XDG_RUNTIME_DIR"), *dpy = getenv("DISPLAY");
    if (!run || !*run) {                    /* mis. startx tanpa logind */
        struct stat st;
        snprintf(dir, sizeof dir, "/tmp/yazna-%d", (int)getuid());
        mkdir(dir, 0700);
        if (lstat(dir, &st) || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077))
            return false;
        run = dir;
    }
    char d[32];
    snprintf(d, sizeof d, "%s", dpy ? dpy : "x");
    for (char *c = d; *c; c++) if (*c == '/') *c = '_';
    int n = snprintf(addr.sun_path, sizeof addr.sun_path, "%s/yazna%s.sock", run, d);
    return n > 0 && n < (int)sizeof addr.sun_path;
}

static int dial(int sec) {
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    struct timeval tv = { .tv_sec = sec };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (connect(fd, (void *)&addr, sizeof addr) == 0) return fd;
    close(fd);
    return -1;
}

static void on_conn(void *ud) {
    (void)ud;
    int fd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) return;
    struct timeval tv = { .tv_usec = 100000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char buf[4096];
    ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
    if (n > 0) {
        buf[n] = 0;
        const char *reply = "ok";
        if (!strcmp(buf, "quit")) g_quit = true;
        else if (!strcmp(buf, "reload")) g_reload = true;
        else if (g_gen) {
            lua_State *L = g_gen->L;
            int top = lua_gettop(L);
            lua_rawgeti(L, LUA_REGISTRYINDEX, g_gen->ref_msg);
            lua_pushlstring(L, buf, n);
            reply = lua_docall(g_gen, 1, 1) && lua_isstring(L, -1) ? lua_tostring(L, -1) : "error (lihat log yazna)";
            send(fd, reply, strlen(reply), MSG_NOSIGNAL);
            lua_settop(L, top);
            close(fd);
            return;
        }
        send(fd, reply, strlen(reply), MSG_NOSIGNAL);
    }
    close(fd);
}

bool ipc_serve(void) {
    if (!set_path()) { fprintf(stderr, "yazna: IPC dimatikan (path socket tidak aman)\n"); return true; }
    int fd = dial(1);
    if (fd >= 0) { close(fd); return false; }   /* sudah ada instance lain */
    unlink(addr.sun_path);
    lfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    mode_t old = umask(077);
    bool ok = bind(lfd, (void *)&addr, sizeof addr) == 0 && listen(lfd, 4) == 0;
    umask(old);
    if (ok) src_add(lfd, on_conn, NULL);
    else { perror("yazna: ipc"); close(lfd); lfd = -1; }
    return true;
}

void ipc_close(void) { if (lfd >= 0) { close(lfd); unlink(addr.sun_path); } }

void ipc_quiet(const char *msg) {
    int fd = set_path() ? dial(1) : -1;
    if (fd < 0) return;
    char b[16];
    send(fd, msg, strlen(msg), MSG_NOSIGNAL);
    if (recv(fd, b, sizeof b, 0) < 0) { /* sibuk: grab akan diulang */ }
    close(fd);
}

int ipc_send(int argc, char **argv) {
    char buf[4096]; size_t len = 0;
    if (argc < 1) { fprintf(stderr, "pakai: yazna msg <nama> [arg...]\n"); return 2; }
    for (int i = 0; i < argc; i++) {        /* argumen dipisah \x1f */
        size_t l = strlen(argv[i]);
        if (len + l + 1 >= sizeof buf) { fprintf(stderr, "pesan terlalu panjang\n"); return 2; }
        if (i) buf[len++] = '\x1f';
        memcpy(buf + len, argv[i], l); len += l;
    }
    int fd = set_path() ? dial(5) : -1;
    if (fd < 0) { fprintf(stderr, "yazna tidak berjalan di DISPLAY ini\n"); return 1; }
    send(fd, buf, len, MSG_NOSIGNAL);
    ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
    close(fd);
    if (n < 0) return 1;
    buf[n] = 0;
    puts(buf);
    return strncmp(buf, "error", 5) ? 0 : 1;
}
