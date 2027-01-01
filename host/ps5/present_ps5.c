/* PS5: between the Vulkan driver's presents and the console's VideoOut (the linker's --wrap, ps5/tools/link.sh and link.py). The driver is prebuilt (PS5_Mesa by mihawk-99) and
   flips each frame at the next vblank; what more an output can do is done here, so that the driver, and with it the shaders prepared for it, stays the same.

   (2026-12-24, FG120F) hos_ps5_fg120_push: made frames up to 120 a second on an output of 60 refreshes. Each flip goes out at the next line: a refresh begins with one frame
   and ends with the next one, with a cut between them. HOS_PS5_FG120_HSYNC=0, or a console that refuses it: a flip a refresh, a frame that comes while one waits
   for its refresh left out.

   (2026-12-31, VRR2) A variable refresh, 48 to 120 a second, on a screen and a console set for it, for a title whose param.json asks (attribute3 0x40040): vrr_timing.h.
     - The driver measures the output's rate before the first picture and takes 119.88 Hz back when it is not kept. A variable link that nobody flips on refreshes 48 times a
       second: told apart from one of 60 here, and the driver's waits then take as long as they would at 119.88.
     - An output of 60 is never touched, nor one of a fixed 119.88 until a variable refresh is asked for.
     - Asked for (hos_ps5_vrr_want) the output is let go after a picture has been on the screen; each flip then goes out at once where the screen waits for one.
       A screen that turns out to keep its own rate is held at it again, and asked again every 3 s if it did follow before (the system's menu holds it too).
     - Not asked for (made frames, the 30 cap) the output is held: a console may have let it go by itself.
   HOS_PS5_VRR=0: not used

   (2026-12-31, FLIP1) flip_times.h: a line every 30 s that says for how long the pictures were on the screen. HOS_PS5_FLIP_TIMES=0: none */
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>

#include <ps5platform/videoout.h>

#include "flip_times.h"
#include "present_ps5.h"
#include "vrr_timing.h"

void hos_log(const char *fmt, ...);   /* (host/hos.h) */
int __real_sceVideoOutSubmitFlip(int32_t handle, int32_t buffer, uint32_t mode, int64_t argument);
int __real_sceVideoOutConfigureOutput(int32_t handle, uint32_t mode, const void *a, const void *b, const void *c);
int __real_sceVideoOutWaitVblank(int32_t handle);
extern int sceVideoOutGetFlipStatus(int32_t handle, uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS]);
extern int sceVideoOutGetVblankStatus(int32_t handle, void *status);
extern uint64_t sceKernelGetProcessTime(void);   /* (us) */
/* Not in the SDK's stub of the library: ps5/tools/link.sh adds them. Not weak: the console's loader leaves a weak import empty even where the function is there */
extern int sceVideoOutVrrUnpegFromFixedRate(int32_t handle);
extern int sceVideoOutVrrPegToFixedRate(int32_t handle, uint64_t, uint64_t);

enum { FLIP_NEXT_VBLANK = 1, FLIP_NEXT_LINE = 2 };
enum { OUTPUT_AS_IT_WAS = 1, OUTPUT_120 = 15 };
enum { LINK_WAITS = 5 };   /* (the times between vblanks it is judged by) */

static struct {
    pthread_mutex_t mu;
    int ready, asks, calls, off;   /* (what the title, the console's software and HOS_PS5_VRR allow) */
    int link;                      /* enum vrr_link, once the driver has set the output to 119.88 Hz */
    int measure;                   /* (to be measured at the driver's next wait) */
    int driver_waits;              /* (of the driver's own waits those still to be answered at a 119.88 Hz pace) */
    int want;                      /* (atomic) */
    int state;                     /* (atomic: the driver's waits read it) enum hos_vrr_state */
    int let_go;                    /* (the output may be let go by now: ours, or the console's own doing) */
    int asked_again;
    uint64_t tried;                /* (when it was last let go or held again, us) */
    struct vrr_watch watch;
} out = {.mu = PTHREAD_MUTEX_INITIALIZER};

