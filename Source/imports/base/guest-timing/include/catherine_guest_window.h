#pragma once
#include <stdint.h>
#ifndef CATHERINE_GUEST_WINDOW_DEFINED
#define CATHERINE_GUEST_WINDOW_DEFINED
// Guest window (Android): the game's code images live at guest 0x7000000000. When that range is taken on a device
// (Samsung's Scudo reserve on the Galaxy Z Fold7), platform/guest_host_linux.inc maps the window elsewhere and sets
// the delta; every guest access translates through CATHERINE_GX. Delta 0 (the range was free): unchanged addresses.
#if defined(__ANDROID__)
#ifdef __cplusplus
extern "C" {
#endif
extern uint64_t catherine_guest_window_delta __attribute__((visibility("hidden")));
#ifdef __cplusplus
}
#endif
#define CATHERINE_GW_BASE 0x7000000000ull
#define CATHERINE_GW_SIZE 0x40000000ull
static inline __attribute__((always_inline)) uint64_t catherine_gx(uint64_t a) {
    return a + ((a - CATHERINE_GW_BASE) < CATHERINE_GW_SIZE ? catherine_guest_window_delta : 0);
}
#define CATHERINE_GX(a) catherine_gx((uint64_t)(a))
#define CATHERINE_GPTR(a) ((void *)(uintptr_t)catherine_gx((uint64_t)(a)))
#else
#define CATHERINE_GX(a) ((uint64_t)(a))
#define CATHERINE_GPTR(a) ((void *)(uintptr_t)(a))
#endif
#endif
