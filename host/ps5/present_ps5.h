/* (2026-12-31, VRR2, FG120F) What the renderer (gpu/vk/) asks of the console's output, past what its Vulkan driver does: present_ps5.c */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum hos_vrr_state {
    HOS_VRR_NONE,      /* no output of 119.88 Hz, or the console's software or the title does not have it: nothing is touched */
    HOS_VRR_HELD,      /* could be had, not asked for */
    HOS_VRR_WAITS,     /* asked for, from the next picture on */
    HOS_VRR_FOLLOWS,   /* flips set the screen's refresh */
    HOS_VRR_KEEPS,     /* asked for, and the screen keeps its own rate (off in the console's settings or on the screen, or the system's menu is open) */
    HOS_VRR_REFUSED,   /* asked for, and refused */
};
struct hos_vrr {
    int state;                          /* enum hos_vrr_state */
    uint32_t flips, at_once, at_floor;  /* since the last look: flips, those the screen waited for, those left to its refresh at the floor */
};
void hos_ps5_vrr_want(int on);
void hos_ps5_vrr_look(struct hos_vrr *out);

/* Frame generation's 120 a second on an output of 60 refreshes: a flip then goes out at the next line */
void hos_ps5_fg120_push(int on);

#ifdef __cplusplus
}
#endif
