#pragma once
#include_next <ucontext.h>
#if defined(__ANDROID__)
/* bionic lacks the ucontext functions; libucontext provides them. */
#ifdef __cplusplus
extern "C" {
#endif
int getcontext(ucontext_t *);
int setcontext(const ucontext_t *);
void makecontext(ucontext_t *, void (*)(), int, ...);
int swapcontext(ucontext_t *, const ucontext_t *);
#ifdef __cplusplus
}
#endif
#endif
