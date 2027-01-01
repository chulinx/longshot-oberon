/* (2026-12-31, VRR2) A variable refresh, as far as it can be worked out without the console: what the answers of the two calls come to, which link the
   waits for a vblank show, when a flip may start a scan-out by itself, and whether the screen follows at all. The calls are made in present_ps5.c;
   _tools/tests/present_ps5_test.c runs both against screens made up for it.
   After punktfunk's client-ps5 (crates/pf-ps5-sys, MIT or Apache 2.0: the two calls, their "already", the wait between two scan-outs) and
   ProsperoLight by BlackBearRevived (GPL 3.0: the flip at the next line); that an idle variable link refreshes at its floor of 48 Hz, and is
   not to be taken for one of 60, is bizkut's (PS5_Mesa pull request 5, MIT) */
#pragma once
#include <stdint.h>

#define VRR_ALREADY ((int32_t)0x8029001cu)   /* (the output is in the state asked for, or says so) */

/* param.json's attribute3: 0x40000 asks for a variable refresh. With 0x80000 or 0x100000 beside it the console logs an unknown vrr parameter and keeps the
   output fixed */
static inline int vrr_title_asks(uint32_t attribute3) { return (attribute3 & 0x1c0000u) == 0x40000u; }

/* The loader's answer for calls the console's software has not got (before 5.02) is 0, or one address for both */
static inline int vrr_calls_there(uintptr_t unpeg, uintptr_t peg) { return unpeg && peg && unpeg != peg; }

/* ---- the link ---- */
enum vrr_link {
    VRR_LINK_60,      /* no more than 60 refreshes a second */
    VRR_LINK_120,     /* 119.88, evenly */
    VRR_LINK_WAITS,   /* a refresh each 20.8 ms: a variable link nobody flips on, at its floor */
};
/* From the times (us) between some waits for a vblank, at most 8. The one in the middle counts: a thread woken late makes one long and the next short */
static inline enum vrr_link vrr_link_of(const uint32_t *us, int n) {
    uint32_t in_order[8];
    if (n < 1 || n > 8) return VRR_LINK_60;
    for (int i = 0; i < n; i++) {
        int at = i;
        for (; at > 0 && in_order[at - 1] > us[i]; at--) in_order[at] = in_order[at - 1];
        in_order[at] = us[i];
    }
    const uint32_t middle = in_order[n / 2];
    return middle > 4000 && middle < 12500 ? VRR_LINK_120 : middle > 18800 && middle < 23500 ? VRR_LINK_WAITS : VRR_LINK_60;
}

/* ---- the two calls ---- */
typedef int (*vrr_unpeg_fn)(int32_t handle);
typedef int (*vrr_peg_fn)(int32_t handle, uint64_t, uint64_t);
/* The output held at its rate again. A peg is refused of an output nobody has let go, so it is let go first */
static inline int32_t vrr_hold(int32_t handle, vrr_unpeg_fn unpeg, vrr_peg_fn peg) {
    unpeg(handle);
    return peg(handle, 0, 0);
}
/* The output let go: from here on flips set its refresh. 0, or the answer that refused it, and then it is held as before. "Already" may come from an output that is
   held all the same: a peg clears that, and it is asked once more. Where the peg says "already" as well, the console has let it go itself */
static inline int32_t vrr_let_go(int32_t handle, vrr_unpeg_fn unpeg, vrr_peg_fn peg) {
    int32_t answer = unpeg(handle);
    if (answer == VRR_ALREADY) {
        const int32_t held = peg(handle, 0, 0);
        if (held == VRR_ALREADY) return 0;
        if (held == 0) answer = unpeg(handle);
    }
    if (answer != 0) peg(handle, 0, 0);
    return answer;
}

/* ---- the flips of an output let go ---- */
/* A scan-out takes 8.34 ms, and a flip at the next line within it tears: those wait for its end (a flip at the next vblank). After it the screen waits for a flip, and
   one at the next line starts the next scan-out at once; one at the next vblank would wait for the refresh the screen makes by itself 20.83 ms
   after the last. Shortly before that one it is left to come */
#define VRR_SCAN_US  8400u
#define VRR_FLOOR_US 19500u
#define VRR_DRY 48u   /* (so many flips in a row for which a screen that follows would have waited, and this one did not: it keeps its own rate) */

struct vrr_watch {
    uint64_t began;      /* when a flip of ours last began a scan-out (us; the vblank's own record does not have those) */
    uint64_t last;       /* the last flip */
    uint32_t dry;
    uint32_t followed;   /* flips the screen waited for, since it was let go */
    uint32_t flips, at_once, at_floor;   /* since they were last asked for */
};
/* Whether the flip made now goes out at the next line. vblank: when the last one was (us) */
static inline int vrr_flip_now(struct vrr_watch *w, uint64_t now, uint64_t vblank) {
    const uint64_t began = vblank > w->began ? vblank : w->began;
    const uint64_t since = began && now > began ? now - began : 0, apart = w->last && now > w->last ? now - w->last : 0;
    const int waits = since >= VRR_SCAN_US && since <= VRR_FLOOR_US;
    w->last = now;
    w->flips++;
    if (waits) w->at_once++, w->followed++, w->dry = 0;
    else if (since > VRR_FLOOR_US) w->at_floor++;
    /* (a frame 10 to 18 ms after the one before finds the screen waiting, or at most the end of its scan-out. One that has begun another by then went by its own rate) */
    if (!waits && apart >= 10000 && apart <= 18000) w->dry++;
    return waits;
}
static inline int vrr_keeps_its_rate(const struct vrr_watch *w) { return w->dry >= VRR_DRY; }
