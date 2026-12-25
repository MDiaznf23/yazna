/* proc.c — proses anak tanpa thread: posix_spawn + pipe di epoll + SIGCHLD.
 * Output dibaca utuh (bukan 63 karakter pertama) dan dibatasi 1 MiB. */
#define _GNU_SOURCE
#include "yazna.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define OUT_MAX (1u << 20)
extern char **environ;

typedef struct Proc Proc;
struct Proc {
    Proc *next; Gen *gen; Source *src;
    pid_t pid; int fd, ref, status;
    bool lines, eof, exited;
    char *buf; size_t len, cap;
};
static Proc *procs;

pid_t proc_launch(const char *cmd, int in, int out, bool session) {
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    posix_spawn_file_actions_init(&fa);
    posix_spawnattr_init(&at);
    if (in >= 0) posix_spawn_file_actions_adddup2(&fa, in, 0);
    else posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    if (out >= 0) posix_spawn_file_actions_adddup2(&fa, out, 1);
    /* yazna memblokir SIGINT/SIGTERM untuk signalfd; anak tidak boleh mewarisinya */
    sigset_t none, all;
    sigemptyset(&none); sigfillset(&all);
    posix_spawnattr_setsigmask(&at, &none);
    posix_spawnattr_setsigdefault(&at, &all);
    posix_spawnattr_setpgroup(&at, 0);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF |
        (session ? POSIX_SPAWN_SETSID : POSIX_SPAWN_SETPGROUP));
    char *argv[] = { "sh", "-c", (char *)cmd, NULL };
    pid_t pid = -1;
    int e = posix_spawn(&pid, "/bin/sh", &fa, &at, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (e) { fprintf(stderr, "yazna: spawn gagal: %s\n", strerror(e)); return -1; }
    return pid;
}

static void proc_free(Proc *p) {
    for (Proc **q = &procs; *q; q = &(*q)->next) if (*q == p) { *q = p->next; break; }
    if (p->src) src_del(p->src);
    if (p->fd >= 0) close(p->fd);
    if (p->gen) luaL_unref(p->gen->L, LUA_REGISTRYINDEX, p->ref);
    free(p->buf);
    free(p);
}

static void finish(Proc *p) {
    if (!p->eof || !p->exited) return;
    Gen *g = p->gen;
    if (g && !p->lines) {
        while (p->len && p->buf[p->len - 1] == '\n') p->len--;
        lua_pushlstring(g->L, p->buf ? p->buf : "", p->len);
        lua_pushinteger(g->L, WIFEXITED(p->status) ? WEXITSTATUS(p->status) : 128 + WTERMSIG(p->status));
        lua_callref(g, p->ref, 2);
    }
    proc_free(p);
}

static void emit_lines(Proc *p) {
    size_t start = 0;
    for (size_t i = 0; i < p->len; i++) {
        if (p->buf[i] != '\n') continue;
        lua_pushlstring(p->gen->L, p->buf + start, i - start);
        start = i + 1;
        lua_callref(p->gen, p->ref, 1);
    }
    memmove(p->buf, p->buf + start, p->len -= start);
    if (p->len >= OUT_MAX) p->len = 0;      /* baris tak masuk akal: buang */
}

static void on_read(void *ud) {
    Proc *p = ud;
    char tmp[4096];
    for (int i = 0; i < 16; i++) {          /* batasi per-putaran agar UI tetap responsif */
        ssize_t n = read(p->fd, tmp, sizeof tmp);
        if (n > 0) {
            if (p->len + n > OUT_MAX) n = OUT_MAX - p->len;
            if (p->len + n > p->cap) {
                p->cap = (p->len + n) * 2;
                p->buf = realloc(p->buf, p->cap);
            }
            if (n > 0) memcpy(p->buf + p->len, tmp, n);
            p->len += n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) break;
        src_del(p->src); p->src = NULL;
        close(p->fd); p->fd = -1;
        p->eof = true;
        break;
    }
    if (p->lines && p->gen && p->len) emit_lines(p);
    finish(p);
}

void proc_start(Gen *g, const char *cmd, int ref, bool lines) {
    int fd[2];
    Proc *p = calloc(1, sizeof *p);
    p->gen = g; p->ref = ref; p->lines = lines; p->fd = -1;
    p->next = procs; procs = p;
    if (pipe2(fd, O_CLOEXEC) < 0) { proc_free(p); return; }
    p->pid = proc_launch(cmd, -1, fd[1], false);
    close(fd[1]);
    p->fd = fd[0];
    fcntl(p->fd, F_SETFL, O_NONBLOCK);
    p->src = src_add(p->fd, on_read, p);
    if (p->pid < 0) { p->exited = true; p->status = 127 << 8; }
}

/* lepas total: sesi sendiri, tetap hidup walau yazna ditutup */
void proc_exec(const char *cmd) { proc_launch(cmd, -1, -1, true); }

void proc_reap(void) {
    int st; pid_t pid;
    while ((pid = waitpid(-1, &st, WNOHANG)) > 0) {
        if (lock_reap(pid, st) || io_reap(pid, WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st))) continue;
        for (Proc *p = procs; p; p = p->next)
            if (p->pid == pid) { p->exited = true; p->status = st; finish(p); break; }
    }
}

void proc_kill_gen(Gen *g) {
    for (Proc *p = procs, *nx; p; p = nx) {
        nx = p->next;
        if (p->gen != g) continue;
        if (!p->exited && p->pid > 0) kill(-p->pid, SIGTERM);
        proc_free(p);
    }
}
