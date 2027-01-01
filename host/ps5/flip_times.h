/* (2026-12-31, FLIP1) How long each picture was on the screen, worked out from what the console says of its flips: how many it has made, and when the last one was.
   Looked at before each flip of ours, so no thread is needed for it: as a rule one more has been made since the look before. The fps counters say how many pictures were handed
   over; this says how evenly they were shown, which is what made frames are for. present_ps5.c; _tools/tests/present_ps5_test.c */
#pragma once
#include <stdint.h>

#define FLIP_TIMES_PAUSE_US 250000u   /* (longer than this: a load or a stop, no uneven picture) */

struct flip_times {
    uint64_t count, at;      /* the last look's: flips made, and when the last one was (us) */
    uint32_t pictures;
    uint32_t held[4];        /* for one refresh, for two, for three, for more (none counted where flips set the refresh) */
    uint32_t longest;        /* us */
    uint32_t before;         /* the picture before's, us (0: not known) */
    uint32_t pairs;
    uint64_t all_us, apart_us;   /* their times, and how much each differed from the one before it, added up */
};

/* refresh: us, 0 where the refresh follows the flips, or a flip does not wait for one */
static inline void flip_times_look(struct flip_times *t, uint64_t count, uint64_t at, uint32_t refresh) {
    const uint64_t was_count = t->count, was_at = t->at;
    if (count == was_count) return;
    t->count = count, t->at = at;
    if (!was_at || at <= was_at || count < was_count || at - was_at > FLIP_TIMES_PAUSE_US) {
        t->before = 0;
        return;
    }
    const uint32_t n = (uint32_t)(count - was_count), us = (uint32_t)(at - was_at);
    t->pictures += n, t->all_us += us;
    uint32_t longest = us;
    if (refresh) {   /* (several since the last look: each had a refresh at least, so what is over tells how long the others had) */
        uint32_t over = (us + refresh / 2) / refresh;
        over = over > n ? over - n : 0;
        longest = (over + 1) * refresh;
        if (n == 1) t->held[over > 3 ? 3 : over]++;
        else if (over <= n) t->held[1] += over, t->held[0] += n - over, longest = (over ? 2 : 1) * refresh;
        else t->held[over > 3 ? 3 : over]++, t->held[0] += n - 1;
    } else if (n > 1) {
        longest = us / n;
    }
    if (longest > t->longest) t->longest = longest;
    if (n == 1 && t->before) t->pairs++, t->apart_us += us > t->before ? us - t->before : t->before - us;
    t->before = n == 1 ? us : 0;
}
/* What was counted is said: from nothing again, the last look kept */
static inline void flip_times_said(struct flip_times *t) {
    *t = (struct flip_times){.count = t->count, .at = t->at, .before = t->before};
}
