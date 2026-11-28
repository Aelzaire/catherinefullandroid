/* Android diagnostic sampler: per-thread CPU-time timers (only fire while a thread runs) record the interrupted PC.
   Every 10 s it logs per-thread CPU use and the hottest libmain offsets, symbolised offline. */
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define RING (1u << 16)
static uintptr_t ring_pc[RING];
static atomic_uint ring_head;
static uintptr_t lib_base, lib_end;

static void on_sample(int sig, siginfo_t *si, void *uc) {
    (void)sig; (void)si;
    uintptr_t pc = (uintptr_t)((ucontext_t *)uc)->uc_mcontext.pc;
    unsigned i = atomic_fetch_add_explicit(&ring_head, 1, memory_order_relaxed);
    ring_pc[i & (RING - 1)] = pc;
}

typedef struct { int tid; timer_t timer; unsigned long long last; char name[20]; int alive; } Tracked;
static Tracked tracked[128];
static int tracked_count;

static unsigned long long thread_ticks(int tid, char *name) {
    char path[64], buf[512];
    snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
    char *open = strchr(buf, '('), *close = strrchr(buf, ')');
    if (!open || !close) return 0;
    if (name) { size_t len = (size_t)(close - open - 1); if (len > 19) len = 19; memcpy(name, open + 1, len); name[len] = 0; }
    unsigned long long ut = 0, st = 0;
    /* fields after ')': state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime */
    sscanf(close + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &ut, &st);
    return ut + st;
}

static void track_new_threads(void) {
    for (int i = 0; i < tracked_count; ++i) tracked[i].alive = 0;
    DIR *d = opendir("/proc/self/task");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        int tid = atoi(e->d_name);
        if (tid <= 0) continue;
        int found = -1;
        for (int i = 0; i < tracked_count; ++i) if (tracked[i].tid == tid) { found = i; break; }
        if (found >= 0) { tracked[found].alive = 1; continue; }
        if (tracked_count >= 128) continue;
        Tracked *t = &tracked[tracked_count];
        memset(t, 0, sizeof *t);
        t->tid = tid; t->alive = 1;
        t->last = thread_ticks(tid, t->name);
        struct sigevent sev; memset(&sev, 0, sizeof sev);
        sev.sigev_notify = SIGEV_THREAD_ID; sev.sigev_signo = SIGPROF; sev._sigev_un._tid = tid;
        clockid_t clock = (clockid_t)(((~(unsigned)tid) << 3) | 6);   /* per-thread CPU (sched) clock */
        if (timer_create(clock, &sev, &t->timer) == 0) {
            struct itimerspec its = {{0, 1000000}, {0, 1000000}};    /* every 1 ms of that thread's CPU time */
            timer_settime(t->timer, 0, &its, NULL);
        }
        ++tracked_count;
    }
    closedir(d);
}

typedef struct { uintptr_t off; unsigned count; } Hot;
static int hot_cmp(const void *a, const void *b) { return (int)((const Hot *)b)->count - (int)((const Hot *)a)->count; }

static void *sampler(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "catherine-prof");
    static Hot table[8192];
    unsigned consumed = 0, period = 0;
    for (;;) {
        sleep(1);
        track_new_threads();
        if (++period % 10) continue;
        unsigned head = atomic_load(&ring_head), total = head - consumed, kept = 0, other = 0, used = 0;
        if (total > RING) { consumed = head - RING; total = RING; }
        memset(table, 0, sizeof table);
        for (unsigned i = consumed; i != head; ++i) {
            uintptr_t pc = ring_pc[i & (RING - 1)];
            if (pc < lib_base || pc >= lib_end) { ++other; continue; }
            uintptr_t off = (pc - lib_base) & ~(uintptr_t)15;
            unsigned h = (unsigned)((off >> 4) * 2654435761u) & 8191;
            for (unsigned probe = 0; probe < 8192; ++probe, h = (h + 1) & 8191) {
                if (!table[h].count) { table[h].off = off; table[h].count = 1; ++used; break; }
                if (table[h].off == off) { ++table[h].count; break; }
            }
            ++kept;
        }
        consumed = head;
        qsort(table, 8192, sizeof table[0], hot_cmp);
        fprintf(stderr, "prof: %u samples in 10 s (%u in libmain, %u elsewhere)\n", total, kept, other);
        for (int i = 0; i < 120 && table[i].count; ++i) fprintf(stderr, "prof-hot %#lx %u\n", (unsigned long)table[i].off, table[i].count);
        for (int i = 0; i < tracked_count; ++i) {
            if (!tracked[i].alive) continue;
            unsigned long long now = thread_ticks(tracked[i].tid, NULL), delta = now - tracked[i].last;
            tracked[i].last = now;
            if (delta >= 50) fprintf(stderr, "prof-thread %d %s %.0f%%\n", tracked[i].tid, tracked[i].name, delta * 100.0 / (10.0 * sysconf(_SC_CLK_TCK)));
        }
    }
    return NULL;
}

void catherine_android_profiler_start(void) {
    Dl_info info;
    if (!dladdr((void *)catherine_android_profiler_start, &info)) return;
    lib_base = (uintptr_t)info.dli_fbase;
    lib_end = lib_base + (256u << 20);
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_sample; sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK; sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, NULL);
    pthread_t t; pthread_create(&t, NULL, sampler, NULL); pthread_detach(t);
}