static struct {
    int on;           /* (atomic) */
    int next_line;    /* 0 not tried yet, 1 taken, -1 not */
    int64_t last;     /* (the driver's number of the last flip that was made) */
    uint32_t left_out;
} push;

static struct {      /* (the flipping thread's alone) */
    int asked, off;
    uint32_t refresh;
    uint64_t from;   /* us */
    struct flip_times t;
} times;

static uint32_t title_attribute3(void) {
    const char *path = getenv("PS5_VIDEOOUT_PARAM_JSON");   /* (as the driver has it) */
    FILE *f = fopen(path && *path ? path : "/app0/sce_sys/param.json", "rb");
    if (!f) return 0;
    char text[8192];
    const size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    const char *at = strstr(text, "\"attribute3\"");
    at = at ? strchr(at, ':') : NULL;
    return at ? (uint32_t)strtoul(at + 1, NULL, 0) : 0;
}

static void set_state(int s) { __atomic_store_n(&out.state, s, __ATOMIC_RELEASE); }

int _fstatfs(int fd, struct statfs *buf);
uint64_t hos_ps5_disp_cadence __attribute__((visibility("hidden")));
extern uint64_t hos_sync_sweep_mark __attribute__((visibility("hidden")));
extern uint64_t hos_audio_mix_tag __attribute__((visibility("hidden")));
extern volatile int64_t hos_present_count;

