#include <limits.h>
#include <linux/futex.h>
#include <poll.h>
#include <sched.h>
#include <sys/syscall.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/prctl.h>
#include <ucontext.h>
#include "heap_watch_linux.inc"
#include "guest-timing/include/catherine_guest_window.h"

#if defined(__ANDROID__)
// See catherine_guest_window.h. 0 unless the guest window had to move (or CATHERINE_FORCE_RELOCATE=1).
uint64_t catherine_guest_window_delta __attribute__((visibility("hidden")));
static uintptr_t guest_window_host;  // host address of the moved window (0: not moved)
// Guest address -> host address, and back for addresses inside the moved window.
static inline void *guest_to_host(const void *address) { return CATHERINE_GPTR((uintptr_t)address); }
static inline void *host_to_guest(void *address) {
    const uintptr_t a = (uintptr_t)address;
    if (guest_window_host && a - guest_window_host < CATHERINE_GW_SIZE) return (void *)(a - catherine_guest_window_delta);
    return address;
}
#else
static inline void *guest_to_host(const void *address) { return (void *)address; }
static inline void *host_to_guest(void *address) { return address; }
#endif

// The guest runtime owns the fixed mappings below the 39-bit address limit.
// Keep the read lock through the copy so decommit and protection changes
// cannot invalidate a previously checked page.
#define GUEST_ADDRESS_LIMIT (UINT64_C(1) << 39)
#define GUEST_PAGE_SIZE UINT64_C(4096)
static pthread_rwlock_t guest_mapping_lock = PTHREAD_RWLOCK_INITIALIZER;
static uint64_t readable_guest_pages[GUEST_ADDRESS_LIMIT / GUEST_PAGE_SIZE / 64];

static int mapped_guest_range(const void *address, size_t size) {
    const uintptr_t start = (uintptr_t)address;
    return size && start >= 0x8000000 && start < GUEST_ADDRESS_LIMIT &&
           size <= GUEST_ADDRESS_LIMIT - start;
}

static void mark_readable_guest(const void *address, size_t size, int readable) {
    if (!mapped_guest_range(address, size)) return;
    const uint64_t first = (uintptr_t)address / GUEST_PAGE_SIZE;
    const uint64_t last = ((uintptr_t)address + size - 1) / GUEST_PAGE_SIZE;
    for (uint64_t word = first / 64; word <= last / 64; ++word) {
        const uint64_t low = word == first / 64 ? UINT64_MAX << (first % 64) : UINT64_MAX;
        const uint64_t high = word == last / 64 ? UINT64_MAX >> (63 - last % 64) : UINT64_MAX;
        const uint64_t mask = low & high;
        if (readable) readable_guest_pages[word] |= mask;
        else readable_guest_pages[word] &= ~mask;
    }
}

int catherine_read_mapped_guest(const void *address, void *out, size_t size) {
    if (!mapped_guest_range(address, size)) return 0;
    const uint64_t first = (uintptr_t)address / GUEST_PAGE_SIZE;
    const uint64_t last = ((uintptr_t)address + size - 1) / GUEST_PAGE_SIZE;
    pthread_rwlock_rdlock(&guest_mapping_lock);
    for (uint64_t page = first; page <= last; ++page) {
        if (!(readable_guest_pages[page / 64] & (UINT64_C(1) << (page % 64)))) {
            pthread_rwlock_unlock(&guest_mapping_lock);
            return 0;
        }
    }
    memmove(out, guest_to_host(address), size);
    pthread_rwlock_unlock(&guest_mapping_lock);
    return 1;
}

static int native_protection(DWORD protection) {
    switch (protection) {
    case PAGE_NOACCESS: return PROT_NONE;
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE: return PROT_READ | PROT_WRITE;
    default: abort();
    }
}

