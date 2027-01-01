/* (longshot) RenHDrum's DualSense haptics for the console, in C: the crisp notes, the amplitude law, the "studio motor" (heavy hits and explosions) and the triggers that answer a vibration.
   Ported from RenHDrum v0.8.1 by Three-Dola (github.com/trzz1214/RenHDrum, MIT; its notice is in renhdrum_ps5.c): src/encoding/crisp_notes.rs, src/dualsense/haptics.rs, motor.rs
   and tri_trigger.rs, compared with them sample by sample (HAP3). No allocation; the state is on the heap once, host/ps5/pad_feel.c. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    REN_RATE = 48000,
    REN_SLOT_FRAMES = 256,       /* a slot, 5.33 ms: what the game sent is taken once in each */
    REN_STALE_MS = 250,          /* a side the game no longer sends to goes silent */
    REN_NX2_MODE_SW1 = 0,
    REN_NX2_MODE_SW2 = 2
};

typedef struct {
    float amp_low, freq_low, amp_high, freq_high;
} RenRawSample;                  /* a side, as the game sends it */

typedef struct {
    float amp_low, freq_low, amp_high, freq_high;
} RenSideTarget;                 /* a side for a slot, after the law */

typedef struct {
    double phase_low, phase_high;
    float amp_low, amp_high;
    float freq_low, freq_high;
} RenVoice;

typedef struct {                 /* a heavy hit: its low tone drawn down to the pad's own 75 Hz while it is strong */
    float before[2];             /* the low amplitudes of the last two slots */
    int holding, hold_slots;
    float peak, w;
    float w_shift, w_boom;       /* what of it (and of an explosion) counts in this slot */
    float raw_low;
    uint32_t rng;
    double bx[2], by[2];         /* the rumble's band-pass, 50 to 130 Hz */
} RenMotor;

typedef struct {
    int nx2_mode;                /* 2: the Switch 2's law, 0: the first one's square root */
    int crisp_notes;             /* 1: a note's start 3 dB up for 10 ms, then 3 dB down for 30 */
    int motor_studio;            /* 1: heavy hits and explosions */
    float smoothing, motor_glide;   /* 4 and 15 ms */
    float duck_gain, duck_target;   /* (ours: quieter while the pad's speaker plays) */
    RenRawSample latest[2], peak[2];   /* (under the caller's lock) */
    int has_peak[2];
    int64_t last_ms[2];
    uint32_t pushes[2];          /* how many values the game has sent: what the triggers know a new one by */
    RenSideTarget slot[2];
    int crisp[2];                /* slots since the note began, -1 in silence */
    int slot_frames_left;
    RenVoice voice[2];
    RenMotor motor[2];
    int boom_slots, boom_holding;
    float w_boom;
    int held_slots[2];           /* (ours: how long a side has gone on without a new hit, for soft_att) */
    float sum_before[2];
} RenDsp;

/* A trigger's effect as the console takes it (pad_feel.c puts it into its command) */
enum {
    REN_TRIG_OFF = 0,
    REN_TRIG_FEEDBACK = 1,       /* pos 0..9, strength 1..8 */
    REN_TRIG_WEAPON = 2,         /* start 2..7, end start+1..8, strength 1..8 */
    REN_TRIG_VIBRATION = 3,      /* pos 0..9, amp 1..8, freq 1..255 */
    REN_TRIG_SLOPE = 4           /* start 0..8, end start+1..9, start_str 1..8, end_str 1..8 */
};

typedef struct {
    uint8_t kind;                /* REN_TRIG_* */
    uint8_t a, b, c, d;          /* mode-specific params */
} RenTriggerEffect;

enum { REN_TRI_HISTORY = 32 };
typedef struct {                 /* a trigger that answers the vibration of its side while it is held: a sharp hit, a heavy one, an explosion */
    int held;
    uint32_t held_since;
    float before;                /* the strength of the last value */
    int any_fresh, any_pulse, any_action, any_time;
    uint32_t fresh_at, pulse_at, action_from, action_at, time;
    int pulse;                   /* 0 none, 1 sharp, 2 heavy, 3 explosion */
    uint32_t pulse_from;
    struct { uint32_t at; float low; } history[REN_TRI_HISTORY];
    int next, count;
    uint32_t boom_ms;
    int boom_done, boom_before;
    uint32_t seen;               /* (of RenDsp.pushes) */
    RenTriggerEffect current;
} RenTriTrigger;

void ren_dsp_init(RenDsp *d, int nx2_mode, int crisp_notes);
void ren_dsp_reset(RenDsp *d);

/* The Switch 2's law: min(1, 3.5 a^0.75), silence up to 0.001 */
float ren_mode2_amp(float a);

/* One side's vibration as the game sends it (side: 0 left, 1 right; v: low amplitude, low frequency, high amplitude, high frequency). */
void ren_dsp_push(RenDsp *d, int side, const float v[4], int64_t now_ms);

/* How much of it plays while the pad's speaker does (0.2..1). */
void ren_dsp_set_duck(RenDsp *d, float ratio);

/* `frames` of both voice coils, -1..1. scale: the Rumble strength row's. soft_att (0..1): what goes on for more than 16 slots is turned down to it
   (while Pulse of Time has a bow or a slingshot drawn; a new hit still comes through whole). */
void ren_dsp_render(RenDsp *d, int64_t now_ms, float scale, float soft_att, float *out_l, float *out_r, int frames);

/* 1 when both sides are silent and have died down. */
int ren_dsp_is_silent(const RenDsp *d, int64_t now_ms);

/* The triggers. depth: how far it is pulled, 0..255. raw: the side's last value as the game sent it. fresh: it is a new one. t->current is its effect afterwards. */
void ren_tri_init(RenTriTrigger *t);
void ren_tri_update(RenTriTrigger *t, uint32_t now_ms, int depth, const RenRawSample *raw, int fresh);
/* Another button is held (at each update, before it): a hit then does not reach the trigger, unless that button was held before the trigger was. */
void ren_tri_note_action(RenTriTrigger *t, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