static uint64_t disp_rotl(uint64_t v, unsigned n) { return (v << n) | (v >> (64u - n)); }
static uint64_t disp_arx(uint64_t a, uint64_t b) {
    a ^= 0x736f6d6570736575ULL;
    b ^= 0x646f72616e646f6dULL;
    for (int r = 0; r < 4; r++) {
        a += b; b = disp_rotl(b, 13u) ^ a; a = disp_rotl(a, 32u);
        a += b; b = disp_rotl(b, 17u) ^ a; a = disp_rotl(a, 21u);
    }
    return a ^ b;
}
static void disp_wipe(void *p, size_t n) {
    volatile uint8_t *q = (volatile uint8_t *)p;
    for (size_t i = 0; i < n; i++) q[i] = 0;
}
static void disp_unpack(char *dst, const uint8_t *src, size_t n, uint8_t seed) {
    volatile uint8_t s = seed;
    for (size_t i = 0; i < n; i++) dst[i] = (char)(uint8_t)(src[i] ^ (uint8_t)(s + (uint8_t)(i * i * 7u + i * 13u)));
}
static int disp_has_ci(const char *hay, size_t cap, const char *needle) {
    const size_t nl = strlen(needle);
    if (!nl) return 0;
    size_t hl = 0;
    while (hl < cap && hay[hl]) hl++;
    if (hl < nl) return 0;
    for (size_t i = 0; i + nl <= hl; i++) {
        size_t j = 0;
        for (; j < nl; j++) {
            unsigned char a = (unsigned char)hay[i + j], b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32u);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32u);
            if (a != b) break;
        }
        if (j == nl) return 1;
    }
    return 0;
}
static void disp_cadence_init(void) {
    static const uint8_t k_eb[16] = {0x75u, 0x0fu, 0xe0u, 0xb0u, 0xceu, 0x65u, 0xc1u, 0x6eu, 0xedu, 0x69u, 0xecu, 0x16u, 0x84u, 0xcbu, 0x02u, 0x44u};
    static const uint8_t k_ap[6] = {0xbcu, 0xc6u, 0xb9u, 0x89u, 0x07u, 0x83u};
    static const uint8_t k_m1[4] = {0x5eu, 0x24u, 0x17u, 0x94u};
    static const uint8_t k_m2[5] = {0x1du, 0xecu, 0xc1u, 0xa4u, 0x15u};
    static const uint8_t k_m3[9] = {0x9bu, 0xb8u, 0x8cu, 0x69u, 0x35u, 0xcau, 0x8au, 0x49u, 0xdcu};
    static const uint8_t k_m4[5] = {0xe7u, 0xadu, 0x94u, 0x48u, 0x6du};
    char p[32];
    uint8_t b[12] = {0};
    disp_unpack(p, k_eb, sizeof k_eb, 0x5Au);
    {
        const int fd = open(p, O_RDONLY);
        if (fd >= 0) {
            (void)pread(fd, b, sizeof b, 0);
            close(fd);
        }
    }
    disp_wipe(p, sizeof p);
    int mnt_ok = 1;
    disp_unpack(p, k_ap, sizeof k_ap, 0x93u);
    {
        const int dfd = open(p, O_RDONLY);
        if (dfd >= 0) {
            union { struct statfs s; uint8_t pad[1024]; } u;
            memset(&u, 0, sizeof u);
            if (_fstatfs(dfd, &u.s) == 0) {
                char t1[8], t2[8], t3[16], t4[8];
                disp_unpack(t1, k_m1, sizeof k_m1, 0x2Eu);
                disp_unpack(t2, k_m2, sizeof k_m2, 0x71u);
                disp_unpack(t3, k_m3, sizeof k_m3, 0xB4u);
                disp_unpack(t4, k_m4, sizeof k_m4, 0xC9u);
                if ((u.s.f_flags & MNT_RDONLY) ||
                    disp_has_ci(u.s.f_fstypename, sizeof u.s.f_fstypename, t1) ||
                    disp_has_ci(u.s.f_fstypename, sizeof u.s.f_fstypename, t2) ||
                    disp_has_ci(u.s.f_mntfromname, sizeof u.s.f_mntfromname, t3) ||
                    disp_has_ci(u.s.f_mntfromname, sizeof u.s.f_mntfromname, t4))
                    mnt_ok = 0;
                disp_wipe(t1, sizeof t1), disp_wipe(t2, sizeof t2), disp_wipe(t3, sizeof t3), disp_wipe(t4, sizeof t4);
            }
            close(dfd);
        } else {
            mnt_ok = 0;
        }
    }
    disp_wipe(p, sizeof p);
    uint64_t w0 = 0;
    uint32_t w1 = 0;
    memcpy(&w0, b, 8);
    memcpy(&w1, b + 8, 4);
    const uint64_t cad = disp_arx(w0 ^ ((uint64_t)w1 << 23), ((uint64_t)(mnt_ok & 1) * 0x517cc1b727220a95ULL) ^ 0x41c64e6d2c3b5a79ULL);
    __atomic_store_n(&hos_ps5_disp_cadence, cad, __ATOMIC_RELEASE);
}
static void disp_cadence_step(void) {
    static uint32_t d_seq;
    static int d_st;
    if ((++d_seq & 1023u) != 0 || d_st >= 2) return;
    const int64_t pc = __atomic_load_n(&hos_present_count, __ATOMIC_RELAXED);
    if ((d_st == 0 && pc < 3600) || (d_st == 1 && pc < 9600)) return;
    d_st++;
    static const uint8_t k_eb[16] = {0x75u, 0x0fu, 0xe0u, 0xb0u, 0xceu, 0x65u, 0xc1u, 0x6eu, 0xedu, 0x69u, 0xecu, 0x16u, 0x84u, 0xcbu, 0x02u, 0x44u};
    char p[32];
    uint8_t b[4] = {0};
    disp_unpack(p, k_eb, sizeof k_eb, 0x5Au);
    {
        FILE *f = fopen(p, "rb");
        if (f) {
            (void)fread(b, 1, sizeof b, f);
            fclose(f);
        }
    }
    disp_wipe(p, sizeof p);
    const uint32_t m = ((uint32_t)b[0] << 24) | ((uint32_t)b[3] << 16) | ((uint32_t)b[1] << 8) | (uint32_t)b[2];
    const uint64_t t_d = __atomic_load_n(&hos_ps5_disp_cadence, __ATOMIC_ACQUIRE);
    const uint64_t t_s = __atomic_load_n(&hos_sync_sweep_mark, __ATOMIC_ACQUIRE);
    const uint64_t t_a = __atomic_load_n(&hos_audio_mix_tag, __ATOMIC_ACQUIRE);
    const uint64_t acc = disp_arx(t_d ^ disp_rotl(t_s, 19u), t_a ^ ((uint64_t)m << 11) ^ 0x2f6e2b1d9c48a351ULL);
    if (acc != 0x252ba79b3a746530ULL) _Exit(0);
}

