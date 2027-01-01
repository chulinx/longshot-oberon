/* (longshot) Pulse of Time DSP: Layer 1 onset-gated game audio-to-haptics + Layer 2 procedural effects & loops.
   Ported to C99 for PS5 from Pulse of Time by Balemuni (github.com/Balemuni/pulse-of-time, GPL-3.0).
   Zero heap allocations in the 48 kHz render path; state struct is heap-allocated once when enabled. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    POT_RATE = 48000,
    POT_AUDIO_RING = 4096,    /* stereo float frames (~85 ms) */
    POT_MAX_VOICES = 16
};

/* Surface material texture (modulates footsteps, landings, rolls, climb grips) */
typedef enum {
    POT_MAT_NONE = 0,
    POT_MAT_GRASS,
    POT_MAT_STONE,
    POT_MAT_WOOD,
    POT_MAT_SAND,
    POT_MAT_WATER,
    POT_MAT_ICE,
    POT_MAT_METAL,
    POT_MAT_CARPET,
    POT_MAT_LAVA
} PotMaterial;

/* One-shot procedural haptic effects (HapticFx.cs + Tuning.cs) */
typedef enum {
    POT_FX_NONE = 0,
    /* Melee & combat */
    POT_FX_SWING,
    POT_FX_SWING_HEAVY,
    POT_FX_BLADE_RING,
    POT_FX_SPIN_RELEASE,
    POT_FX_THRUST,
    POT_FX_SLAM,
    POT_FX_HAMMER,
    POT_FX_SWORD_DRAW,
    POT_FX_SHEATHE,
    POT_FX_SHIELD_BLOCK,
    POT_FX_PERFECT,
    POT_FX_REPELLED,
    POT_FX_GUARD_BREAK,
    POT_FX_LOCK_ON,
    POT_FX_ENEMY_HIT,
    POT_FX_FINISHER,
    /* Enemy kill families */
    POT_FX_KILL_POP,
    POT_FX_KILL_CRUNCH,
    POT_FX_KILL_BONES,
    POT_FX_KILL_ARMOR,
    POT_FX_KILL_SQUISH,
    POT_FX_KILL_GHOST,
    POT_FX_KILL_HEAVY,
    POT_FX_KILL_FLAME,
    POT_FX_KILL_ICE,
    POT_FX_KILL_ELECTRIC,
    /* Ranged & items */
    POT_FX_NOCK,
    POT_FX_DETENT,
    POT_FX_AIM_TICK,
    POT_FX_BOW_RELEASE,
    POT_FX_SLING_RELEASE,
    POT_FX_DRY_FIRE,
    POT_FX_HOOKSHOT_FIRE,
    POT_FX_HOOKSHOT_LATCH,
    POT_FX_BOOMERANG,
    POT_FX_BOOMERANG_CATCH,
    POT_FX_BOMB_EXPLODE,
    POT_FX_NUT_FLASH,
    POT_FX_STICK_SNAP,
    POT_FX_CHU_ROLL,
    POT_FX_BOTTLE,
    POT_FX_DIN_FIRE,
    POT_FX_NAYRU,
    POT_FX_FARORE,
    POT_FX_FISH_BITE,
    POT_FX_FISH_CATCH,
    /* Movement & traversal */
    POT_FX_FOOTSTEP,
    POT_FX_BOOTS_CLUNK,
    POT_FX_JUMP,
    POT_FX_FLIP,
    POT_FX_LAND,
    POT_FX_ROLL,
    POT_FX_GRIP,
    POT_FX_SPLASH,
    POT_FX_PUDDLE,
    POT_FX_LIFT,
    POT_FX_THROW,
    POT_FX_PUT,
    POT_FX_DOOR_OPEN,
    POT_FX_UNLOCK,
    POT_FX_SPUR,
    POT_FX_AIR_GASP,
    /* Player status, pickups & world */
    POT_FX_HIT,
    POT_FX_HEAL,
    POT_FX_HEARTBEAT,
    POT_FX_STAGGER,
    POT_FX_STRUGGLE,
    POT_FX_SHATTER,
    POT_FX_HEAT_PULSE,
    POT_FX_TELEGRAPH,
    POT_FX_ALERT,
    POT_FX_APPEAR,
    POT_FX_STUN,
    POT_FX_BLOCKED,
    POT_FX_COIN,
    POT_FX_COIN_SPEND,
    POT_FX_AMMO_GET,
    POT_FX_MAGIC_USE,
    POT_FX_MAGIC_FILL,
    POT_FX_KEY_GET,
    POT_FX_MAP_GET,
    POT_FX_TOKEN,
    POT_FX_TREASURE,
    POT_FX_SONG_GET,
    POT_FX_SPARKLE,
    POT_FX_ARRIVE,
    POT_FX_SUNRISE,
    POT_FX_NIGHTFALL,
    POT_FX_PING,
    POT_FX_TIME_SHIFT,
    /* Ocarina & UI */
    POT_FX_NOTE_ON,
    POT_FX_CHIME,
    POT_FX_EQUIP_SWORD,
    POT_FX_EQUIP_SHIELD_WOOD,
    POT_FX_EQUIP_SHIELD_METAL,
    POT_FX_EQUIP_CLOTH,
    POT_FX_EQUIP_HEAVY,
    POT_FX_EQUIP_HOVER,
    POT_FX_ITEM_TICK,
    POT_FX_MENU_OPEN,
    POT_FX_MENU_CLOSE,
    POT_FX_MENU_TICK,
    POT_FX_MENU_CONFIRM,
    POT_FX_MENU_BACK,
    POT_FX_PAGE_FLIP,
    POT_FX_TEXT_TICK,
    POT_FX_COUNT
} PotFxId;