size_t VirtualQuery(const void *address, MEMORY_BASIC_INFORMATION *info, size_t capacity) {
    if (capacity < sizeof(*info)) return 0;
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps) return 0;
    const void *guest_address = address;
    address = guest_to_host(address);
    uintptr_t ptr = (uintptr_t)address, previous = 0, first, last;
    char line[512], permissions[5];
    *info = (MEMORY_BASIC_INFORMATION){ .RegionSize = SIZE_MAX };
    while (fgets(line, sizeof(line), maps)) {
        if (sscanf(line, "%lx-%lx %4s", &first, &last, permissions) != 3) continue;
        if (ptr < first) {
            info->BaseAddress = (void *)previous;
            info->RegionSize = first - previous;
            break;
        }
        if (ptr < last) {
            info->BaseAddress = (void *)first;
            info->RegionSize = last - first;
            info->State = permissions[0] == '-' && permissions[1] == '-' && permissions[2] == '-'
                          ? MEM_RESERVE : MEM_COMMIT;
            info->Protect = permissions[2] == 'x' && permissions[1] == 'w' ? PAGE_EXECUTE_READWRITE :
                            permissions[1] == 'w' ? PAGE_READWRITE :
                            permissions[0] == 'r' ? PAGE_READONLY : PAGE_NOACCESS;
            break;
        }
        previous = last;
        info->BaseAddress = (void *)previous;
        info->RegionSize = SIZE_MAX - previous;
    }
    fclose(maps);
#if defined(__ANDROID__)
    // Report a moved window in guest addresses, clipped to the window.
    if (guest_window_host && (uintptr_t)address != (uintptr_t)guest_address) {
        uintptr_t base = (uintptr_t)info->BaseAddress, end = info->RegionSize == SIZE_MAX ? UINTPTR_MAX : base + info->RegionSize;
        if (base < guest_window_host) base = guest_window_host;
        if (end > guest_window_host + CATHERINE_GW_SIZE) end = guest_window_host + CATHERINE_GW_SIZE;
        info->BaseAddress = host_to_guest((void *)base);
        info->RegionSize = end - base;
    }
#endif
    return sizeof(*info);
}

#if defined(__ANDROID__)
// The guest's fixed ranges (code images at 0x7000000000, stack, TLS, heap) must be free when the game loads them.
// On some phones (Galaxy Z Fold7, 2026-12-02) the process's own mappings grow down into 0x70xxxxxxxx before the game
// starts, and loading main.image failed. Hold every fixed range with an inaccessible placeholder as soon as libmain.so
// loads; VirtualAlloc then maps over its own placeholder.
static const struct { uint64_t base, size; } guest_fixed_ranges[] = {
    // Exactly the regions the loader maps (generated/layout.h and host.c), so nothing else changes.
    {UINT64_C(0x7000000000), UINT64_C(0x3cce000)},   // main.image
    {UINT64_C(0x7003e00000), UINT64_C(0x944000)},    // subsdk0.image
    {UINT64_C(0x7004800000), UINT64_C(0x715000)},    // subsdk1.image
    {UINT64_C(0x7005000000), UINT64_C(0xcfb000)},    // sdk.image
    {UINT64_C(0x3000000000), UINT64_C(1) << 30},     // guest stack
    {UINT64_C(0x3100000000), UINT64_C(0x1000)},      // guest TLS
    {UINT64_C(0x1000000000), UINT64_C(4) << 30},     // guest heap (catherine_heap_watch.h)
};
static int guest_placeholder_held[sizeof guest_fixed_ranges / sizeof guest_fixed_ranges[0]];
// Every other free gap in the guest window band (0x7000000000, 1 GiB) is held too, so no host mapping (thread
// stacks, driver memory) lands there later. Host code hands some host pointers to guest code as addresses (e.g.
// descriptors on its own stack); with the window moved, an address in the band would be translated by mistake.
static struct { uint64_t base, size; } guest_band_guards[64];
static int guest_band_guard_count;

static void guard_guest_band(void) {
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps) return;
    uint64_t cursor = CATHERINE_GW_BASE;
    const uint64_t end = CATHERINE_GW_BASE + CATHERINE_GW_SIZE;
    char line[512];
    for (;;) {
        unsigned long long first = 0, last = 0;
        const int more = fgets(line, sizeof line, maps) != NULL;
        if (more && (sscanf(line, "%llx-%llx", &first, &last) != 2 || last <= cursor)) continue;
        const uint64_t gap_end = !more || first > end ? end : first;
        if (gap_end > cursor && guest_band_guard_count < (int)(sizeof guest_band_guards / sizeof guest_band_guards[0])) {
            void *got = mmap((void *)(uintptr_t)cursor, gap_end - cursor, PROT_NONE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
            if (got == (void *)(uintptr_t)cursor) {
                guest_band_guards[guest_band_guard_count].base = cursor;
                guest_band_guards[guest_band_guard_count++].size = gap_end - cursor;
            } else if (got != MAP_FAILED) munmap(got, gap_end - cursor);
        }
        if (!more || last >= end) break;
        if (last > cursor) cursor = last;
    }
    fclose(maps);
}