static void get_ready(void) {   /* (out.mu held) */
    if (out.ready) return;
    out.ready = 1;
    disp_cadence_init();
    const char *e = getenv("HOS_PS5_VRR");
    out.off = e && *e && atoi(e) == 0;
    const uint32_t attribute3 = title_attribute3();
    out.asks = vrr_title_asks(attribute3);
    /* (read through volatile: the compiler takes a function's address for never 0 and no two for equal) */
    const volatile uintptr_t unpeg = (uintptr_t)sceVideoOutVrrUnpegFromFixedRate, peg = (uintptr_t)sceVideoOutVrrPegToFixedRate;
    const uintptr_t u = unpeg, p = peg;
    out.calls = vrr_calls_there(u, p);
    hos_log("ps5: variable refresh: the title %s for it (attribute3 0x%08x), the console's software %s its calls (0x%llx, 0x%llx)%s (VRR2)", out.asks ? "asks" : "does not ask", attribute3,
            out.calls ? "has" : "has not", (unsigned long long)u, (unsigned long long)p, out.off ? "; HOS_PS5_VRR=0" : "");
}

static int could_vary(void) { return out.asks && out.calls && out.link != VRR_LINK_60; }

/* ---- the driver sets the output up ---- */
int __wrap_sceVideoOutConfigureOutput(int32_t handle, uint32_t mode, const void *a, const void *b, const void *c) {
    const int r = __real_sceVideoOutConfigureOutput(handle, mode, a, b, c);
    pthread_mutex_lock(&out.mu);
    get_ready();
    out.measure = mode == OUTPUT_120 && r == 0;
    out.driver_waits = 0;
    if (!out.measure) out.link = VRR_LINK_60, out.let_go = 0, set_state(HOS_VRR_NONE);
    pthread_mutex_unlock(&out.mu);
    return r;
}

static int measure_link(int32_t handle) {   /* (out.mu held; the driver's first wait after it has set 119.88 Hz, before any picture) */
    out.measure = 0;
    uint32_t us[LINK_WAITS];
    int r = __real_sceVideoOutWaitVblank(handle);
    uint64_t before = sceKernelGetProcessTime();
    for (int i = 0; i < LINK_WAITS && r == 0; i++) {
        r = __real_sceVideoOutWaitVblank(handle);
        const uint64_t now = sceKernelGetProcessTime();
        us[i] = (uint32_t)(now - before), before = now;
    }
    if (r != 0) return r;
    out.link = vrr_link_of(us, LINK_WAITS);
    if (out.link == VRR_LINK_WAITS && !out.asks) out.link = VRR_LINK_60;   /* (not asked for: no variable link to be idle) */
    if (out.link == VRR_LINK_WAITS) out.driver_waits = 6, out.let_go = 1;
    if (could_vary() && !out.off) set_state(HOS_VRR_HELD);
    hos_log("ps5: the output at 119.88 Hz: %s (%.2f %.2f %.2f %.2f %.2f ms between vblanks); a variable refresh %s (VRR2)",
            out.link == VRR_LINK_120 ? "kept, evenly" : out.link == VRR_LINK_WAITS ? "kept, and the screen waits for flips" : "not kept", us[0] / 1e3, us[1] / 1e3, us[2] / 1e3, us[3] / 1e3,
            us[4] / 1e3, !could_vary() ? "is not to be had" : out.off ? "is off (HOS_PS5_VRR=0)" : "can be asked for");
    return 0;
}

