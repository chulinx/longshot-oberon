/* (longshot) Pulse of Time game-state reader, action/combat/event/scene/quad/trigger/lightbar directors (C99 port for PS5).
   Ported from Pulse of Time by Balemuni (github.com/Balemuni/pulse-of-time, GPL-3.0).
   All guest reads go through `pot_peek_fn` (range-checked `hos_guest_range` on PS5) and run safely on the game thread tap;
   all large state is heap-allocated lazily on first enable so .bss stays minimal and Off costs zero. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "pulse_fx.h"
#include "renhdrum_ps5.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Pluggable safe guest memory reader: copies `n` bytes from guest VA `va` into `dst`. Returns 1 on success, 0 if invalid. */
typedef int (*PotPeekFn)(uint64_t va, void *dst, size_t n);

/* Live controller input snapshot fed from host/ps5/hos_sdl_ps5.c */
typedef struct {
    uint32_t buttons;     /* PS5 PAD_* bitmask */
    float lx, ly;         /* -1..1 */
    float l2, r2;         /* 0..1 */
    float gyro[3];        /* rad/s */
    int connected;
} PotInput;

/* Quad trigger pulse queue (4-point directional trigger kicks from Quad.cs) */
enum { POT_QUAD_MAX = 8 };
typedef struct {
    int64_t start_ms;
    int64_t end_ms;
    uint8_t l_amp, r_amp;
    uint8_t freq;
    int heavy;
} PotQuadPulse;

/* Tracked enemy entry (bounded, zero heap allocs per tick) */
enum { POT_MAX_ENEMIES = 32 };
typedef struct {
    uint64_t actor;
    uint64_t life_ptr;
    int life, max_life;
    int prev_verb;
    int boss;
    int family;           /* PotFxId kill family */
    float x, y, z;
    char name[40];
} PotEnemy;

/* Cached GameData container descriptors (rebuilt every 10 s or when GameDataMgr changes) */
enum { POT_GD_BOOL = 0, POT_GD_INT = 1, POT_GD_FLOAT = 2, POT_GD_ENUM = 3, POT_GD_STR = 4, POT_GD_KINDS = 5 };
typedef struct {
    uint64_t mgr;
    int64_t built_ms;
    uint64_t entries[POT_GD_KINDS];
    uint64_t table[POT_GD_KINDS];
    uint32_t count[POT_GD_KINDS];
    uint32_t size[POT_GD_KINDS];
} PotGameData;

/* Snapshot written by game thread (`pot_tap_guest`) and consumed by feel thread (`pot_update`) */
typedef struct {
    int valid;
    int64_t tap_ms;
    uint64_t link_actor;
    int verbs[5];
    char anim_name[48];
    char event_name[48];
    char map_name[48];
    char weapon[40];
    char shield[40];
    char armor[40];
    char boot[40];
    int paused, loading, is_child, event_active;
    int life, max_life;
    int rupee, mp, mp_max;
    int arrows, seeds, bombs, chus, nuts, sticks;
    int wallet_m, wallet_l;
    uint32_t death_reason;
    int using_item, selected_item;
    int indoor, under_roof, world_sec;
    float fov_deg;
    float pos[3];
    float vel[3];
    float cam_right[3];
    float cam_fwd[3];
    /* Enemy summary from bounded ActorMgr scan */
    int nearby_enemies;
    int boss_near;
    float nearest_dist;
    float nearest_pan;
    float nearest_front;
    /* One-frame combat events detected during actor poll */
    int hit_events;
    float hit_dmg_frac;
    float hit_pan;
    int hit_boss;
    int kill_fx;          /* PotFxId if a kill occurred */
    float kill_pan;
    int telegraph_event;
    float telegraph_pan;
    int telegraph_boss;
    int enemy_blocked_event;
} PotSnapshot;

/* Light bar theme classification */
typedef enum {
    POT_THEME_NONE = 0,
    POT_THEME_FIRE,
    POT_THEME_WATER,
    POT_THEME_ORGANIC,
    POT_THEME_FOREST,
    POT_THEME_SHADOW,
    POT_THEME_DESERT,
    POT_THEME_ICE,
    POT_THEME_GANON,
    POT_THEME_HOLY,
    POT_THEME_DREAM
} PotTheme;