__attribute__((constructor)) static void hold_guest_fixed_ranges(void) {
    for (size_t i = 0; i < sizeof guest_fixed_ranges / sizeof guest_fixed_ranges[0]; ++i) {
        void *want = (void *)(uintptr_t)guest_fixed_ranges[i].base;
        void *got = mmap(want, guest_fixed_ranges[i].size, PROT_NONE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (got == want) guest_placeholder_held[i] = 1;
        else {
            if (got != MAP_FAILED) munmap(got, guest_fixed_ranges[i].size);
            fprintf(stderr, "Guest range %#llx (+%#llx) is already in use at startup\n",
                    (unsigned long long)guest_fixed_ranges[i].base, (unsigned long long)guest_fixed_ranges[i].size);
        }
    }
    guard_guest_band();
}

// Whether [address, address+size) lies in one of the placeholders above (MAP_FIXED may replace it).
static int guest_placeholder_covers(const void *address, size_t size) {
    const uint64_t start = (uintptr_t)address, end = start + size;
    if (guest_window_host && start >= guest_window_host && end <= guest_window_host + CATHERINE_GW_SIZE) return 1;
    for (size_t i = 0; i < sizeof guest_fixed_ranges / sizeof guest_fixed_ranges[0]; ++i)
        if (guest_placeholder_held[i] && start >= guest_fixed_ranges[i].base &&
            end <= guest_fixed_ranges[i].base + guest_fixed_ranges[i].size) return 1;
    for (int i = 0; i < guest_band_guard_count; ++i)
        if (!guest_window_host && start >= guest_band_guards[i].base &&
            end <= guest_band_guards[i].base + guest_band_guards[i].size) return 1;
    return 0;
}

// Decide where the guest window (code images and everything the game maps near them) lives. Called once, before
// the images load. When the four image placeholders are held and CATHERINE_FORCE_RELOCATE is not 1, nothing changes.
// Otherwise reserve a free 1 GiB host range anywhere, and translate guest 0x7000000000-0x703fffffff into it.
static void log_mappings_in(uint64_t base, uint64_t size);
int catherine_guest_window_relocated(void) { return guest_window_host != 0; }
static void select_guest_window(void) {
    const char *force_setting = getenv("CATHERINE_FORCE_RELOCATE");
    const int forced = force_setting && force_setting[0] == '1';
    int images_free = 1;
    for (size_t i = 0; i < 4; ++i) images_free &= guest_placeholder_held[i];
    if (images_free && !forced) {
        fprintf(stderr, "Guest window: game code at its usual address %#llx\n", CATHERINE_GW_BASE);
        return;
    }
    if (!images_free) {
        fprintf(stderr, "Guest window: the usual address %#llx is in use on this device:\n", CATHERINE_GW_BASE);
        log_mappings_in(CATHERINE_GW_BASE, CATHERINE_GW_SIZE);
    }
    // 2 MiB aligned, and never overlapping the band it stands in for.
    const size_t align = 2u << 20, span = CATHERINE_GW_SIZE + align;
    uintptr_t window = 0;
    for (int attempt = 0; attempt < 4 && !window; ++attempt) {
        void *hint = attempt == 0 ? NULL : (void *)(uintptr_t)(UINT64_C(0x5800000000) + (uint64_t)attempt * (UINT64_C(4) << 30));
        void *raw = mmap(hint, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (raw == MAP_FAILED) continue;
        const uintptr_t start = ((uintptr_t)raw + align - 1) & ~(uintptr_t)(align - 1);
        if (start > (uintptr_t)raw) munmap(raw, start - (uintptr_t)raw);
        const uintptr_t tail = (uintptr_t)raw + span - (start + CATHERINE_GW_SIZE);
        if (tail) munmap((void *)(start + CATHERINE_GW_SIZE), tail);
        if (start < CATHERINE_GW_BASE + CATHERINE_GW_SIZE && start + CATHERINE_GW_SIZE > CATHERINE_GW_BASE) {
            munmap((void *)start, CATHERINE_GW_SIZE);  // Overlaps the band itself: try elsewhere.
            continue;
        }
        window = start;
    }
    if (!window) {
        fprintf(stderr, "Guest window: no free 1 GiB range to move the game code to\n");
        return;  // The image load reports the failure as before.
    }
    // The placeholders and guards at the usual address stay, inaccessible: an access that missed translation
    // crashes at once, and the crash log names its address.
    for (size_t i = 0; i < 4; ++i) guest_placeholder_held[i] = 0;
    guest_window_host = window;
    __atomic_store_n(&catherine_guest_window_delta, (uint64_t)window - CATHERINE_GW_BASE, __ATOMIC_SEQ_CST);
    fprintf(stderr, "Guest window: moved game code from %#llx to %#llx%s\n", CATHERINE_GW_BASE,
            (unsigned long long)window, forced ? " (forced by CATHERINE_FORCE_RELOCATE)" : "");
}

// For a failed fixed load: which mappings sit in the range (catherine-log.txt).
static void log_mappings_in(uint64_t base, uint64_t size) {
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps) return;
    char line[512];
    while (fgets(line, sizeof line, maps)) {
        unsigned long long first = 0, last = 0;
        if (sscanf(line, "%llx-%llx", &first, &last) == 2 && first < base + size && last > base)
            fprintf(stderr, "  in use: %s", line);
    }
    fclose(maps);
}
#else
static int guest_placeholder_covers(const void *address, size_t size) { (void)address; (void)size; return 0; }
static void select_guest_window(void) {}
int catherine_guest_window_relocated(void) { return 0; }
static void log_mappings_in(uint64_t base, uint64_t size) { (void)base; (void)size; }
#endif

// The Virtual* functions take and return guest addresses; a moved guest window is translated here.
void *VirtualAlloc(void *guest_address, size_t size, DWORD flags, DWORD protection) {
    void *address = guest_to_host(guest_address);
    if (flags & MEM_RESERVE) {
        int map_flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
        if (address) map_flags |= guest_placeholder_covers(address, size) ? MAP_FIXED : MAP_FIXED_NOREPLACE;
        pthread_rwlock_wrlock(&guest_mapping_lock);
        void *result = mmap(address, size, native_protection(protection), map_flags, -1, 0);
        if (result != MAP_FAILED && address && result != address) {
            munmap(result, size);
            errno = EEXIST;
            result = MAP_FAILED;
        }
        if (result != MAP_FAILED && (flags & MEM_WRITE_WATCH) && !start_guest_write_watch(result, size)) {
            const int error = errno;
            munmap(result, size);
            errno = error;
            result = MAP_FAILED;
        }
        if (result != MAP_FAILED) result = host_to_guest(result);
        if (result != MAP_FAILED && (flags & MEM_COMMIT) && protection != PAGE_NOACCESS)
            mark_readable_guest(result, size, 1);
        pthread_rwlock_unlock(&guest_mapping_lock);
        return result != MAP_FAILED ? result : NULL;
    }
    pthread_rwlock_wrlock(&guest_mapping_lock);
    const int result = mprotect(address, size, native_protection(protection));
    mark_readable_guest(guest_address, size, !result && protection != PAGE_NOACCESS);
    pthread_rwlock_unlock(&guest_mapping_lock);
    return result == 0 ? guest_address : NULL;
}

BOOL VirtualFree(void *guest_address, size_t size, DWORD flags) {
    // Only one-page guest TLS slots are released; other regions are decommitted.
    if (flags != MEM_RELEASE && flags != MEM_DECOMMIT) return FALSE;
    void *address = guest_to_host(guest_address);
    pthread_rwlock_wrlock(&guest_mapping_lock);
    int result;
    if (flags == MEM_RELEASE) {
        size = GUEST_PAGE_SIZE;
        result = munmap(address, size);
    } else {
        result = mprotect(address, size, PROT_NONE);
        mark_readable_guest(guest_address, size, 0);
    }
    if (!result) {
        mark_readable_guest(guest_address, size, 0);
        if (flags == MEM_DECOMMIT) result = madvise(address, size, MADV_DONTNEED);
    }
    pthread_rwlock_unlock(&guest_mapping_lock);
    return result == 0;
}

BOOL VirtualProtect(void *address, size_t size, DWORD protection, DWORD *previous) {
    MEMORY_BASIC_INFORMATION info;
    pthread_rwlock_wrlock(&guest_mapping_lock);
    int result = -1;
    if (VirtualQuery(address, &info, sizeof(info))) {
        *previous = info.Protect;
        result = mprotect(guest_to_host(address), size, native_protection(protection));
        mark_readable_guest(address, size, !result && protection != PAGE_NOACCESS);
    }
    pthread_rwlock_unlock(&guest_mapping_lock);
    return result == 0;
}

struct CatherineHostHandle {
    int fd;
    int interrupted_fd;
    unsigned refs;
    pthread_mutex_t start_lock;
    pthread_cond_t start_signal;
    BOOL started;
    BOOL auto_reset;
    DWORD (*entry)(void *);
    void *argument;
};

static _Thread_local HANDLE running_thread;

static HANDLE new_handle(unsigned initial, int thread) {
    HANDLE handle = calloc(1, sizeof(*handle));
    if (!handle) return NULL;
    handle->fd = eventfd(initial, EFD_CLOEXEC | EFD_NONBLOCK);
    handle->interrupted_fd = thread ? eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK) : -1;
    if (handle->fd < 0 || (thread && handle->interrupted_fd < 0)) {
        int error = errno;
        if (handle->fd >= 0) close(handle->fd);
        if (handle->interrupted_fd >= 0) close(handle->interrupted_fd);
        free(handle);
        errno = error;
        return NULL;
    }
    handle->refs = 1;
    pthread_mutex_init(&handle->start_lock, NULL);
    pthread_cond_init(&handle->start_signal, NULL);
    return handle;
}

