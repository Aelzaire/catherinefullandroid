/* Android test aid: mirror stderr/stdout into <data>/catherine-log.txt and record a backtrace on a fatal signal. */
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <unwind.h>
#include <android/log.h>

static int log_fd = -1;
static struct sigaction previous[32];

static void put(const char *s) { if (log_fd >= 0) (void)!write(log_fd, s, strlen(s)); }
static void put_hex(uintptr_t v) {
    char b[19] = "0x"; for (int i = 0; i < 16; ++i) b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15]; b[18] = 0; put(b);
}
static _Unwind_Reason_Code frame(struct _Unwind_Context *ctx, void *arg) {
    int *depth = arg; uintptr_t pc = _Unwind_GetIP(ctx);
    if (!pc || ++*depth > 64) return _URC_END_OF_STACK;
    Dl_info info; put("  #"); put_hex(pc);
    if (dladdr((void *)pc, &info) && info.dli_fname) {
        put(" "); put(info.dli_fname); put(" +"); put_hex(pc - (uintptr_t)info.dli_fbase);
        if (info.dli_sname) { put(" "); put(info.dli_sname); }
    }
    put("\n"); return _URC_NO_REASON;
}
static void fatal(int sig, siginfo_t *si, void *uc) {
    put("\n*** fatal signal "); put_hex((uintptr_t)sig); put(" fault address "); put_hex((uintptr_t)si->si_addr); put("\n");
    int depth = 0; _Unwind_Backtrace(frame, &depth);
    if (log_fd >= 0) fsync(log_fd);
    sigaction(sig, &previous[sig], NULL);
    if (previous[sig].sa_flags & SA_SIGINFO) { if (previous[sig].sa_sigaction) previous[sig].sa_sigaction(sig, si, uc); }
    else if (previous[sig].sa_handler != SIG_DFL && previous[sig].sa_handler != SIG_IGN) previous[sig].sa_handler(sig);
    raise(sig);
}
void catherine_android_log_init(const char *dir) {
    char path[4096];
    { /* keep the previous run's log (its crash report, if it crashed) as catherine-log-previous.txt */
        char previous_path[4096];
        snprintf(path, sizeof path, "%s/catherine-log.txt", dir);
        snprintf(previous_path, sizeof previous_path, "%s/catherine-log-previous.txt", dir);
        rename(path, previous_path);
    }
    snprintf(path, sizeof path, "%s/catherine-log.txt", dir);
    log_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);  /* Java appends too */
    if (log_fd < 0) return;
    dup2(log_fd, 2); dup2(log_fd, 1);
    setvbuf(stdout, NULL, _IOLBF, 0); setvbuf(stderr, NULL, _IONBF, 0);
    __android_log_print(ANDROID_LOG_INFO, "Catherine", "logging to %s", path);
    /* Why Android ended the previous run (written by the launcher, LauncherActivity.recordLastExit). */
    snprintf(path, sizeof path, "%s/catherine-last-exit.txt", dir);
    {
        int in = open(path, O_RDONLY | O_CLOEXEC);
        if (in >= 0) {
            char buf[8192]; ssize_t n;
            while ((n = read(in, buf, sizeof buf)) > 0) (void)!write(log_fd, buf, (size_t)n);
            close(in); unlink(path);
        }
    }
    { /* memory at start: what the phone has free before the game loads anything */
        long total = -1, available = -1; char line[128];
        FILE *f = fopen("/proc/meminfo", "r");
        if (f) {
            while (fgets(line, sizeof line, f)) { sscanf(line, "MemTotal: %ld", &total); sscanf(line, "MemAvailable: %ld", &available); }
            fclose(f);
            fprintf(stderr, "Memory at start: phone has %ld MB available of %ld MB\n", available / 1024, total / 1024);
        }
    }
    const int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; ++i) {
        struct sigaction sa; memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = fatal; sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&sa.sa_mask);
        sigaction(sigs[i], &sa, &previous[sigs[i]]);
    }
}
