/* (2027-01-01, QSR1) Sony's QSSR upscaler out of the player's own libScePsmlMfsr2b.prx, for its engine on the temporal chain (gpu/vk/vk_qssr.cpp). qssr.c says how it works */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { HOS_QSSR_IDLE, HOS_QSSR_LOADING, HOS_QSSR_READY, HOS_QSSR_NO_FILE, HOS_QSSR_BAD_FILE, HOS_QSSR_REFUSED };
int hos_qssr_state(void);
/* Loads and starts the library, on a thread of its own: once (after HOS_QSSR_NO_FILE it may be asked again) */
void hos_qssr_load(void);

/* What it makes for an output and the size it works at inside: both multiples of 8, the inside no larger than the output. The picture drawn may be any size up to the inside one, down to a
   fifth of the output. hos_qssr_need: the bytes of memory for it, 0: not at these sizes. memory: where the CPU and the GPU reach it, at one address, until hos_qssr_drop: that is for
   when the GPU has run all its frames */
typedef struct HosQssr HosQssr;
uint64_t hos_qssr_need(uint32_t out_w, uint32_t out_h, uint32_t in_w, uint32_t in_h);
HosQssr *hos_qssr_make(uint32_t out_w, uint32_t out_h, uint32_t in_w, uint32_t in_h, void *memory, uint64_t bytes);
void hos_qssr_drop(HosQssr *x);
/* where in that memory the driver's own updates may write (HOS_QSSR_UPDATE bytes that nobody reads) */
uint64_t hos_qssr_scratch(const HosQssr *x);

typedef struct {
    uint32_t out[16], color[16], motion[16], depth[16];   /* the GPU's own descriptions of the pictures (8 words are used, the driver may write 16) */
    uint32_t width, height;                               /* the part of them that is drawn */
    float jitter[2], motion_scale[2], near_z, far_z, exposure, sharpness;
    int reset, reversed, encoding;
} HosQssrFrame;
/* One frame's commands, kept until the driver hands over the command buffer with their place in it. Returns how many updates of HOS_QSSR_UPDATE bytes that place takes (at most
   HOS_QSSR_MOST), each filled by hos_qssr_mark; 0: the frame failed */
enum { HOS_QSSR_UPDATE = 1020, HOS_QSSR_MOST = 40 };
int hos_qssr_record(HosQssr *x, const HosQssrFrame *f);
void hos_qssr_mark(uint32_t update[HOS_QSSR_UPDATE / 4], int number);   /* (of the frame recorded last) */

typedef struct { uint32_t recorded, placed, missed, timed; double gpu_ms, gpu_worst, cpu_ms; } HosQssrCounts;
void hos_qssr_counts(HosQssrCounts *c);   /* (since the last call; the GPU's time: the mean and the longest) */
uint32_t hos_qssr_missed(void);           /* (since the start: frames whose commands the driver never handed over) */

/* (win32_ps5.c: before the driver's commands go to the console) */
void hos_ps5_qssr_before_submit(void *description);

#ifdef __cplusplus
}
#endif