BOOL CloseHandle(HANDLE handle) {
    if (__atomic_sub_fetch(&handle->refs, 1, __ATOMIC_ACQ_REL)) return TRUE;
    close(handle->fd);
    if (handle->interrupted_fd >= 0) close(handle->interrupted_fd);
    pthread_mutex_destroy(&handle->start_lock);
    pthread_cond_destroy(&handle->start_signal);
    free(handle);
    return TRUE;
}

BOOL DuplicateHandle(HANDLE source, HANDLE handle, HANDLE target, HANDLE *copy,
                     DWORD access, BOOL inherit, DWORD flags) {
    (void)source; (void)target; (void)access; (void)inherit; (void)flags;
    if (!handle) return FALSE;
    __atomic_add_fetch(&handle->refs, 1, __ATOMIC_RELAXED);
    *copy = handle;
    return TRUE;
}

static BOOL notify(int fd) {
    int result;
    do result = eventfd_write(fd, 1); while (result < 0 && errno == EINTR);
    return result == 0 || errno == EAGAIN;
}

static BOOL clear_notification(int fd) {
    eventfd_t count;
    int result;
    do result = eventfd_read(fd, &count); while (result < 0 && errno == EINTR);
    return result == 0 || errno == EAGAIN;
}

HANDLE CreateEventA(void *attributes, BOOL manual_reset, BOOL initial, const char *name) {
    (void)attributes; (void)name;
    HANDLE event = new_handle(initial != 0, 0);
    if (event) event->auto_reset = !manual_reset;
    return event;
}
BOOL SetEvent(HANDLE event) { return event && notify(event->fd); }
BOOL ResetEvent(HANDLE event) { return event && clear_notification(event->fd); }

