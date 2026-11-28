#pragma once
#if defined(__aarch64__)
#include "x86_on_arm.h"
#else
#include_next <ia32intrin.h>
#endif
