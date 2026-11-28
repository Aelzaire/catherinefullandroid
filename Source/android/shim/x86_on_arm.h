/* Android/AArch64 shim: map the x86 intrinsics used by the PC port onto NEON/ACLE. */
#pragma once
#if defined(__aarch64__)
#include "sse2neon.h"
#include <arm_acle.h>
#include <stdint.h>
/* x86 MXCSR defaults to all exceptions masked (0x1f80); report that so mask checks behave. */
static inline unsigned __catherine_getcsr(void) { return _mm_getcsr() | 0x1f80u; }
#define _mm_getcsr() __catherine_getcsr()
static inline unsigned __catherine_stmxcsr(void) { return _mm_getcsr(); }
static inline void __catherine_ldmxcsr(unsigned v) { _mm_setcsr(v); }
#define __builtin_ia32_stmxcsr() __catherine_stmxcsr()
#define __builtin_ia32_ldmxcsr(v) __catherine_ldmxcsr(v)
#define __builtin_ia32_crc32qi(c, v) __crc32cb((c), (v))
#define __builtin_ia32_crc32hi(c, v) __crc32ch((c), (v))
#define __builtin_ia32_crc32si(c, v) __crc32cw((c), (v))
#define __builtin_ia32_crc32di(c, v) __crc32cd((uint32_t)(c), (v))
#ifndef __rdtsc
static inline uint64_t __catherine_rdtsc(void) { uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v; }
#define __rdtsc() __catherine_rdtsc()
#endif
static inline void __cpuid(int info[4], int leaf) { (void)leaf; info[0] = info[1] = info[2] = info[3] = 0; }
#else
#include_next <immintrin.h>
#endif