HANDLE GetCurrentThread(void) {
    if (!running_thread) running_thread = new_handle(0, 1);
    return running_thread;
}

static void finish_thread(void *argument) {
    HANDLE thread = argument;
    notify(thread->fd);
    CloseHandle(thread);
}

#if defined(__ANDROID__)
// Keep guest threads off the little cores: the scheduler often parks busy game threads there on big.LITTLE
// SoCs (Snapdragon 8 Gen 2: cpu0-2 Cortex-A510). Cores whose cpu_capacity is the lowest are excluded.
static void android_prefer_big_cores(void) {
    static unsigned long mask;
    static int ready = -1;
    if (ready < 0) {
        int capacity[16] = {0}, lowest = 1 << 30, highest = 0, count = 0;
        for (int cpu = 0; cpu < 16; ++cpu) {
            char path[96];
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpu_capacity", cpu);
            FILE *f = fopen(path, "r");
            if (!f) continue;
            if (fscanf(f, "%d", &capacity[cpu]) == 1 && capacity[cpu] > 0) {
                if (capacity[cpu] < lowest) lowest = capacity[cpu];
                if (capacity[cpu] > highest) highest = capacity[cpu];
                count = cpu + 1;
            }
            fclose(f);
        }
        mask = 0;
        for (int cpu = 0; cpu < count; ++cpu)
            if (capacity[cpu] > lowest) mask |= 1ul << cpu;
        ready = getenv("CATHERINE_NO_AFFINITY") == NULL && highest > lowest && __builtin_popcountl(mask) >= 3;
    }
    if (ready) syscall(__NR_sched_setaffinity, 0, sizeof mask, &mask);
}
#endif