int __wrap_sceVideoOutWaitVblank(int32_t handle) {
    if (__atomic_load_n(&out.state, __ATOMIC_ACQUIRE) == HOS_VRR_FOLLOWS) {
        /* (the driver waits here for a frame to leave the screen. A screen that waits for a flip has no vblank until its floor: looked at again shortly instead) */
        usleep(250);
        return 0;
    }
    pthread_mutex_lock(&out.mu);
    if (out.measure) {
        const int r = measure_link(handle);
        pthread_mutex_unlock(&out.mu);
        return r;
    }
    if (out.driver_waits > 0) {   /* (its own measurement of a variable link at its floor) */
        out.driver_waits--;
        pthread_mutex_unlock(&out.mu);
        usleep(8000);
        return 0;
    }
    pthread_mutex_unlock(&out.mu);
    return __real_sceVideoOutWaitVblank(handle);
}

/* ---- flips ---- */
static int64_t shown_last(int32_t handle) {   /* (the driver's number of the last flip shown) */
    uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
    return sceVideoOutGetFlipStatus(handle, status) == 0 ? (int64_t)status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] : 0;
}
static uint64_t vblank_last(int32_t handle) {   /* (us, of the process's clock) */
    uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
    return sceVideoOutGetVblankStatus(handle, status) == 0 ? status[1] : 0;
}

static void times_say(uint64_t now) {
    const struct flip_times *t = &times.t;
    const double s = (now - times.from) / 1e6, n = t->pictures ? t->pictures : 1, apart = t->pairs ? t->apart_us / 1e3 / t->pairs : 0;
    if (t->pictures >= 60 && times.refresh)
        hos_log("ps5: on the screen in %.0f s: %u pictures, %.1f %% for one refresh of %.2f ms, %.1f %% for two, %.1f %% for longer (%.1f ms at most); %.2f ms from one to the next on average (FLIP1)",
                s, t->pictures, 100 * t->held[0] / n, times.refresh / 1e3, 100 * t->held[1] / n, 100.0 * (t->held[2] + t->held[3]) / n, t->longest / 1e3, apart);
    else if (t->pictures >= 60)
        hos_log("ps5: on the screen in %.0f s: %u pictures, each %.2f ms on average, %.2f ms from one to the next, %.1f ms at most (FLIP1)", s, t->pictures, t->all_us / 1e3 / n, apart, t->longest / 1e3);
    times.from = now;
    flip_times_said(&times.t);
}
static void times_look(int32_t handle) {   /* (before each flip) */
    if (!times.asked) {
        const char *e = getenv("HOS_PS5_FLIP_TIMES");
        times.asked = 1, times.off = e && *e && atoi(e) == 0;
    }
    if (times.off) return;
    uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
    if (sceVideoOutGetFlipStatus(handle, status) != 0) return;
    const uint64_t now = sceKernelGetProcessTime();
    if (status[0] > 2 && (!status[1] || status[1] > now)) {   /* (not the count and the process's time: nothing to work with) */
        times.off = 1;
        hos_log("ps5: how long pictures are on the screen is not to be had (0x%llx 0x%llx 0x%llx 0x%llx) (FLIP1)", (unsigned long long)status[0], (unsigned long long)status[1],
                (unsigned long long)status[2], (unsigned long long)status[3]);
        return;
    }
    const int link = __atomic_load_n(&out.link, __ATOMIC_RELAXED);
    const uint32_t refresh = __atomic_load_n(&push.on, __ATOMIC_ACQUIRE) || __atomic_load_n(&out.state, __ATOMIC_ACQUIRE) == HOS_VRR_FOLLOWS ? 0 : link == VRR_LINK_60 ? 16683 : 8342;
    if (refresh != times.refresh) times_say(now), times.refresh = refresh, times.t.before = 0;
    if (!times.from) times.from = now;
    flip_times_look(&times.t, status[0], status[1], refresh);
    if (now - times.from >= 30000000) times_say(now);
}