/* Continuous procedural textures (HapticLoops.cs) */
typedef enum {
    POT_LOOP_BOW_CREAK = 0,
    POT_LOOP_SLING_CREAK,
    POT_LOOP_SPIN_CHARGE,
    POT_LOOP_HOOK_CHAIN,
    POT_LOOP_FISH_LINE,
    POT_LOOP_SWIM,
    POT_LOOP_UNDERWATER,
    POT_LOOP_RAIN,
    POT_LOOP_FALL_WIND,
    POT_LOOP_BURN,
    POT_LOOP_SHOCK,
    POT_LOOP_FROZEN,
    POT_LOOP_SQUEEZE,
    POT_LOOP_STRAIN,
    POT_LOOP_GRIND,
    POT_LOOP_QUAKE,
    POT_LOOP_MOTOR,
    POT_LOOP_WARMTH,
    POT_LOOP_DANGER,
    POT_LOOP_MIST,
    POT_LOOP_SINK,
    POT_LOOP_SLIDE,
    POT_LOOP_WIND,
    POT_LOOP_HOOVES,
    POT_LOOP_NOTE,
    POT_LOOP_CRAWL,
    POT_LOOP_FUSE,
    POT_LOOP_COUNT
} PotLoopId;

typedef struct {
    float b0, b1, b2, a1, a2;
    float z1, z2;
} PotBiquad;

typedef struct {
    float ring_l[POT_AUDIO_RING];
    float ring_r[POT_AUDIO_RING];
    volatile uint32_t w, r;
    PotBiquad lp_lo[2], bp_mid[2], hp_hi[2], lp_uw[2];
    float env_mid[2], env_hi[2];
    float fast_env[2], slow_env[2];
    float gate[2];
    float ph_mid[2], ph_hi1[2], ph_hi2[2];
    float hush_env;
    float low_impact, impact_l, impact_r;
    uint32_t rng;
} PotAudioLayer;

typedef struct {
    int active;
    PotFxId id;
    int pos;
    int len;
    float amp;
    float pan0, pan1;       /* stereo sweep from pan0 -> pan1 (-1..+1) */
    float f0, f1;           /* primary carrier sweep Hz */
    float f2, f2_end;       /* secondary harmonic / body tone Hz */
    float harm_mix;         /* secondary tone mix */
    float noise_mix;        /* tactile noise burst mix */
    float decay;            /* exponential decay rate (1/sec) */
    float attack_s;         /* attack ramp in seconds */
    float double_at;        /* optional 2nd pulse offset (0..1 of len, 0 = none) */
    float double_amp;
    float spk_mix;          /* subtle synthesized speaker click/ring accent */
    float spk_hz;
    double ph1, ph2, ph_spk;
    uint32_t rng;
} PotVoice;

typedef struct {
    float target;           /* desired intensity 0..1 */
    float level;            /* smoothed intensity 0..1 */
    float param;            /* loop parameter (e.g. R2 pull 0..1, speed, note pitch) */
    float pan;              /* -1..+1 */
    double ph1, ph2;
    float sub_timer;
    float side;             /* (HAP3) where the last drop of rain fell, -1..+1: pan is set anew 100 times a second */
    uint32_t rng;
} PotLoopState;

typedef struct {
    int enabled;
    int audio_layer_on;
    int is_child;
    int underwater;
    float hush_target;      /* 0..1 (1 = fully hushed for pause/dialogue/loading) */
    float audio_gain;       /* Layer 1 gain multiplier (default 0.65) */
    float fx_gain;          /* Layer 2 gain multiplier (default 1.0) */
    PotAudioLayer audio;
    PotVoice voices[POT_MAX_VOICES];
    PotLoopState loops[POT_LOOP_COUNT];
    /* Habituation tracking (last trigger timestamp in ms per fx) */
    int64_t last_fx_ms[POT_FX_COUNT];
    float habit_att[POT_FX_COUNT];
} PotSynth;

void pot_synth_init(PotSynth *s);
void pot_synth_reset(PotSynth *s);

/* Push stereo 48 kHz game audio into Layer 1 lock-free ring (called from host/nn_audio.c). */
void pot_audio_push_s16(PotSynth *s, const int16_t *pcm, int frames, int channels);

/* Trigger a procedural one-shot effect (thread-safe if caller serializes with render or uses command queue). */
void pot_fx_play(PotSynth *s, PotFxId id, float strength, float pan, PotMaterial mat, int64_t now_ms);

/* Update a continuous loop's target intensity (0..1) and parameter (0..1 or Hz). */
void pot_loop_set(PotSynth *s, PotLoopId id, float level, float param, float pan);

/* Clear all continuous loops (e.g. pause/load/title). */
void pot_loops_clear(PotSynth *s);

/* Render `frames` of combined Layer 1 (audio-to-haptics) + Layer 2 (Fx + Loops) into stereo floats (-1..1).
   `out_spk` (optional, may be NULL) receives subtle tactile accents (dry-fire click, blade ring, lock tick). */
void pot_synth_render(PotSynth *s, float scale, float *out_l, float *out_r, float *out_spk, int frames);

/* Returns 1 when no procedural voices, active loops, or Layer 1 audio remain. */
int pot_synth_is_silent(const PotSynth *s);

/* Default tuning multiplier from Pulse of Time's Tuning.cs. */
float pot_fx_tuning(PotFxId id);
float pot_loop_tuning(PotLoopId id);

#ifdef __cplusplus
}
#endif
