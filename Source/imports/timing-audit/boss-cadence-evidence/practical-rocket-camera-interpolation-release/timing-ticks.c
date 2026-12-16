#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern int catherine_high_refresh_active(void);

static _Thread_local double elapsed_in_tick;
static _Thread_local uint32_t announcement_frame_epoch;
static _Atomic uint64_t announcement_frame_clock;
static _Atomic unsigned game_tick = 1;
static _Atomic uint64_t visual_clock;
static uint32_t visual_tick;
static _Atomic uint32_t puzzle_visual_tick;
static _Atomic unsigned puzzle_visual_active;

uint64_t catherine_announcement_frame_clock(void) {
 return atomic_load_explicit(&announcement_frame_clock,memory_order_acquire);
}

void catherine_timing_publish(uint32_t delta_bits) {
    uint32_t epoch=++announcement_frame_epoch;if(!epoch)epoch=++announcement_frame_epoch;
    atomic_store_explicit(&announcement_frame_clock,((uint64_t)epoch<<32)|delta_bits,memory_order_release);
    float delta;
    memcpy(&delta, &delta_bits, sizeof delta);
    unsigned tick = 1;
    // A short high-refresh frame contributes its measured time, even below one millisecond.
    if (!catherine_high_refresh_active() || !isfinite(delta) || delta < 0.0f || delta > 0.100f) {
        elapsed_in_tick = 0;
    } else {
        const double period = 1.0 / 30.0;
        elapsed_in_tick += delta;
        tick = elapsed_in_tick + 1e-8 >= period;
        if (tick) {
            elapsed_in_tick -= period;
            if (elapsed_in_tick >= period || elapsed_in_tick < 0) elapsed_in_tick = 0;
        }
    }
    atomic_store_explicit(&game_tick, tick, memory_order_release);
    visual_tick += tick;
    float fraction=(float)(elapsed_in_tick*30.0);uint32_t fraction_bits;memcpy(&fraction_bits,&fraction,4);
    const unsigned interpolate=catherine_high_refresh_active()&&isfinite(delta)&&delta>0.f&&delta<0.031f;
    atomic_store_explicit(&visual_clock,((uint64_t)visual_tick<<32)|fraction_bits|(interpolate?0x80000000u:0u),memory_order_release);
}

unsigned catherine_timing_tick(void) {
    return atomic_load_explicit(&game_tick, memory_order_acquire);
}

void catherine_publish_puzzle_visual_actor(void) {
 uint64_t clock=atomic_load_explicit(&visual_clock,memory_order_acquire);
 atomic_store_explicit(&puzzle_visual_tick,(uint32_t)(clock>>32),memory_order_relaxed);
 atomic_store_explicit(&puzzle_visual_active,1,memory_order_release);
}
#if defined(__ANDROID__)
#include <stdio.h>
#if defined(__ANDROID__)
#include "catherine_guest_window.h"
#elif !defined(CATHERINE_GPTR)
#define CATHERINE_GX(a) ((uint64_t)(a))
#define CATHERINE_GPTR(a) ((void *)(uintptr_t)(a))
#endif
/* Rapunzel (the Stray Sheep arcade game) runs its floors as script programs named rap_NN / nxra_NN, held by the
   current script VM (handle at 0x7000d01060, VM at handle+16; see supplemental_dev_levels.h). Its climber is not
   Vincent's puzzle rig: the 60 FPS renderer blended the climber's model transform between the game's 30 Hz ticks
   while its skeleton stayed on the newer tick, so a step up or down showed the body jump ahead, then back. During
   Rapunzel the characters and blocks keep the game's own 30 Hz poses (camera and menus stay at 60).
   CATHERINE_RAPUNZEL_SMOOTH=1 (catherine-env.txt) restores the blending, for comparison. */
static int catherine_rapunzel_active(void) {
 static int keep_smooth=-1;
 if(keep_smooth<0){const char* v=getenv("CATHERINE_RAPUNZEL_SMOOTH");keep_smooth=v&&v[0]=='1';}
 if(keep_smooth)return 0;
 uint64_t handle=0,vm=0;char name[6]={0};
 memcpy(&handle,(const void*)CATHERINE_GPTR(0x7000d01060ull),8);
 if(handle)memcpy(&vm,(const void*)CATHERINE_GPTR((handle+16)),8);
 if(vm)memcpy(name,(const void*)CATHERINE_GPTR(vm),5);
 const int active=vm&&(!memcmp(name,"rap_",4)||!memcmp(name,"nxra_",5));
 static int logged=-1;
 if(active!=logged){logged=active;fprintf(stderr,"Rapunzel floor %s: character interpolation %s\n",active?"detected":"left",active?"off":"on");}
 return active;
}
#else
static int catherine_rapunzel_active(void) { return 0; }
#endif

uint64_t catherine_animation_render_clock(void) {
 uint64_t clock=atomic_load_explicit(&visual_clock,memory_order_acquire);
 if(!atomic_load_explicit(&puzzle_visual_active,memory_order_acquire)||(uint32_t)((clock>>32)-atomic_load_explicit(&puzzle_visual_tick,memory_order_relaxed))>1)clock&=~0x80000000ull;
 if((clock&0x80000000ull)&&catherine_rapunzel_active())clock&=~0x80000000ull;
 return clock;
}

/* Camera presentation is not restricted to recent puzzle actor ownership. */
uint64_t catherine_camera_render_clock(void) {
 return atomic_load_explicit(&visual_clock,memory_order_acquire);
}
