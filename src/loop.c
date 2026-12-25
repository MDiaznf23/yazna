/* loop.c — epoll + timer.
 * Semua timer berbagi SATU timerfd (CLOCK_BOOTTIME, jadi benar setelah laptop
 * bangun dari suspend). Timer "aligned" jatuh di kelipatan jam dinding, sehingga
 * jam, CPU, baterai, dst. bangun bersamaan — sekali wakeup, bukan berkali-kali. */
#include "yazna.h"
#include <math.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

struct Source { int fd; FdFn fn; void *ud; bool dead; Source *next; };

static int ep = -1, tfd = -1;
static Source *dead_src;
static Timer *timers;
static uint32_t timer_serial;
static double armed = -1;

double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static double align_due(double every) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    double wall = t.tv_sec * 1e3 + t.tv_nsec / 1e6;
    return now_ms() + (every - fmod(wall, every)) + 1; /* +1ms: pasti lewat batas */
}

static Source *add(int fd, uint32_t evs, FdFn fn, void *ud) {
    Source *s = calloc(1, sizeof *s);
    s->fd = fd; s->fn = fn; s->ud = ud;
    struct epoll_event ev = { .events = evs, .data.ptr = s };
    epoll_ctl(ep, EPOLL_CTL_ADD, fd, &ev);
    return s;
}
Source *src_add(int fd, FdFn fn, void *ud) { return add(fd, EPOLLIN, fn, ud); }
Source *src_add_out(int fd, FdFn fn, void *ud) { return add(fd, EPOLLOUT, fn, ud); }

/* Source baru benar-benar di-free setelah batch event selesai, supaya pointer
 * yang masih ada di array epoll tidak menggantung. */
void src_del(Source *s) {
    if (!s || s->dead) return;
    epoll_ctl(ep, EPOLL_CTL_DEL, s->fd, NULL);
    s->dead = true;
    s->next = dead_src; dead_src = s;
}

Timer *timer_add(double ms, bool repeat, bool aligned, TimerFn fn, void *ud) {
    if (!(ms >= 0)) ms = 0;
    if (repeat && ms < 1) ms = 1;
    Timer *t = calloc(1, sizeof *t);
    t->every = repeat ? ms : 0;
    t->aligned = aligned && repeat;
    t->due = t->aligned ? align_due(ms) : now_ms() + ms;
    t->fn = fn; t->ud = ud; t->ref = LUA_NOREF; t->id = ++timer_serial;
    t->next = timers; timers = t;
    return t;
}

void timer_del(Timer *t) { if (t) t->dead = true; }

Timer *timer_find(uint32_t id) {
    for (Timer *t = timers; t; t = t->next) if (t->id == id && !t->dead) return t;
    return NULL;
}

void timer_del_gen(Gen *g) {
    for (Timer *t = timers; t; t = t->next) if (t->gen == g) { t->dead = true; t->gen = NULL; }
}

static void timers_sweep(void) {
    for (Timer **p = &timers; *p;) {
        Timer *t = *p;
        if (!t->dead) { p = &t->next; continue; }
        *p = t->next;
        if (t->gen && t->ref != LUA_NOREF) luaL_unref(t->gen->L, LUA_REGISTRYINDEX, t->ref);
        free(t);
    }
}

static void timers_run(void) {
    uint64_t n;
    if (read(tfd, &n, sizeof n) < 0) { /* sudah kosong */ }
    armed = -1;
    double now = now_ms();
    /* timer baru masuk di kepala list, jadi tidak ikut diproses di putaran ini */
    for (Timer *t = timers; t; t = t->next) {
        if (t->dead || t->due > now) continue;
        if (t->every > 0) t->due = t->aligned ? align_due(t->every) : now + t->every;
        else t->dead = true;
        t->fn(t);
    }
}

static void timers_arm(void) {
    timers_sweep();
    double next = -1;
    for (Timer *t = timers; t; t = t->next) if (next < 0 || t->due < next) next = t->due;
    if (next == armed) return;
    armed = next;
    struct itimerspec ts = {0};
    if (next >= 0) {
        ts.it_value.tv_sec = (time_t)(next / 1e3);
        ts.it_value.tv_nsec = (long)(fmod(next, 1e3) * 1e6);
        if (!ts.it_value.tv_sec && !ts.it_value.tv_nsec) ts.it_value.tv_nsec = 1;
    }
    timerfd_settime(tfd, TFD_TIMER_ABSTIME, &ts, NULL);
}

void loop_init(void) {
    ep = epoll_create1(EPOLL_CLOEXEC);
    tfd = timerfd_create(CLOCK_BOOTTIME, TFD_NONBLOCK | TFD_CLOEXEC);
    struct epoll_event ev = { .events = EPOLLIN, .data.ptr = NULL };
    epoll_ctl(ep, EPOLL_CTL_ADD, tfd, &ev);
}

void loop_wait(void) {
    struct epoll_event ev[16];
    timers_arm();
    int n = epoll_wait(ep, ev, 16, -1);
    g_stats.wakeups++;
    for (int i = 0; i < n; i++) {
        Source *s = ev[i].data.ptr;
        if (!s) timers_run();
        else if (!s->dead) s->fn(s->ud);
    }
    while (dead_src) { Source *s = dead_src; dead_src = s->next; free(s); }
}