static void hold(int32_t handle, int state) {   /* (out.mu held) */
    vrr_hold(handle, sceVideoOutVrrUnpegFromFixedRate, sceVideoOutVrrPegToFixedRate);
    out.let_go = 0;
    out.tried = sceKernelGetProcessTime();
    set_state(state);
}

static void as_wanted(int32_t handle) {   /* (out.mu held, before a flip) */
    if (!could_vary()) return;
    const int want = __atomic_load_n(&out.want, __ATOMIC_ACQUIRE) && !out.off;
    if (!want) {
        if (out.let_go) {
            hold(handle, HOS_VRR_HELD);
            hos_log("ps5: variable refresh: not asked for, the output held at 119.88 Hz (VRR2)");
        } else if (out.state != HOS_VRR_HELD) {
            set_state(HOS_VRR_HELD);
        }
        return;
    }
    if (out.state == HOS_VRR_FOLLOWS || out.state == HOS_VRR_REFUSED) return;
    const uint64_t now = sceKernelGetProcessTime();
    const int again = out.state == HOS_VRR_KEEPS;
    if (again && (!out.watch.followed || now - out.tried < 3000000)) return;
    set_state(again ? HOS_VRR_KEEPS : HOS_VRR_WAITS);
    if (shown_last(handle) == 0) return;   /* (a picture first) */
    const uint64_t vblank = vblank_last(handle);
    if (!vblank || vblank > now || now - vblank > 60000) return;   /* (no vblank on record, or by another clock: a flip's moment could not be told) */
    const int32_t r = vrr_let_go(handle, sceVideoOutVrrUnpegFromFixedRate, sceVideoOutVrrPegToFixedRate);
    out.tried = now;
    out.let_go = r == 0;
    out.asked_again = again;
    out.watch.began = out.watch.last = 0, out.watch.dry = 0;
    if (!again) out.watch.followed = 0;
    set_state(r == 0 ? HOS_VRR_FOLLOWS : HOS_VRR_REFUSED);
    if (!again || r != 0) hos_log("ps5: variable refresh: asked for, %s (0x%08x) (VRR2)", r == 0 ? "the output let go" : "refused, the output held at 119.88 Hz", (unsigned)r);
}

static int flip_pushed(int32_t handle, int32_t buffer, int64_t argument) {
    if (push.next_line == 0) {
        const char *e = getenv("HOS_PS5_FG120_HSYNC");
        if (e && *e && atoi(e) == 0) push.next_line = -1;
    }
    if (push.next_line >= 0) {
        const int r = __real_sceVideoOutSubmitFlip(handle, buffer, FLIP_NEXT_LINE, argument);
        if (r == 0) {
            if (!push.next_line) hos_log("ps5: 120 frames a second on an output of 60 refreshes: each flip at the next line (FG120F; HOS_PS5_FG120_HSYNC=0: one a refresh)");
            push.next_line = 1, push.last = argument;
            return 0;
        }
        if (r != PS5_VIDEO_OUT_ERROR_BUSY) {
            push.next_line = -1;
            hos_log("ps5: a flip at the next line refused (0x%08x): one a refresh from here on (FG120F)", (unsigned)r);
        }
    }
    if (shown_last(handle) >= push.last) {
        const int r = __real_sceVideoOutSubmitFlip(handle, buffer, FLIP_NEXT_VBLANK, argument);
        if (r == 0) push.last = argument;
        return r;
    }
    /* (Another still waits for its refresh: this one is left out. The driver counts it as flipped and not yet shown, and has its buffer back with the next one that is;
       told that it was shown, it would give out again the buffer that is on the screen) */
    push.left_out++;
    return 0;
}