static void *run_thread(void *argument) {
    HANDLE thread = argument;
    running_thread = thread;
#if defined(__ANDROID__)
    android_prefer_big_cores();
    // Android's default 50 us timer slack (more in some cgroups) stretches every guest timed wait; the game's audio
    // engine paces itself with them and fell ~6% short of 48 kHz (whole silent 1024-frame buffers, 2026-11-28).
    prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
#endif
    pthread_mutex_lock(&thread->start_lock);
    while (!thread->started) pthread_cond_wait(&thread->start_signal, &thread->start_lock);
    pthread_mutex_unlock(&thread->start_lock);
    pthread_cleanup_push(finish_thread, thread);
    thread->entry(thread->argument);
    pthread_cleanup_pop(1);
    return NULL;
}

HANDLE CreateThread(void *attributes, size_t stack, DWORD (*entry)(void *),
                    void *arg, DWORD flags, DWORD *id) {
    (void)attributes; (void)id;
    HANDLE handle = new_handle(0, 1);
    if (!handle) return NULL;
    handle->entry = entry;
    handle->argument = arg;
    handle->started = !(flags & CREATE_SUSPENDED);
    handle->refs = 2;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int error = stack ? pthread_attr_setstacksize(&attr, stack) : 0;
    pthread_t thread;
    if (!error) error = pthread_create(&thread, &attr, run_thread, handle);
    pthread_attr_destroy(&attr);
    if (!error) return handle;
    handle->refs = 1;
    CloseHandle(handle);
    errno = error;
    return NULL;
}

DWORD ResumeThread(HANDLE thread) {
    pthread_mutex_lock(&thread->start_lock);
    DWORD was_suspended = !thread->started;
    thread->started = TRUE;
    pthread_cond_signal(&thread->start_signal);
    pthread_mutex_unlock(&thread->start_lock);
    return was_suspended;
}
_Noreturn void ExitThread(DWORD result) { pthread_exit((void *)(uintptr_t)result); }

DWORD QueueUserAPC(void (*callback)(ULONG_PTR), HANDLE thread, ULONG_PTR argument) {
    // Guest wait cancellation carries the payload in cancelled_waits.
    (void)callback; (void)argument;
    return notify(thread->interrupted_fd);
}

DWORD WaitForMultipleObjectsEx(DWORD count, const HANDLE *handles, BOOL all, DWORD ms, BOOL alertable) {
    if (all || count > MAXIMUM_WAIT_OBJECTS) return WAIT_FAILED;
    struct pollfd fds[MAXIMUM_WAIT_OBJECTS + 1];
    for (DWORD i = 0; i < count; ++i) fds[i] = (struct pollfd){handles[i]->fd, POLLIN, 0};
    if (alertable) {
        HANDLE thread = GetCurrentThread();
        if (!thread) return WAIT_FAILED;
        fds[count] = (struct pollfd){thread->interrupted_fd, POLLIN, 0};
    }
    uint64_t deadline = GetTickCount64() + ms;
    for (;;) {
        uint64_t now = GetTickCount64();
        uint64_t remaining = now < deadline ? deadline - now : 0;
        int timeout = ms == INFINITE ? -1 : remaining > INT_MAX ? INT_MAX : (int)remaining;
        int ready = poll(fds, count + alertable, timeout);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) return WAIT_FAILED;
        if (!ready && timeout == INT_MAX && GetTickCount64() < deadline) continue;
        if (!ready) return WAIT_TIMEOUT;
        BOOL consumed_elsewhere = FALSE;
        for (DWORD i = 0; i < count; ++i) {
            if (!(fds[i].revents & POLLIN)) continue;
            if (!handles[i]->auto_reset) return WAIT_OBJECT_0 + i;
            eventfd_t value;
            int result;
            do result = eventfd_read(fds[i].fd, &value); while (result < 0 && errno == EINTR);
            if (result == 0) return WAIT_OBJECT_0 + i;
            if (errno != EAGAIN) return WAIT_FAILED;
            consumed_elsewhere = TRUE;
        }
        if (alertable && (fds[count].revents & POLLIN)) {
            clear_notification(fds[count].fd);
            return WAIT_IO_COMPLETION;
        }
        if (consumed_elsewhere) continue;
        return WAIT_FAILED;
    }
}