/* Main Pulse of Time runtime context */
typedef struct {
    PotPeekFn peek;
    uint64_t main_base;   /* 0x80020000ULL on OoT 1.1.1 PS5 */
    PotGameData gd;
    PotEnemy enemies[POT_MAX_ENEMIES];
    int num_enemies;
    int64_t last_actor_scan_ms;
    int64_t last_strings_ms;
    int64_t last_world_ms;
    int64_t last_tap_ms;

    /* Double-buffered snapshot: game thread writes snap_work, copies to snap_pub */
    PotSnapshot snap_work;
    PotSnapshot snap_pub;

    /* Verb active memory (150 ms anti-flicker hold per BSA verb 0..281) */
    int64_t verb_seen_ms[284];
    uint8_t verb_now[284];
    uint8_t verb_prev[284];

    /* Action / combat / item / UI state */
    int64_t aim_since_ms, aim_end_ms;
    int was_aiming, was_aiming_nock, full_draw, dry_clicked;
    int64_t square_down_ms, last_swing_ms;
    int combo_n, swing_dir, full_charge;
    float charge;
    float aim_gyro_acc;

    int last_life, last_max_life, last_ammo, last_rupee, last_mp;
    int last_nuts, last_bombs, last_chus, last_sticks;
    int last_child, last_sel, last_hour, was_paused;
    char prev_weapon[40], prev_shield[40], prev_boot[40], prev_armor[40];
    int64_t last_heal_ms, last_mp_drop_ms, last_mp_fill_ms, lens_until_ms, fuse_until_ms;
    int64_t dead_at_ms, dead_until_ms;
    int64_t next_beat_ms, next_ambient_ms;
    int64_t nav_repeat_ms;
    int prev_dir, prev_l2_btn, prev_r2_btn;
    uint32_t prev_buttons;

    /* Status timers */
    int64_t burn_until_ms, freeze_until_ms, shock_until_ms, squeeze_until_ms;
    int64_t wind_until_ms, nayru_until_ms, rain_until_ms, grabbed_until_ms, terror_until_ms;
    int64_t dive_start_ms;
    int was_grabbed, was_terror, grab_presses;
    int64_t kick_l_until_ms, jolt_until_ms, tick_r_until_ms, brace_until_ms;
    float hit_scale, min_vy;
    int was_in_air;
    float step_phase;
    float climb_accum;
    int grip_side;
    float prev_pos[3];
    int have_prev_pos;

    /* Quad pulse queue */
    PotQuadPulse quad[POT_QUAD_MAX];

    /* Scene & Light Bar state */
    PotTheme theme;
    char theme_map[48];
    float flicker;
    int64_t sparkle_until_ms;
    uint32_t rng;
    uint8_t flash_r, flash_g, flash_b;
    int64_t flash_until_ms;
    int flash_dur_ms;
    float light_r, light_g, light_b;
    int light_inited;
    int64_t last_update_ms;

    /* Outputs produced by pot_update() for pad_feel.c */
    RenTriggerEffect trig_l2;
    RenTriggerEffect trig_r2;
    int trig_l2_owns;      /* 1 = Pulse of Time actively drives L2 (Tier 2), 0 = allow RenHDrum TriTrigger */
    int trig_r2_owns;      /* 1 = Pulse of Time actively drives R2 (Tier 2) */
    int pulse_over_weight; /* (HAP3) 1 = the left trigger's short pulses play over the shield's steady weight; set after pot_init, which clears it */
    int pulse_untouched;   /* (HAP5) 1 = the short pulses go to a trigger nobody pulls, too; set after pot_init */
    int pulled[2];         /* (HAP5) whether L2, R2 is pulled, as RenHDrum tells it */
    int free_triggers;     /* 1 = pause / menu / dialogue / loading / cutscene: force both triggers OFF */
    uint8_t out_r, out_g, out_b;
    int out_light_valid;
    float raw_rumble_att;  /* 0.30..1.0 attenuation for raw Switch rumble during slingshot/bow draw */
} PotEngine;

uint32_t pot_murmur3(const char *s);
PotTheme pot_classify_map(const char *map);
PotMaterial pot_material_of(const char *map, int indoor, int in_water);

void pot_init(PotEngine *e, PotPeekFn peek, uint64_t main_base);
void pot_reset_runtime(PotEngine *e);

/* Called on the game thread inside hos_ps5_feel_tap(actor) under cheats_lock.
   Safely reads guest memory via e->peek and fills e->snap_work (rate-limited to ~60 Hz).
   Returns 1 when a fresh snapshot was captured into e->snap_work. */
int pot_tap_guest(PotEngine *e, uint64_t actor, int64_t now_ms);

/* Called on the feel thread (~100 Hz): processes `snap` + live controller input,
   emits procedural Fx & Loops into `synth`, updates `trig_l2/trig_r2` and `out_r/g/b`.
   `light_mode`: 0=off, 1=dynamic (full Pulse of Time), 2=hearts only. */
void pot_update(PotEngine *e, const PotSnapshot *snap, const PotInput *in, PotSynth *synth, int64_t now_ms,
                int haptics_on, int triggers_on, int light_mode);

#ifdef __cplusplus
}
#endif