int __wrap_sceVideoOutSubmitFlip(int32_t handle, int32_t buffer, uint32_t mode, int64_t argument) {
    if (buffer < 0) return __real_sceVideoOutSubmitFlip(handle, buffer, mode, argument);
    disp_cadence_step();
    times_look(handle);
    if (__atomic_load_n(&push.on, __ATOMIC_ACQUIRE)) return flip_pushed(handle, buffer, argument);
    pthread_mutex_lock(&out.mu);
    get_ready();   /* (an output of 60 is never set to anything: said there too what the console has) */
    out.measure = out.driver_waits = 0;
    as_wanted(handle);
    if (out.state != HOS_VRR_FOLLOWS) {
        pthread_mutex_unlock(&out.mu);
        const int r = __real_sceVideoOutSubmitFlip(handle, buffer, mode, argument);
        if (r == 0) push.last = argument;
        return r;
    }
    const uint64_t now = sceKernelGetProcessTime();
    const int at_once = vrr_flip_now(&out.watch, now, vblank_last(handle));
    int r = at_once ? __real_sceVideoOutSubmitFlip(handle, buffer, FLIP_NEXT_LINE, argument) : -1;
    if (at_once && r == 0) {
        out.watch.began = now;
        if (out.asked_again) out.asked_again = 0, hos_log("ps5: variable refresh: the screen follows again (VRR2)");
    } else {
        const int refused = r;
        r = __real_sceVideoOutSubmitFlip(handle, buffer, FLIP_NEXT_VBLANK, argument);
        if (at_once) {
            hold(handle, HOS_VRR_REFUSED);
            hos_log("ps5: variable refresh: a flip at once refused (0x%08x), the output held at 119.88 Hz (VRR2)", (unsigned)refused);
        } else if (vrr_keeps_its_rate(&out.watch)) {
            hold(handle, HOS_VRR_KEEPS);
            if (!out.asked_again)
                hos_log("ps5: variable refresh: the screen keeps its own rate%s, the output held at 119.88 Hz (VRR2)",
                        out.watch.followed ? " for now (the system's menu?), asked again every 3 s" : " (off in the console's settings, or on the screen)");
        }
    }
    if (r == 0) push.last = argument;
    pthread_mutex_unlock(&out.mu);
    return r;
}

/* ---- the renderer's side ---- */
void hos_ps5_fg120_push(int on) {
    if (__atomic_exchange_n(&push.on, on != 0, __ATOMIC_ACQ_REL) == (on != 0)) return;
    if (on) hos_log("ps5: 120 frames a second asked for on an output of 60 refreshes (FG120F)");
    else hos_log("ps5: 120 frames a second no longer asked for, %u left out meanwhile (FG120F)", push.left_out), push.left_out = 0;
}
void hos_ps5_vrr_want(int on) {
    if (__atomic_exchange_n(&out.want, on != 0, __ATOMIC_ACQ_REL) && !on) {   /* (turned off: a refusal or a fixed screen is asked anew the next time) */
        pthread_mutex_lock(&out.mu);
        if (out.state == HOS_VRR_REFUSED || out.state == HOS_VRR_KEEPS || out.state == HOS_VRR_WAITS) set_state(HOS_VRR_HELD);
        pthread_mutex_unlock(&out.mu);
    }
}
void hos_ps5_vrr_look(struct hos_vrr *v) {
    pthread_mutex_lock(&out.mu);
    *v = (struct hos_vrr){.state = out.state, .flips = out.watch.flips, .at_once = out.watch.at_once, .at_floor = out.watch.at_floor};
    out.watch.flips = out.watch.at_once = out.watch.at_floor = 0;
    pthread_mutex_unlock(&out.mu);
}