// Nanosecond-precision variant for guest timed waits (ns < 0: no timeout). WaitForMultipleObjectsEx's millisecond
// deadline rounds a guest's 5.33 ms wait up to 6-7 ms.
DWORD WaitForMultipleObjectsNs(DWORD count, const HANDLE *handles, int64_t ns, BOOL alertable) {
    if (count > MAXIMUM_WAIT_OBJECTS) return WAIT_FAILED;
    struct pollfd fds[MAXIMUM_WAIT_OBJECTS + 1];
    for (DWORD i = 0; i < count; ++i) fds[i] = (struct pollfd){handles[i]->fd, POLLIN, 0};
    if (alertable) {
        HANDLE thread = GetCurrentThread();
        if (!thread) return WAIT_FAILED;
        fds[count] = (struct pollfd){thread->interrupted_fd, POLLIN, 0};
    }
    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    const uint64_t begin = (uint64_t)start.tv_sec * 1000000000ull + (uint64_t)start.tv_nsec;
    for (;;) {
        struct timespec now_ts, wait_ts, *timeout = NULL;
        if (ns >= 0) {
            clock_gettime(CLOCK_MONOTONIC, &now_ts);
            const uint64_t now = (uint64_t)now_ts.tv_sec * 1000000000ull + (uint64_t)now_ts.tv_nsec;
            const uint64_t left = now - begin < (uint64_t)ns ? (uint64_t)ns - (now - begin) : 0;
            wait_ts.tv_sec = (time_t)(left / 1000000000ull);
            wait_ts.tv_nsec = (long)(left % 1000000000ull);
            timeout = &wait_ts;
        }
        int ready = ppoll(fds, count + alertable, timeout, NULL);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) return WAIT_FAILED;
        if (!ready) return WAIT_TIMEOUT;
        BOOL consumed_elsewhere = FALSE;
        for (DWORD i = 0; i < count; ++i) {
            if (!(fds[i].revents & POLLIN)) continue;
            if (!handles[i]->auto_reset) return WAIT_OBJECT_0 + i;
            eventfd_t value;
            int result;
            do result = eventfd_read(fds[i].fd, &value); while (result < 0 && errno == EINTR);
            if (result == 0) return WAIT_OBJECT_0 + i;
            if (errno != EAGAIN) return WAIT_FAILED;
            consumed_elsewhere = TRUE;
        }
        if (alertable && (fds[count].revents & POLLIN)) {
            clear_notification(fds[count].fd);
            return WAIT_IO_COMPLETION;
        }
        if (consumed_elsewhere) continue;
        return WAIT_FAILED;
    }
}

DWORD SleepEx(DWORD ms, BOOL alertable) {
    if (!ms && !alertable) { sched_yield(); return 0; }
    DWORD result = WaitForMultipleObjectsEx(0, NULL, FALSE, ms, alertable);
    return result == WAIT_TIMEOUT ? 0 : result;
}

struct HostFiber {
    ucontext_t context;
    void *stack;
    size_t stack_size;
    void (*entry)(void *);
    void *argument;
};
static _Thread_local struct HostFiber root_context;
static _Thread_local struct HostFiber *current_context;

void *ConvertThreadToFiber(void *argument) {
    (void)argument;
    current_context = &root_context;
    return current_context;
}

static void run_fiber(void) {
    current_context->entry(current_context->argument);
    abort();
}

void *CreateFiber(size_t stack, void (*entry)(void *), void *argument) {
    struct HostFiber *fiber = calloc(1, sizeof(*fiber));
    if (!fiber) return NULL;
    void *memory = mmap(NULL, stack + 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) { free(fiber); return NULL; }
    fiber->stack = memory;
    fiber->stack_size = stack + 4096;
    if (mprotect((char *)memory + 4096, stack, PROT_READ | PROT_WRITE) || getcontext(&fiber->context)) {
        DeleteFiber(fiber);
        return NULL;
    }
    fiber->context.uc_stack.ss_sp = (char *)memory + 4096;
    fiber->context.uc_stack.ss_size = stack;
    fiber->entry = entry;
    fiber->argument = argument;
    makecontext(&fiber->context, run_fiber, 0);
    return fiber;
}

void DeleteFiber(void *fiber_ptr) {
    struct HostFiber *fiber = fiber_ptr;
    munmap(fiber->stack, fiber->stack_size);
    free(fiber);
}

void SwitchToFiber(void *fiber_ptr) {
    struct HostFiber *next = fiber_ptr, *previous = current_context;
    current_context = next;
    if (swapcontext(&previous->context, &next->context)) abort();
}

int BCryptGenRandom(void *algorithm, PUCHAR out, DWORD size, DWORD flags) {
    (void)algorithm; (void)flags;
    while (size) {
        ssize_t got = getrandom(out, size, 0);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) return -1;
        out += got;
        size -= got;
    }
    return 0;
}

BOOL WaitOnAddress(volatile LONG *address, const LONG *value, size_t bytes, DWORD timeout) {
    if (bytes != sizeof(LONG) || timeout != INFINITE) { errno = ENOTSUP; return FALSE; }
    long result = syscall(SYS_futex, address, FUTEX_WAIT_PRIVATE, *value, NULL, NULL, 0);
    return result == 0 || errno == EAGAIN || errno == EINTR;
}

void WakeByAddressAll(void *address) {
    syscall(SYS_futex, address, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
}

#include <fcntl.h>
#include <sys/stat.h>

static DWORD file_attributes(mode_t mode) {
    return S_ISREG(mode) ? FILE_ATTRIBUTE_NORMAL :
           S_ISDIR(mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_REPARSE_POINT;
}
DWORD GetFileAttributesA(const char *path) {
    struct stat info;
    return lstat(path, &info) == 0 ? file_attributes(info.st_mode) : INVALID_FILE_ATTRIBUTES;
}
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *security,
                   DWORD disposition, DWORD flags, HANDLE template_file) {
    (void)share; (void)security; (void)flags; (void)template_file;
    int mode = access == GENERIC_READ ? O_RDONLY : access == GENERIC_WRITE ? O_WRONLY : O_RDWR;
    if (disposition == CREATE_NEW) mode |= O_CREAT | O_EXCL;
    int fd = open(path, mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) return INVALID_HANDLE_VALUE;
    HANDLE file = new_handle(0, 0);
    if (!file) { int error = errno; close(fd); errno = error; return INVALID_HANDLE_VALUE; }
    close(file->fd);
    file->fd = fd;
    return file;
}
BOOL DeleteFileA(const char *path) { return unlink(path) == 0; }
BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *info) {
    struct stat status;
    if (fstat(file->fd, &status)) return FALSE;
    info->dwFileAttributes = file_attributes(status.st_mode);
    info->nNumberOfLinks = status.st_nlink;
    return TRUE;
}
BOOL GetFileSizeEx(HANDLE file, LARGE_INTEGER *size) {
    struct stat status;
    if (fstat(file->fd, &status)) return FALSE;
    size->QuadPart = status.st_size;
    return TRUE;
}
BOOL FlushFileBuffers(HANDLE file) { return fsync(file->fd) == 0; }
BOOL SetFilePointerEx(HANDLE file, LARGE_INTEGER offset, LARGE_INTEGER *position, DWORD origin) {
    off_t result = lseek(file->fd, offset.QuadPart, origin);
    if (result < 0) return FALSE;
    if (position) position->QuadPart = result;
    return TRUE;
}
BOOL SetEndOfFile(HANDLE file) {
    off_t position = lseek(file->fd, 0, SEEK_CUR);
    return position >= 0 && ftruncate(file->fd, position) == 0;
}
BOOL ReadFile(HANDLE file, void *buffer, DWORD size, DWORD *bytes, void *overlapped) {
    (void)overlapped;
    *bytes = 0;
    while (*bytes < size) {
        ssize_t count = read(file->fd, (char *)buffer + *bytes, size - *bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return FALSE;
        if (!count) break;
        *bytes += count;
    }
    return TRUE;
}
BOOL WriteFile(HANDLE file, const void *buffer, DWORD size, DWORD *bytes, void *overlapped) {
    (void)overlapped;
    *bytes = 0;
    while (*bytes < size) {
        ssize_t count = write(file->fd, (const char *)buffer + *bytes, size - *bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { if (!count) errno = EIO; return FALSE; }
        *bytes += count;
    }
    return TRUE;
}
