/* (longshot) Pulse of Time DSP: Layer 1 onset-gated game audio-to-haptics + Layer 2 procedural effects & loops.
   Ported to C99 for PS5 from Pulse of Time by Balemuni (github.com/Balemuni/pulse-of-time, GPL-3.0). */
#include "pulse_fx.h"
#include <math.h>
#include <string.h>

static const float POT_TAU = 6.2831853071795864769f;

static inline float pot_clampf(float x, float lo, float hi) {
    return (x != x) ? lo : (x < lo ? lo : (x > hi ? hi : x));
}

static inline float pot_rand_bi(uint32_t *st) {
    uint32_t x = *st;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x ? x : 0x9E3779B9u;
    return ((float)(x & 0xFFFFu) / 32767.5f) - 1.0f;
}

/* ---- RBJ biquad design & step ---- */
static void bq_lowpass(PotBiquad *q, float hz, float Q) {
    const double w0 = 2.0 * 3.14159265358979323846 * (double)hz / (double)POT_RATE;
    const double c = cos(w0), alpha = sin(w0) / (2.0 * (double)Q), a0 = 1.0 + alpha;
    memset(q, 0, sizeof *q);
    q->b0 = (float)((1.0 - c) * 0.5 / a0);
    q->b1 = (float)((1.0 - c) / a0);
    q->b2 = q->b0;
    q->a1 = (float)(-2.0 * c / a0);
    q->a2 = (float)((1.0 - alpha) / a0);
}

static void bq_highpass(PotBiquad *q, float hz, float Q) {
    const double w0 = 2.0 * 3.14159265358979323846 * (double)hz / (double)POT_RATE;
    const double c = cos(w0), alpha = sin(w0) / (2.0 * (double)Q), a0 = 1.0 + alpha;
    memset(q, 0, sizeof *q);
    q->b0 = (float)((1.0 + c) * 0.5 / a0);
    q->b1 = (float)(-(1.0 + c) / a0);
    q->b2 = q->b0;
    q->a1 = (float)(-2.0 * c / a0);
    q->a2 = (float)((1.0 - alpha) / a0);
}

static void bq_bandpass(PotBiquad *q, float hz, float Q) {
    const double w0 = 2.0 * 3.14159265358979323846 * (double)hz / (double)POT_RATE;
    const double c = cos(w0), alpha = sin(w0) / (2.0 * (double)Q), a0 = 1.0 + alpha;
    memset(q, 0, sizeof *q);
    q->b0 = (float)(alpha / a0);
    q->b1 = 0.0f;
    q->b2 = (float)(-alpha / a0);
    q->a1 = (float)(-2.0 * c / a0);
    q->a2 = (float)((1.0 - alpha) / a0);
}

static inline float bq_step(PotBiquad *q, float x) {
    const float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    if (!(q->z1 == q->z1) || !(q->z2 == q->z2)) {
        q->z1 = q->z2 = 0.0f;
        return 0.0f;
    }
    return y;
}

/* ---- Tuning.cs calibrated default multipliers ---- */
float pot_fx_tuning(PotFxId id) {
    switch (id) {
    case POT_FX_SWING: return 1.40f;
    case POT_FX_SWING_HEAVY: return 1.30f;
    case POT_FX_BLADE_RING: return 1.30f;
    case POT_FX_SPIN_RELEASE: return 1.25f;
    case POT_FX_THRUST: return 1.35f;
    case POT_FX_SLAM: return 1.25f;
    case POT_FX_HAMMER: return 1.35f;
    case POT_FX_SWORD_DRAW: return 1.45f;
    case POT_FX_SHEATHE: return 1.60f;
    case POT_FX_SHIELD_BLOCK: return 1.25f;
    case POT_FX_PERFECT: return 1.25f;
    case POT_FX_REPELLED: return 1.35f;
    case POT_FX_GUARD_BREAK: return 1.25f;
    case POT_FX_LOCK_ON: return 1.60f;
    case POT_FX_ENEMY_HIT: return 1.30f;
    case POT_FX_FINISHER: return 1.20f;
    case POT_FX_KILL_POP: case POT_FX_KILL_CRUNCH: case POT_FX_KILL_BONES: case POT_FX_KILL_GHOST: return 1.30f;
    case POT_FX_KILL_ARMOR: return 1.20f;
    case POT_FX_KILL_SQUISH: return 1.25f;
    case POT_FX_KILL_HEAVY: return 1.10f;
    case POT_FX_KILL_FLAME: case POT_FX_KILL_ICE: case POT_FX_KILL_ELECTRIC: return 1.25f;
    case POT_FX_NOCK: return 1.45f;
    case POT_FX_DETENT: return 1.50f;
    case POT_FX_AIM_TICK: return 1.40f;
    case POT_FX_BOW_RELEASE: return 1.25f;
    case POT_FX_SLING_RELEASE: return 1.35f;
    case POT_FX_DRY_FIRE: return 1.60f;
    case POT_FX_HOOKSHOT_FIRE: return 1.35f;
    case POT_FX_HOOKSHOT_LATCH: return 1.30f;
    case POT_FX_BOOMERANG: return 1.35f;
    case POT_FX_BOOMERANG_CATCH: return 1.60f;
    case POT_FX_BOMB_EXPLODE: return 1.25f;
    case POT_FX_NUT_FLASH: return 1.15f;
    case POT_FX_STICK_SNAP: return 1.60f;
    case POT_FX_CHU_ROLL: return 1.25f;
    case POT_FX_BOTTLE: return 1.35f;
    case POT_FX_DIN_FIRE: return 1.25f;
    case POT_FX_NAYRU: return 1.35f;
    case POT_FX_FARORE: return 1.20f;
    case POT_FX_FISH_BITE: return 1.35f;
    case POT_FX_FISH_CATCH: return 1.30f;
    case POT_FX_FOOTSTEP: return 1.15f;
    case POT_FX_BOOTS_CLUNK: return 1.25f;
    case POT_FX_JUMP: return 0.45f;
    case POT_FX_FLIP: return 0.70f;
    case POT_FX_LAND: return 0.85f;
    case POT_FX_ROLL: return 0.95f;
    case POT_FX_GRIP: return 1.90f;
    case POT_FX_SPLASH: return 1.15f;
    case POT_FX_PUDDLE: return 1.45f;
    case POT_FX_LIFT: return 1.25f;
    case POT_FX_THROW: return 1.35f;
    case POT_FX_PUT: return 1.50f;
    case POT_FX_DOOR_OPEN: return 1.15f;
    case POT_FX_UNLOCK: return 1.40f;
    case POT_FX_SPUR: return 1.10f;
    case POT_FX_AIR_GASP: return 1.35f;
    case POT_FX_HIT: return 1.15f;
    case POT_FX_HEAL: return 1.30f;
    case POT_FX_HEARTBEAT: return 1.25f;
    case POT_FX_STAGGER: return 1.25f;
    case POT_FX_STRUGGLE: return 1.15f;
    case POT_FX_SHATTER: return 1.25f;
    case POT_FX_HEAT_PULSE: return 1.20f;
    case POT_FX_TELEGRAPH: return 1.25f;
    case POT_FX_ALERT: return 1.60f;
    case POT_FX_APPEAR: return 1.15f;
    case POT_FX_STUN: return 1.45f;
    case POT_FX_BLOCKED: return 1.35f;
    case POT_FX_COIN: return 1.45f;
    case POT_FX_COIN_SPEND: return 1.60f;
    case POT_FX_AMMO_GET: return 1.60f;
    case POT_FX_MAGIC_USE: case POT_FX_MAGIC_FILL: return 1.35f;
    case POT_FX_KEY_GET: return 1.35f;
    case POT_FX_MAP_GET: return 1.70f;
    case POT_FX_TOKEN: return 1.35f;
    case POT_FX_TREASURE: return 1.30f;
    case POT_FX_SONG_GET: return 1.30f;
    case POT_FX_SPARKLE: return 1.40f;
    case POT_FX_ARRIVE: return 1.20f;
    case POT_FX_SUNRISE: case POT_FX_NIGHTFALL: return 1.25f;
    case POT_FX_PING: return 1.45f;
    case POT_FX_TIME_SHIFT: return 1.20f;
    case POT_FX_NOTE_ON: return 1.60f;
    case POT_FX_CHIME: return 1.35f;
    case POT_FX_EQUIP_SWORD: return 1.45f;
    case POT_FX_EQUIP_SHIELD_WOOD: return 1.50f;
    case POT_FX_EQUIP_SHIELD_METAL: return 1.40f;
    case POT_FX_EQUIP_CLOTH: return 1.50f;
    case POT_FX_EQUIP_HEAVY: return 1.20f;
    case POT_FX_EQUIP_HOVER: return 1.40f;
    case POT_FX_ITEM_TICK: return 1.90f;
    case POT_FX_MENU_OPEN: case POT_FX_MENU_CLOSE: return 1.45f;
    case POT_FX_MENU_TICK: return 2.10f;
    case POT_FX_MENU_CONFIRM: return 1.70f;
    case POT_FX_MENU_BACK: return 1.80f;
    case POT_FX_PAGE_FLIP: return 1.70f;
    case POT_FX_TEXT_TICK: return 1.90f;
    default: return 1.0f;
    }
}

float pot_loop_tuning(PotLoopId id) {
    switch (id) {
    case POT_LOOP_BOW_CREAK: return 1.25f;
    case POT_LOOP_SLING_CREAK: return 1.15f;
    case POT_LOOP_SPIN_CHARGE: return 1.00f;
    case POT_LOOP_HOOK_CHAIN: return 1.20f;
    case POT_LOOP_FISH_LINE: return 1.20f;
    case POT_LOOP_SWIM: return 1.15f;
    case POT_LOOP_UNDERWATER: return 1.00f;
    case POT_LOOP_RAIN: return 1.45f;
    case POT_LOOP_FALL_WIND: return 0.75f;
    case POT_LOOP_BURN: return 1.00f;
    case POT_LOOP_SHOCK: return 0.90f;
    case POT_LOOP_FROZEN: return 1.20f;
    case POT_LOOP_SQUEEZE: return 1.10f;
    case POT_LOOP_STRAIN: return 1.50f;
    case POT_LOOP_GRIND: return 1.10f;
    case POT_LOOP_QUAKE: return 1.20f;
    case POT_LOOP_MOTOR: return 1.10f;
    case POT_LOOP_WARMTH: return 1.20f;
    case POT_LOOP_DANGER: return 1.20f;
    case POT_LOOP_MIST: return 1.30f;
    case POT_LOOP_SINK: return 1.20f;
    case POT_LOOP_SLIDE: return 1.10f;
    case POT_LOOP_WIND: return 1.00f;
    case POT_LOOP_HOOVES: return 1.35f;
    case POT_LOOP_NOTE: return 1.30f;
    case POT_LOOP_CRAWL: return 1.45f;
    case POT_LOOP_FUSE: return 1.25f;
    default: return 1.0f;
    }
}

void pot_synth_init(PotSynth *s) {
    memset(s, 0, sizeof *s);
    s->enabled = 1;
    s->audio_layer_on = 1;
    s->audio_gain = 0.62f;
    s->fx_gain = 1.0f;
    s->audio.rng = 0x13579BDFu;
    for (int c = 0; c < 2; c++) {
        bq_lowpass(&s->audio.lp_lo[c], 140.0f, 0.707f);
        bq_bandpass(&s->audio.bp_mid[c], 465.0f, 0.60f);
        bq_highpass(&s->audio.hp_hi[c], 1800.0f, 0.707f);
        bq_lowpass(&s->audio.lp_uw[c], 55.0f, 0.707f);
    }
    for (int i = 0; i < POT_LOOP_COUNT; i++) s->loops[i].rng = 0x2468ACE1u + (uint32_t)i * 0x9E3779B9u;
    for (int i = 0; i < POT_FX_COUNT; i++) s->habit_att[i] = 1.0f;
}

void pot_synth_reset(PotSynth *s) {
    const int en = s->enabled, al = s->audio_layer_on;
    pot_synth_init(s);
    s->enabled = en;
    s->audio_layer_on = al;
}

void pot_audio_push_s16(PotSynth *s, const int16_t *pcm, int frames, int channels) {
    if (!s || !s->enabled || !s->audio_layer_on || !pcm || frames <= 0 || channels < 1) return;
    PotAudioLayer *a = &s->audio;
    uint32_t w = __atomic_load_n(&a->w, __ATOMIC_RELAXED);
    const uint32_t r = __atomic_load_n(&a->r, __ATOMIC_ACQUIRE);
    const float inv = 1.0f / 32768.0f;
    for (int i = 0; i < frames; i++) {
        if (w - r >= POT_AUDIO_RING) break;
        float l = 0.0f, rv = 0.0f;
        if (channels == 1) {
            l = rv = (float)pcm[i] * inv;
        } else if (channels == 2) {
            l = (float)pcm[i * 2] * inv;
            rv = (float)pcm[i * 2 + 1] * inv;
        } else {
            /* 5.1 / 6ch: FL, FR, FC, LFE, BL, BR */
            const float fl = (float)pcm[i * channels + 0] * inv;
            const float fr = (float)pcm[i * channels + 1] * inv;
            const float fc = (float)pcm[i * channels + 2] * inv * 0.707f;
            const float lfe = channels >= 4 ? (float)pcm[i * channels + 3] * inv * 0.90f : 0.0f;
            const float bl = channels >= 6 ? (float)pcm[i * channels + 4] * inv * 0.50f : 0.0f;
            const float br = channels >= 6 ? (float)pcm[i * channels + 5] * inv * 0.50f : 0.0f;
            l = (fl + fc + lfe + bl) * 0.65f;
            rv = (fr + fc + lfe + br) * 0.65f;
        }
        a->ring_l[w & (POT_AUDIO_RING - 1)] = l;
        a->ring_r[w & (POT_AUDIO_RING - 1)] = rv;
        w++;
    }
    __atomic_store_n(&a->w, w, __ATOMIC_RELEASE);
}

void pot_loop_set(PotSynth *s, PotLoopId id, float level, float param, float pan) {
    if (!s || id < 0 || id >= POT_LOOP_COUNT) return;
    s->loops[id].target = pot_clampf(level, 0.0f, 1.0f);
    s->loops[id].param = param;
    s->loops[id].pan = pot_clampf(pan, -1.0f, 1.0f);
}

void pot_loops_clear(PotSynth *s) {
    if (!s) return;
    for (int i = 0; i < POT_LOOP_COUNT; i++) s->loops[i].target = 0.0f;
}

static PotVoice *alloc_voice(PotSynth *s) {
    PotVoice *best = &s->voices[0];
    float best_rem = 2.0f;
    for (int i = 0; i < POT_MAX_VOICES; i++) {
        if (!s->voices[i].active) return &s->voices[i];
        const float rem = s->voices[i].len > 0 ? (float)(s->voices[i].len - s->voices[i].pos) / (float)s->voices[i].len : 0.0f;
        if (rem < best_rem) best_rem = rem, best = &s->voices[i];
    }
    return best;
}

static void mat_mod(PotMaterial mat, float *hz_mul, float *noise_add, float *decay_mul) {
    switch (mat) {
    case POT_MAT_STONE:  *hz_mul = 1.25f; *noise_add = 0.20f; *decay_mul = 1.35f; break;
    case POT_MAT_METAL:  *hz_mul = 1.65f; *noise_add = 0.10f; *decay_mul = 0.80f; break;
    case POT_MAT_WOOD:   *hz_mul = 1.05f; *noise_add = 0.15f; *decay_mul = 1.15f; break;
    case POT_MAT_GRASS:  *hz_mul = 0.82f; *noise_add = 0.25f; *decay_mul = 1.10f; break;
    case POT_MAT_SAND:   *hz_mul = 0.72f; *noise_add = 0.35f; *decay_mul = 0.90f; break;
    case POT_MAT_WATER:  *hz_mul = 0.78f; *noise_add = 0.45f; *decay_mul = 0.75f; break;
    case POT_MAT_ICE:    *hz_mul = 1.50f; *noise_add = 0.18f; *decay_mul = 1.20f; break;
    case POT_MAT_CARPET: *hz_mul = 0.65f; *noise_add = 0.10f; *decay_mul = 1.40f; break;
    case POT_MAT_LAVA:   *hz_mul = 0.60f; *noise_add = 0.30f; *decay_mul = 0.65f; break;
    default:             *hz_mul = 1.00f; *noise_add = 0.00f; *decay_mul = 1.00f; break;
    }
}

void pot_fx_play(PotSynth *s, PotFxId id, float strength, float pan, PotMaterial mat, int64_t now_ms) {
    if (!s || !s->enabled || id <= POT_FX_NONE || id >= POT_FX_COUNT) return;
    strength = pot_clampf(strength, 0.05f, 1.5f);
    pan = pot_clampf(pan, -1.0f, 1.0f);

    /* Habituation: repeating the exact same effect rapidly slightly attenuates down to 0.60x */
    const int64_t dt = now_ms - s->last_fx_ms[id];
    if (s->last_fx_ms[id] > 0 && dt >= 0 && dt < 900) {
        s->habit_att[id] = fmaxf(0.60f, s->habit_att[id] * 0.88f);
    } else {
        s->habit_att[id] = fminf(1.0f, s->habit_att[id] + 0.25f);
    }
    s->last_fx_ms[id] = now_ms;

    const float body_rate = s->is_child ? 1.15f : 1.0f;
    const float body_wt = s->is_child ? 0.86f : 1.0f;
    const float tune = pot_fx_tuning(id);

    PotVoice *v = alloc_voice(s);
    memset(v, 0, sizeof *v);
    v->active = 1;
    v->id = id;
    v->rng = ((uint32_t)(now_ms * 2654435761ull) ^ ((uint32_t)id * 0x9E3779B9u)) | 1u;
    v->pan0 = v->pan1 = pan;
    v->attack_s = 0.003f;

    float dur = 0.08f, amp = 0.30f;
    float f0 = 140.0f, f1 = 90.0f, f2 = 0.0f, f2e = 0.0f, hmix = 0.0f, nmix = 0.0f, dec = 18.0f;
    float spk_mix = 0.0f, spk_hz = 0.0f;
    float dbl_at = 0.0f, dbl_amp = 0.0f;

    switch (id) {
    /* ---- Melee & Combat ---- */
    case POT_FX_SWING:
        dur = 0.105f; amp = 0.28f * body_wt; f0 = 195.0f * body_rate; f1 = 88.0f * body_rate;
        f2 = 340.0f * body_rate; f2e = 175.0f; hmix = 0.30f; nmix = 0.22f; dec = 15.0f;
        v->pan0 = pan >= 0.0f ? -0.75f : 0.75f; v->pan1 = -v->pan0;
        v->attack_s = 0.008f;
        break;
    case POT_FX_SWING_HEAVY:
        dur = 0.165f; amp = 0.44f; f0 = 125.0f; f1 = 52.0f;
        f2 = 220.0f; f2e = 95.0f; hmix = 0.35f; nmix = 0.26f; dec = 10.0f;
        v->pan0 = -0.85f; v->pan1 = 0.85f; v->attack_s = 0.012f;
        break;
    case POT_FX_BLADE_RING:
        dur = 0.180f; amp = 0.20f; f0 = 310.0f; f1 = 290.0f;
        f2 = 520.0f; f2e = 490.0f; hmix = 0.40f; dec = 11.0f;
        spk_mix = 0.10f; spk_hz = 1380.0f;
        break;
    case POT_FX_SPIN_RELEASE:
        dur = 0.320f; amp = 0.52f; f0 = 180.0f; f1 = 68.0f;
        f2 = 310.0f; f2e = 140.0f; hmix = 0.35f; nmix = 0.28f; dec = 6.5f;
        v->pan0 = -1.0f; v->pan1 = 1.0f; dbl_at = 0.45f; dbl_amp = 0.80f;
        break;
    case POT_FX_THRUST:
        dur = 0.095f; amp = 0.34f; f0 = 210.0f; f1 = 95.0f;
        nmix = 0.20f; dec = 20.0f; v->attack_s = 0.004f;
        break;
    case POT_FX_SLAM:
        dur = 0.240f; amp = 0.62f; f0 = 92.0f; f1 = 36.0f;
        f2 = 175.0f; f2e = 65.0f; hmix = 0.35f; nmix = 0.32f; dec = 9.0f;
        break;
    case POT_FX_HAMMER:
        dur = 0.280f; amp = 0.72f; f0 = 78.0f; f1 = 30.0f;
        f2 = 150.0f; f2e = 48.0f; hmix = 0.45f; nmix = 0.35f; dec = 7.5f;
        dbl_at = 0.25f; dbl_amp = 0.55f;
        break;
    case POT_FX_SWORD_DRAW:
        dur = 0.120f; amp = 0.24f; f0 = 240.0f; f1 = 370.0f;
        f2 = 135.0f; f2e = 195.0f; hmix = 0.30f; nmix = 0.18f; dec = 16.0f;
        v->pan0 = -0.45f; v->pan1 = 0.65f; spk_mix = 0.09f; spk_hz = 1650.0f;
        break;
    case POT_FX_SHEATHE:
        dur = 0.090f; amp = 0.20f; f0 = 280.0f; f1 = 120.0f;
        nmix = 0.15f; dec = 22.0f; dbl_at = 0.55f; dbl_amp = 0.70f;
        v->pan0 = 0.55f; v->pan1 = -0.45f;
        break;
    case POT_FX_SHIELD_BLOCK:
        dur = 0.140f; amp = 0.52f; f0 = 135.0f; f1 = 62.0f;
        f2 = 290.0f; f2e = 180.0f; hmix = 0.40f; nmix = 0.22f; dec = 14.0f;
        v->pan0 = v->pan1 = -0.55f + pan * 0.35f;
        break;
    case POT_FX_PERFECT:
        dur = 0.200f; amp = 0.58f; f0 = 190.0f; f1 = 90.0f;
        f2 = 420.0f; f2e = 340.0f; hmix = 0.50f; dec = 10.0f;
        dbl_at = 0.22f; dbl_amp = 0.85f; spk_mix = 0.12f; spk_hz = 1820.0f;
        break;
    case POT_FX_REPELLED:
        dur = 0.130f; amp = 0.46f; f0 = 260.0f; f1 = 135.0f;
        f2 = 420.0f; f2e = 260.0f; hmix = 0.45f; dec = 16.0f;
        break;
    case POT_FX_GUARD_BREAK:
        dur = 0.260f; amp = 0.64f; f0 = 110.0f; f1 = 38.0f;
        nmix = 0.45f; dec = 8.0f; dbl_at = 0.30f; dbl_amp = 0.70f;
        break;
    case POT_FX_LOCK_ON:
        dur = 0.045f; amp = 0.20f; f0 = 260.0f; f1 = 340.0f; dec = 34.0f;
        break;
    case POT_FX_ENEMY_HIT:
        dur = 0.115f; amp = 0.46f; f0 = 155.0f; f1 = 68.0f;
        f2 = 270.0f; f2e = 130.0f; hmix = 0.35f; nmix = 0.25f; dec = 17.0f;
        break;
    case POT_FX_FINISHER:
        dur = 0.280f; amp = 0.68f; f0 = 120.0f; f1 = 40.0f;
        f2 = 280.0f; f2e = 90.0f; hmix = 0.45f; nmix = 0.35f; dec = 7.5f;
        dbl_at = 0.28f; dbl_amp = 0.75f;
        break;

    /* ---- Enemy Kill Families ---- */
    case POT_FX_KILL_POP:
        dur = 0.160f; amp = 0.45f; f0 = 180.0f; f1 = 55.0f; nmix = 0.30f; dec = 13.0f;
        dbl_at = 0.38f; dbl_amp = 0.70f; break;
    case POT_FX_KILL_CRUNCH:
        dur = 0.190f; amp = 0.50f; f0 = 140.0f; f1 = 52.0f; nmix = 0.50f; dec = 11.0f; break;
    case POT_FX_KILL_BONES:
        dur = 0.210f; amp = 0.42f; f0 = 260.0f; f1 = 110.0f; nmix = 0.40f; dec = 12.0f;
        dbl_at = 0.30f; dbl_amp = 0.75f; break;
    case POT_FX_KILL_ARMOR:
        dur = 0.250f; amp = 0.56f; f0 = 115.0f; f1 = 42.0f; f2 = 340.0f; f2e = 190.0f; hmix = 0.45f; dec = 8.5f; break;
    case POT_FX_KILL_SQUISH:
        dur = 0.150f; amp = 0.38f; f0 = 95.0f; f1 = 48.0f; nmix = 0.25f; dec = 14.0f; break;
    case POT_FX_KILL_GHOST:
        dur = 0.240f; amp = 0.34f; f0 = 240.0f; f1 = 120.0f; f2 = 360.0f; f2e = 200.0f; hmix = 0.40f; dec = 8.0f; break;
    case POT_FX_KILL_HEAVY:
        dur = 0.340f; amp = 0.72f; f0 = 78.0f; f1 = 30.0f; nmix = 0.35f; dec = 6.0f;
        dbl_at = 0.35f; dbl_amp = 0.65f; break;
    case POT_FX_KILL_FLAME:
        dur = 0.220f; amp = 0.44f; f0 = 125.0f; f1 = 62.0f; nmix = 0.48f; dec = 9.0f; break;
    case POT_FX_KILL_ICE:
        dur = 0.190f; amp = 0.42f; f0 = 330.0f; f1 = 170.0f; nmix = 0.35f; dec = 12.0f;
        dbl_at = 0.26f; dbl_amp = 0.80f; break;
    case POT_FX_KILL_ELECTRIC:
        dur = 0.180f; amp = 0.44f; f0 = 290.0f; f1 = 220.0f; nmix = 0.50f; dec = 13.0f; break;

    /* ---- Ranged: Slingshot, Bow, Hookshot & Items ---- */
    case POT_FX_NOCK:
        dur = 0.036f; amp = 0.18f; f0 = 230.0f; f1 = 310.0f; dec = 45.0f;
        v->pan0 = v->pan1 = 0.35f; spk_mix = 0.08f; spk_hz = 1100.0f;
        break;
    case POT_FX_DETENT:
        dur = 0.030f; amp = 0.22f; f0 = 295.0f; f1 = 220.0f; dec = 55.0f;
        v->pan0 = v->pan1 = 0.55f; spk_mix = 0.08f; spk_hz = 1480.0f;
        break;
    case POT_FX_AIM_TICK:
        dur = 0.024f; amp = 0.12f; f0 = 250.0f; f1 = 210.0f; dec = 60.0f;
        break;
    case POT_FX_BOW_RELEASE:
        dur = 0.140f; amp = 0.42f; f0 = 195.0f; f1 = 78.0f;
        f2 = 340.0f; f2e = 180.0f; hmix = 0.35f; nmix = 0.14f; dec = 14.0f;
        v->pan0 = 0.60f; v->pan1 = -0.35f; spk_mix = 0.08f; spk_hz = 740.0f;
        break;
    case POT_FX_SLING_RELEASE:
        /* Crisp elastic rubber snap (260 Hz twang + 110 Hz wooden Y-frame thump) */
        dur = 0.105f; amp = 0.34f; f0 = 260.0f; f1 = 110.0f;
        f2 = 115.0f; f2e = 75.0f; hmix = 0.40f; nmix = 0.12f; dec = 19.0f;
        v->pan0 = 0.45f; v->pan1 = -0.45f; spk_mix = 0.07f; spk_hz = 920.0f;
        break;
    case POT_FX_DRY_FIRE:
        dur = 0.045f; amp = 0.24f; f0 = 185.0f; f1 = 120.0f; nmix = 0.28f; dec = 42.0f;
        v->pan0 = v->pan1 = 0.50f; spk_mix = 0.11f; spk_hz = 620.0f;
        break;
    case POT_FX_HOOKSHOT_FIRE:
        dur = 0.125f; amp = 0.44f; f0 = 165.0f; f1 = 78.0f;
        f2 = 320.0f; f2e = 210.0f; hmix = 0.38f; nmix = 0.25f; dec = 15.0f;
        v->pan0 = 0.65f; v->pan1 = 0.20f;
        break;
    case POT_FX_HOOKSHOT_LATCH:
        dur = 0.110f; amp = 0.48f; f0 = 145.0f; f1 = 68.0f;
        f2 = 380.0f; f2e = 240.0f; hmix = 0.45f; dec = 18.0f;
        dbl_at = 0.25f; dbl_amp = 0.65f;
        break;
    case POT_FX_BOOMERANG:
        dur = 0.120f; amp = 0.30f; f0 = 200.0f; f1 = 135.0f; dec = 15.0f;
        v->pan0 = 0.70f; v->pan1 = -0.70f; break;
    case POT_FX_BOOMERANG_CATCH:
        dur = 0.075f; amp = 0.32f; f0 = 155.0f; f1 = 92.0f; dec = 24.0f;
        v->pan0 = v->pan1 = 0.40f; break;
    case POT_FX_BOMB_EXPLODE:
        dur = 0.380f; amp = 0.78f; f0 = 72.0f; f1 = 28.0f;
        f2 = 140.0f; f2e = 44.0f; hmix = 0.40f; nmix = 0.48f; dec = 5.5f;
        break;
    case POT_FX_NUT_FLASH:
        dur = 0.180f; amp = 0.44f; f0 = 290.0f; f1 = 110.0f; nmix = 0.35f; dec = 12.0f; break;
    case POT_FX_STICK_SNAP:
        dur = 0.085f; amp = 0.36f; f0 = 240.0f; f1 = 95.0f; nmix = 0.45f; dec = 24.0f; break;
    case POT_FX_CHU_ROLL:
        dur = 0.080f; amp = 0.24f; f0 = 175.0f; f1 = 130.0f; nmix = 0.25f; dec = 20.0f; break;
    case POT_FX_BOTTLE:
        dur = 0.095f; amp = 0.26f; f0 = 220.0f; f1 = 320.0f; dec = 20.0f;
        dbl_at = 0.42f; dbl_amp = 0.65f; break;
    case POT_FX_DIN_FIRE:
        dur = 0.360f; amp = 0.62f; f0 = 88.0f; f1 = 165.0f; nmix = 0.35f; dec = 5.5f; break;
    case POT_FX_NAYRU:
        dur = 0.260f; amp = 0.36f; f0 = 220.0f; f1 = 330.0f; f2 = 330.0f; f2e = 440.0f; hmix = 0.45f; dec = 7.5f; break;
    case POT_FX_FARORE:
        dur = 0.280f; amp = 0.38f; f0 = 170.0f; f1 = 290.0f; nmix = 0.22f; dec = 7.0f;
        v->pan0 = -0.80f; v->pan1 = 0.80f; break;
    case POT_FX_FISH_BITE:
        dur = 0.130f; amp = 0.44f; f0 = 135.0f; f1 = 80.0f; dec = 16.0f;
        dbl_at = 0.35f; dbl_amp = 0.85f; break;
    case POT_FX_FISH_CATCH:
        dur = 0.220f; amp = 0.46f; f0 = 140.0f; f1 = 220.0f; dec = 9.0f;
        dbl_at = 0.40f; dbl_amp = 0.75f; break;

    /* ---- Movement & Traversal ---- */
    case POT_FX_FOOTSTEP: {
        float hm, na, dm; mat_mod(mat, &hm, &na, &dm);
        dur = 0.042f; amp = 0.13f * body_wt; f0 = 115.0f * hm * body_rate; f1 = 68.0f * hm;
        nmix = 0.12f + na * 0.45f; dec = 36.0f * dm;
        break;
    }
    case POT_FX_BOOTS_CLUNK:
        dur = 0.085f; amp = 0.36f; f0 = 88.0f; f1 = 44.0f; f2 = 210.0f; f2e = 130.0f; hmix = 0.35f; dec = 20.0f; break;
    case POT_FX_JUMP:
        dur = 0.085f; amp = 0.24f * body_wt; f0 = 95.0f * body_rate; f1 = 155.0f * body_rate; dec = 20.0f; break;
    case POT_FX_FLIP:
        dur = 0.120f; amp = 0.28f; f0 = 130.0f; f1 = 195.0f; dec = 15.0f;
        v->pan0 = -0.60f; v->pan1 = 0.60f; break;
    case POT_FX_LAND: {
        float hm, na, dm; mat_mod(mat, &hm, &na, &dm);
        dur = 0.125f; amp = 0.38f * body_wt; f0 = 95.0f * hm; f1 = 44.0f * hm;
        nmix = 0.18f + na * 0.50f; dec = 15.0f * dm;
        break;
    }
    case POT_FX_ROLL: {
        float hm, na, dm; mat_mod(mat, &hm, &na, &dm);
        dur = 0.145f; amp = 0.30f * body_wt; f0 = 105.0f * hm; f1 = 58.0f * hm;
        nmix = 0.20f + na * 0.40f; dec = 13.0f * dm;
        v->pan0 = -0.55f; v->pan1 = 0.55f; break;
    }
    case POT_FX_GRIP:
        dur = 0.048f; amp = 0.20f; f0 = 175.0f; f1 = 105.0f; nmix = 0.22f; dec = 34.0f; break;
    case POT_FX_SPLASH:
        dur = 0.190f; amp = 0.36f; f0 = 115.0f; f1 = 55.0f; nmix = 0.55f; dec = 10.0f; break;
    case POT_FX_PUDDLE:
        dur = 0.065f; amp = 0.18f; f0 = 135.0f; f1 = 80.0f; nmix = 0.40f; dec = 25.0f; break;
    case POT_FX_LIFT:
        dur = 0.120f; amp = 0.34f; f0 = 76.0f; f1 = 122.0f; dec = 14.0f; break;
    case POT_FX_THROW:
        dur = 0.110f; amp = 0.36f; f0 = 155.0f; f1 = 78.0f; nmix = 0.18f; dec = 18.0f; break;
    case POT_FX_PUT:
        dur = 0.070f; amp = 0.24f; f0 = 110.0f; f1 = 62.0f; dec = 26.0f; break;
    case POT_FX_DOOR_OPEN:
        dur = 0.220f; amp = 0.36f; f0 = 86.0f; f1 = 56.0f; nmix = 0.25f; dec = 8.5f; break;
    case POT_FX_UNLOCK:
        dur = 0.095f; amp = 0.28f; f0 = 240.0f; f1 = 310.0f; dec = 22.0f;
        dbl_at = 0.42f; dbl_amp = 0.85f; spk_mix = 0.10f; spk_hz = 1320.0f; break;
    case POT_FX_SPUR:
        dur = 0.105f; amp = 0.34f; f0 = 120.0f; f1 = 72.0f; dec = 18.0f;
        dbl_at = 0.40f; dbl_amp = 0.70f; break;
    case POT_FX_AIR_GASP:
        dur = 0.140f; amp = 0.28f; f0 = 110.0f; f1 = 190.0f; nmix = 0.30f; dec = 13.0f; break;

    /* ---- Player Status, Pickups & World ---- */
    case POT_FX_HIT:
        dur = 0.210f; amp = 0.64f; f0 = 108.0f; f1 = 38.0f;
        f2 = 220.0f; f2e = 80.0f; hmix = 0.35f; nmix = 0.35f; dec = 9.5f;
        break;
    case POT_FX_HEAL:
        dur = 0.190f; amp = 0.26f; f0 = 180.0f; f1 = 290.0f; f2 = 270.0f; f2e = 410.0f; hmix = 0.35f; dec = 10.0f;
        dbl_at = 0.45f; dbl_amp = 0.70f; break;
    case POT_FX_HEARTBEAT:
        dur = 0.240f; amp = 0.28f; f0 = 62.0f; f1 = 44.0f; dec = 18.0f;
        dbl_at = 0.36f; dbl_amp = 0.72f; v->pan0 = v->pan1 = -0.30f; break;
    case POT_FX_STAGGER:
        dur = 0.160f; amp = 0.42f; f0 = 96.0f; f1 = 48.0f; nmix = 0.28f; dec = 12.0f; break;
    case POT_FX_STRUGGLE:
        dur = 0.090f; amp = 0.32f; f0 = 140.0f; f1 = 90.0f; nmix = 0.25f; dec = 20.0f; break;
    case POT_FX_SHATTER:
        dur = 0.200f; amp = 0.46f; f0 = 290.0f; f1 = 120.0f; nmix = 0.55f; dec = 11.0f; break;
    case POT_FX_HEAT_PULSE:
        dur = 0.260f; amp = 0.24f; f0 = 72.0f; f1 = 56.0f; dec = 7.5f; break;
    case POT_FX_TELEGRAPH:
        dur = 0.120f; amp = 0.28f; f0 = 130.0f; f1 = 195.0f; dec = 16.0f; break;
    case POT_FX_ALERT:
        dur = 0.075f; amp = 0.24f; f0 = 280.0f; f1 = 360.0f; dec = 26.0f; break;
    case POT_FX_APPEAR:
        dur = 0.220f; amp = 0.36f; f0 = 84.0f; f1 = 150.0f; nmix = 0.20f; dec = 8.5f; break;
    case POT_FX_STUN:
        dur = 0.150f; amp = 0.34f; f0 = 220.0f; f1 = 175.0f; nmix = 0.30f; dec = 13.0f; break;
    case POT_FX_BLOCKED:
        dur = 0.085f; amp = 0.32f; f0 = 190.0f; f1 = 105.0f; dec = 22.0f; break;
    case POT_FX_COIN:
        dur = 0.065f; amp = 0.20f; f0 = 260.0f; f1 = 390.0f; dec = 28.0f; break;
    case POT_FX_COIN_SPEND:
        dur = 0.055f; amp = 0.18f; f0 = 310.0f; f1 = 210.0f; dec = 32.0f; break;
    case POT_FX_AMMO_GET:
        dur = 0.060f; amp = 0.20f; f0 = 210.0f; f1 = 290.0f; dec = 30.0f; break;
    case POT_FX_MAGIC_USE:
        dur = 0.110f; amp = 0.24f; f0 = 240.0f; f1 = 170.0f; hmix = 0.30f; f2 = 360.0f; f2e = 260.0f; dec = 16.0f; break;
    case POT_FX_MAGIC_FILL:
        dur = 0.140f; amp = 0.26f; f0 = 190.0f; f1 = 310.0f; hmix = 0.30f; f2 = 280.0f; f2e = 440.0f; dec = 13.0f; break;
    case POT_FX_KEY_GET:
        dur = 0.140f; amp = 0.30f; f0 = 250.0f; f1 = 370.0f; dec = 15.0f;
        dbl_at = 0.38f; dbl_amp = 0.85f; break;
    case POT_FX_MAP_GET:
        dur = 0.095f; amp = 0.22f; f0 = 180.0f; f1 = 230.0f; nmix = 0.30f; dec = 18.0f; break;
    case POT_FX_TOKEN:
        dur = 0.170f; amp = 0.34f; f0 = 240.0f; f1 = 360.0f; f2 = 360.0f; f2e = 480.0f; hmix = 0.40f; dec = 12.0f;
        dbl_at = 0.40f; dbl_amp = 0.80f; break;
    case POT_FX_TREASURE:
        dur = 0.340f; amp = 0.46f; f0 = 140.0f; f1 = 280.0f; f2 = 280.0f; f2e = 420.0f; hmix = 0.45f; dec = 5.5f;
        dbl_at = 0.45f; dbl_amp = 0.90f; break;
    case POT_FX_SONG_GET:
        dur = 0.320f; amp = 0.38f; f0 = 190.0f; f1 = 340.0f; f2 = 285.0f; f2e = 510.0f; hmix = 0.40f; dec = 6.0f; break;
    case POT_FX_SPARKLE:
        dur = 0.090f; amp = 0.18f; f0 = 320.0f; f1 = 440.0f; dec = 22.0f; break;
    case POT_FX_ARRIVE:
        dur = 0.180f; amp = 0.32f; f0 = 90.0f; f1 = 155.0f; dec = 10.0f; break;
    case POT_FX_SUNRISE:
        dur = 0.280f; amp = 0.22f; f0 = 95.0f; f1 = 185.0f; dec = 6.5f; break;
    case POT_FX_NIGHTFALL:
        dur = 0.280f; amp = 0.22f; f0 = 155.0f; f1 = 78.0f; dec = 6.5f; break;
    case POT_FX_PING:
        dur = 0.075f; amp = 0.20f; f0 = 310.0f; f1 = 280.0f; dec = 24.0f; break;
    case POT_FX_TIME_SHIFT:
        dur = 0.420f; amp = 0.56f; f0 = 80.0f; f1 = 240.0f; f2 = 160.0f; f2e = 360.0f; hmix = 0.45f; dec = 4.5f;
        v->pan0 = -0.90f; v->pan1 = 0.90f; break;

    /* ---- Ocarina & UI ---- */
    case POT_FX_NOTE_ON:
        dur = 0.055f; amp = 0.16f; f0 = 240.0f; f1 = 260.0f; dec = 30.0f; break;
    case POT_FX_CHIME:
        dur = 0.160f; amp = 0.24f; f0 = 280.0f; f1 = 360.0f; f2 = 420.0f; f2e = 540.0f; hmix = 0.40f; dec = 12.0f; break;
    case POT_FX_EQUIP_SWORD:
        dur = 0.095f; amp = 0.24f; f0 = 260.0f; f1 = 360.0f; dec = 20.0f; break;
    case POT_FX_EQUIP_SHIELD_WOOD:
        dur = 0.080f; amp = 0.22f; f0 = 145.0f; f1 = 92.0f; nmix = 0.18f; dec = 22.0f; break;
    case POT_FX_EQUIP_SHIELD_METAL:
        dur = 0.105f; amp = 0.28f; f0 = 195.0f; f1 = 145.0f; f2 = 360.0f; f2e = 280.0f; hmix = 0.40f; dec = 18.0f; break;
    case POT_FX_EQUIP_CLOTH:
        dur = 0.075f; amp = 0.16f; f0 = 110.0f; f1 = 80.0f; nmix = 0.35f; dec = 22.0f; break;
    case POT_FX_EQUIP_HEAVY:
        dur = 0.140f; amp = 0.40f; f0 = 76.0f; f1 = 42.0f; dec = 14.0f; break;
    case POT_FX_EQUIP_HOVER:
        dur = 0.130f; amp = 0.22f; f0 = 200.0f; f1 = 320.0f; dec = 15.0f; break;
    case POT_FX_ITEM_TICK:
        dur = 0.024f; amp = 0.14f; f0 = 260.0f; f1 = 220.0f; dec = 65.0f; break;
    case POT_FX_MENU_OPEN:
        dur = 0.060f; amp = 0.16f; f0 = 175.0f; f1 = 260.0f; dec = 28.0f; break;
    case POT_FX_MENU_CLOSE:
        dur = 0.055f; amp = 0.15f; f0 = 240.0f; f1 = 150.0f; dec = 30.0f; break;
    case POT_FX_MENU_TICK:
        dur = 0.018f; amp = 0.11f; f0 = 280.0f; f1 = 240.0f; dec = 85.0f; break;
    case POT_FX_MENU_CONFIRM:
        dur = 0.045f; amp = 0.16f; f0 = 220.0f; f1 = 320.0f; dec = 38.0f; break;
    case POT_FX_MENU_BACK:
        dur = 0.042f; amp = 0.14f; f0 = 260.0f; f1 = 170.0f; dec = 40.0f; break;
    case POT_FX_PAGE_FLIP:
        dur = 0.050f; amp = 0.14f; f0 = 190.0f; f1 = 250.0f; nmix = 0.25f; dec = 32.0f;
        v->pan0 = -0.50f; v->pan1 = 0.50f; break;
    case POT_FX_TEXT_TICK:
        dur = 0.014f; amp = 0.08f; f0 = 310.0f; f1 = 270.0f; dec = 100.0f; break;
    default:
        v->active = 0;
        return;
    }

    v->len = (int)(dur * (float)POT_RATE);
    if (v->len < 64) v->len = 64;
    v->amp = amp * strength * tune * s->habit_att[id];
    v->f0 = f0; v->f1 = f1;
    v->f2 = f2; v->f2_end = f2e;
    v->harm_mix = hmix; v->noise_mix = nmix;
    v->decay = dec;
    v->double_at = dbl_at; v->double_amp = dbl_amp;
    v->spk_mix = spk_mix; v->spk_hz = spk_hz;
}

static void render_audio_layer(PotSynth *s, float *out_l, float *out_r, int frames) {
    PotAudioLayer *a = &s->audio;
    const uint32_t w = __atomic_load_n(&a->w, __ATOMIC_ACQUIRE);
    uint32_t r = __atomic_load_n(&a->r, __ATOMIC_RELAXED);
    const uint32_t avail = w - r;
    if (avail > POT_AUDIO_RING - 256) r = w - 256; /* stay fresh if consumer paused */

    const float att_m = 1.0f - expf(-1.0f / (0.008f * (float)POT_RATE));
    const float rel_m = 1.0f - expf(-1.0f / (0.040f * (float)POT_RATE));
    const float att_h = 1.0f - expf(-1.0f / (0.003f * (float)POT_RATE));
    const float rel_h = 1.0f - expf(-1.0f / (0.025f * (float)POT_RATE));
    const float k_fast = 1.0f - expf(-1.0f / (0.010f * (float)POT_RATE));
    const float k_slow = 1.0f - expf(-1.0f / (0.450f * (float)POT_RATE));
    const float k_gate = 1.0f - expf(-1.0f / (0.025f * (float)POT_RATE));
    const float k_hush = 1.0f - expf(-1.0f / (0.060f * (float)POT_RATE));
    const float g = s->audio_gain;

    float pk_lo = 0.0f, pk_l = 0.0f, pk_r = 0.0f;

    for (int i = 0; i < frames; i++) {
        float in[2] = {0.0f, 0.0f};
        if (r != w) {
            in[0] = a->ring_l[r & (POT_AUDIO_RING - 1)];
            in[1] = a->ring_r[r & (POT_AUDIO_RING - 1)];
            r++;
        }
        a->hush_env += (s->hush_target - a->hush_env) * k_hush;
        const float hush_mul = 1.0f - 0.85f * a->hush_env;
        float lr[2] = {0.0f, 0.0f};

        for (int c = 0; c < 2; c++) {
            const float x = in[c];
            const float lo = bq_step(&a->lp_lo[c], x);
            const float mid = bq_step(&a->bp_mid[c], x);
            const float hi = bq_step(&a->hp_hi[c], x);

            const float am = fabsf(mid), ah = fabsf(hi), ax = fabsf(x);
            a->env_mid[c] += (am - a->env_mid[c]) * (am > a->env_mid[c] ? att_m : rel_m);
            a->env_hi[c] += (ah - a->env_hi[c]) * (ah > a->env_hi[c] ? att_h : rel_h);

            /* Onset gate: suppresses flat background music beds, passes transient hits & world Foley */
            a->fast_env[c] += (ax - a->fast_env[c]) * k_fast;
            a->slow_env[c] += (ax - a->slow_env[c]) * k_slow;
            const float ratio = a->fast_env[c] / (a->slow_env[c] + 0.006f);
            const float want_g = pot_clampf((ratio - 1.12f) * 1.40f, 0.06f, 1.0f);
            a->gate[c] += (want_g - a->gate[c]) * k_gate;

            a->ph_mid[c] += 95.0f / (float)POT_RATE;
            if (a->ph_mid[c] >= 1.0f) a->ph_mid[c] -= 1.0f;
            a->ph_hi1[c] += 190.0f / (float)POT_RATE;
            if (a->ph_hi1[c] >= 1.0f) a->ph_hi1[c] -= 1.0f;
            a->ph_hi2[c] += 330.0f / (float)POT_RATE;
            if (a->ph_hi2[c] >= 1.0f) a->ph_hi2[c] -= 1.0f;

            const float n = pot_rand_bi(&a->rng);
            const float mid_w = a->env_mid[c] * sinf(POT_TAU * a->ph_mid[c]) * 0.75f;
            const float hi_w = a->env_hi[c] * (0.55f * sinf(POT_TAU * a->ph_hi1[c]) +
                                               0.30f * sinf(POT_TAU * a->ph_hi2[c]) + 0.15f * n) * 0.55f;

            float sig = (lo * 1.15f + mid_w + hi_w) * a->gate[c] * hush_mul * g;
            if (s->underwater) sig = bq_step(&a->lp_uw[c], sig * 1.25f);
            lr[c] = sig;

            if (fabsf(lo) * a->gate[c] > pk_lo) pk_lo = fabsf(lo) * a->gate[c];
        }
        if (fabsf(lr[0]) > pk_l) pk_l = fabsf(lr[0]);
        if (fabsf(lr[1]) > pk_r) pk_r = fabsf(lr[1]);
        out_l[i] += lr[0];
        out_r[i] += lr[1];
    }
    __atomic_store_n(&a->r, r, __ATOMIC_RELEASE);
    a->low_impact = a->low_impact * 0.7f + pot_clampf(pk_lo * 2.4f, 0.0f, 1.0f) * 0.3f;
    a->impact_l = a->impact_l * 0.7f + pot_clampf(pk_l * 2.2f, 0.0f, 1.0f) * 0.3f;
    a->impact_r = a->impact_r * 0.7f + pot_clampf(pk_r * 2.2f, 0.0f, 1.0f) * 0.3f;
}

static void render_loops(PotSynth *s, float *out_l, float *out_r, int frames) {
    const float k_lvl = 1.0f - expf(-1.0f / (0.035f * (float)POT_RATE));
    const float dt = 1.0f / (float)POT_RATE;

    for (int id = 0; id < POT_LOOP_COUNT; id++) {
        PotLoopState *lp = &s->loops[id];
        if (lp->target <= 0.0005f && lp->level <= 0.0005f) {
            lp->level = 0.0f;
            continue;
        }
        const float tune = pot_loop_tuning((PotLoopId)id);
        const float p = pot_clampf(lp->param, 0.0f, 1.0f);
        const float lg = pot_clampf(0.5f * (1.0f - lp->pan), 0.15f, 1.0f);
        const float rg = pot_clampf(0.5f * (1.0f + lp->pan), 0.15f, 1.0f);

        for (int i = 0; i < frames; i++) {
            lp->level += (lp->target - lp->level) * k_lvl;
            if (lp->level < 0.0003f && lp->target == 0.0f) { lp->level = 0.0f; break; }
            float w = 0.0f;
            float l_w = 0.0f, r_w = 0.0f;
            int stereo_custom = 0;

            switch ((PotLoopId)id) {
            case POT_LOOP_BOW_CREAK: {
                /* Bowstring fibre creak proportional to R2 pull tension (95..150 Hz) */
                const float hz = 95.0f + 55.0f * p;
                lp->ph1 += (double)hz * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += (double)(11.0f + 14.0f * p) * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                const float pulse = 0.35f + 0.65f * fmaxf(0.0f, sinf(POT_TAU * (float)lp->ph2));
                w = sinf(POT_TAU * (float)lp->ph1) * pulse * (0.06f + 0.14f * p);
                break;
            }
            case POT_LOOP_SLING_CREAK: {
                /* Slingshot elastic rubber creak: lighter, snappier than bow (140..200 Hz) */
                const float hz = 140.0f + 60.0f * p;
                lp->ph1 += (double)hz * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += (double)(15.0f + 16.0f * p) * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                const float pulse = 0.30f + 0.70f * fmaxf(0.0f, sinf(POT_TAU * (float)lp->ph2));
                w = sinf(POT_TAU * (float)lp->ph1) * pulse * (0.05f + 0.11f * p);
                break;
            }
            case POT_LOOP_SPIN_CHARGE: {
                /* Swirling sword spin charge rotating between L and R */
                const float hz = 65.0f + 100.0f * p;
                lp->ph1 += (double)hz * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += (double)(3.5f + 7.5f * p) * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                const float base = sinf(POT_TAU * (float)lp->ph1) * (0.10f + 0.24f * p);
                const float pan_s = sinf(POT_TAU * (float)lp->ph2);
                l_w = base * (0.55f - 0.40f * pan_s);
                r_w = base * (0.55f + 0.40f * pan_s);
                stereo_custom = 1;
                break;
            }
            case POT_LOOP_HOOK_CHAIN: {
                /* Rapid metallic chain links rattling while extending/retracting */
                lp->ph1 += 28.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += 245.0 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                const float env = lp->ph1 < 0.28 ? 1.0f : 0.10f;
                w = (sinf(POT_TAU * (float)lp->ph2) * 0.75f + pot_rand_bi(&lp->rng) * 0.25f) * env * 0.26f;
                break;
            }
            case POT_LOOP_FISH_LINE: {
                /* Taut line hum + irregular fish thrash */
                const float hz = 85.0f + 95.0f * p;
                lp->ph1 += (double)hz * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += (double)(6.0f + 14.0f * p) * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                const float mod = 0.4f + 0.6f * fabsf(sinf(POT_TAU * (float)lp->ph2));
                w = sinf(POT_TAU * (float)lp->ph1) * mod * (0.12f + 0.24f * p);
                break;
            }
            case POT_LOOP_SWIM:
                lp->ph1 += 62.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += (1.8 + 1.5 * p) * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.7f + pot_rand_bi(&lp->rng) * 0.3f) *
                    (0.35f + 0.65f * fmaxf(0.0f, sinf(POT_TAU * (float)lp->ph2))) * 0.16f;
                break;
            case POT_LOOP_UNDERWATER:
                lp->ph1 += 44.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = sinf(POT_TAU * (float)lp->ph1) * 0.08f;
                break;
            case POT_LOOP_RAIN: {
                /* Sparse fine raindrop patters alternating randomly left/right */
                lp->sub_timer -= dt;
                if (lp->sub_timer <= 0.0f) {
                    lp->sub_timer = 0.018f + 0.055f * (0.5f + 0.5f * pot_rand_bi(&lp->rng)) * (1.2f - 0.6f * p);
                    lp->ph2 = 1.0;
                    lp->side = pot_rand_bi(&lp->rng);
                }
                lp->ph1 += 290.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = sinf(POT_TAU * (float)lp->ph1) * (float)lp->ph2 * 0.13f;
                lp->ph2 *= 0.992;
                l_w = w * pot_clampf(0.5f * (1.0f - lp->side), 0.15f, 1.0f);
                r_w = w * pot_clampf(0.5f * (1.0f + lp->side), 0.15f, 1.0f);
                stereo_custom = 1;
                break;
            }
            case POT_LOOP_FALL_WIND:
                lp->ph1 += (55.0 + 45.0 * p) * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.45f + pot_rand_bi(&lp->rng) * 0.55f) * (0.08f + 0.22f * p);
                break;
            case POT_LOOP_BURN:
                lp->ph1 += 105.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += 19.0 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.5f + pot_rand_bi(&lp->rng) * 0.5f) *
                    (0.5f + 0.5f * sinf(POT_TAU * (float)lp->ph2)) * 0.26f;
                break;
            case POT_LOOP_SHOCK:
                lp->ph1 += 220.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += 32.0 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) > 0.0f ? 0.6f : -0.6f) *
                    (lp->ph2 < 0.5 ? 1.0f : 0.35f) * 0.28f;
                break;
            case POT_LOOP_FROZEN:
                lp->ph1 += 265.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += 12.0 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = sinf(POT_TAU * (float)lp->ph1) * (0.3f + 0.7f * fabsf(sinf(POT_TAU * (float)lp->ph2))) * 0.16f;
                break;
            case POT_LOOP_SQUEEZE:
                lp->ph1 += 54.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += 2.2 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = sinf(POT_TAU * (float)lp->ph1) * (0.45f + 0.55f * sinf(POT_TAU * (float)lp->ph2)) * 0.30f;
                break;
            case POT_LOOP_STRAIN:
                lp->ph1 += 68.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.7f + pot_rand_bi(&lp->rng) * 0.3f) * 0.18f;
                break;
            case POT_LOOP_GRIND:
                lp->ph1 += 78.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.55f + pot_rand_bi(&lp->rng) * 0.45f) * 0.24f;
                break;
            case POT_LOOP_QUAKE:
                lp->ph1 += 42.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += 68.0 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.65f + sinf(POT_TAU * (float)lp->ph2) * 0.25f +
                     pot_rand_bi(&lp->rng) * 0.15f) * (0.20f + 0.28f * p);
                break;
            case POT_LOOP_HOOVES: {
                /* Four-beat galloping hoof cadence alternating L/R */
                const float rate = 2.0f + 2.4f * p;
                lp->ph2 += (double)rate * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                lp->ph1 += 82.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                const double t = lp->ph2;
                float beat_l = (t < 0.12) ? (float)(1.0 - t / 0.12) : (t >= 0.48 && t < 0.60) ? (float)(1.0 - (t - 0.48) / 0.12) * 0.7f : 0.0f;
                float beat_r = (t >= 0.18 && t < 0.30) ? (float)(1.0 - (t - 0.18) / 0.12) : (t >= 0.66 && t < 0.78) ? (float)(1.0 - (t - 0.66) / 0.12) * 0.7f : 0.0f;
                const float car = sinf(POT_TAU * (float)lp->ph1) * 0.24f;
                l_w = car * beat_l;
                r_w = car * beat_r;
                stereo_custom = 1;
                break;
            }
            case POT_LOOP_CRAWL:
                lp->ph2 += 2.6 * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                lp->ph1 += 95.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                l_w = (lp->ph2 < 0.25 ? 1.0f : 0.0f) * sinf(POT_TAU * (float)lp->ph1) * 0.14f;
                r_w = (lp->ph2 >= 0.50 && lp->ph2 < 0.75 ? 1.0f : 0.0f) * sinf(POT_TAU * (float)lp->ph1) * 0.14f;
                stereo_custom = 1;
                break;
            case POT_LOOP_FUSE:
                lp->ph1 += (180.0 + 140.0 * p) * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.35f + pot_rand_bi(&lp->rng) * 0.65f) * (0.09f + 0.16f * p);
                break;
            case POT_LOOP_DANGER:
                lp->ph1 += 56.0 * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                lp->ph2 += (1.1 + 1.4 * p) * dt; if (lp->ph2 >= 1.0) lp->ph2 -= 1.0;
                w = sinf(POT_TAU * (float)lp->ph1) * (lp->ph2 < 0.16 ? 1.0f : lp->ph2 > 0.26 && lp->ph2 < 0.38 ? 0.65f : 0.0f) * 0.20f;
                break;
            case POT_LOOP_NOTE:
                lp->ph1 += (double)(140.0f + 160.0f * p) * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = sinf(POT_TAU * (float)lp->ph1) * 0.10f;
                break;
            default:
                /* MOTOR, WARMTH, MIST, SINK, SLIDE, WIND */
                lp->ph1 += (double)(55.0f + 65.0f * p) * dt; if (lp->ph1 >= 1.0) lp->ph1 -= 1.0;
                w = (sinf(POT_TAU * (float)lp->ph1) * 0.65f + pot_rand_bi(&lp->rng) * 0.35f) * 0.14f;
                break;
            }

            const float gain = lp->level * tune * s->fx_gain;
            if (stereo_custom) {
                out_l[i] += l_w * gain;
                out_r[i] += r_w * gain;
            } else {
                out_l[i] += w * lg * gain;
                out_r[i] += w * rg * gain;
            }
        }
    }
}

void pot_synth_render(PotSynth *s, float scale, float *out_l, float *out_r, float *out_spk, int frames) {
    if (!s || !s->enabled || scale <= 0.0f || frames <= 0) {
        if (out_l) memset(out_l, 0, (size_t)frames * sizeof(float));
        if (out_r) memset(out_r, 0, (size_t)frames * sizeof(float));
        if (out_spk) memset(out_spk, 0, (size_t)frames * sizeof(float));
        return;
    }
    memset(out_l, 0, (size_t)frames * sizeof(float));
    memset(out_r, 0, (size_t)frames * sizeof(float));
    if (out_spk) memset(out_spk, 0, (size_t)frames * sizeof(float));

    if (s->audio_layer_on) render_audio_layer(s, out_l, out_r, frames);
    render_loops(s, out_l, out_r, frames);

    const float dt = 1.0f / (float)POT_RATE;
    for (int vi = 0; vi < POT_MAX_VOICES; vi++) {
        PotVoice *v = &s->voices[vi];
        if (!v->active) continue;
        const float inv_len = 1.0f / (float)v->len;
        const int att_n = (int)(v->attack_s * (float)POT_RATE);
        const int dbl_pos = v->double_at > 0.0f ? (int)(v->double_at * (float)v->len) : -1;

        for (int i = 0; i < frames && v->pos < v->len; i++, v->pos++) {
            const float u = (float)v->pos * inv_len;
            const float t = (float)v->pos * dt;

            /* Primary envelope */
            float env = expf(-v->decay * t);
            if (att_n > 0 && v->pos < att_n) env *= (float)v->pos / (float)att_n;
            /* Optional second beat (lub-dub, spin surge, lock double click) */
            if (dbl_pos > 0 && v->pos >= dbl_pos) {
                const float t2 = (float)(v->pos - dbl_pos) * dt;
                float e2 = expf(-v->decay * t2) * v->double_amp;
                if (att_n > 0 && (v->pos - dbl_pos) < att_n) e2 *= (float)(v->pos - dbl_pos) / (float)att_n;
                if (e2 > env) env = e2;
            }
            /* Smooth fade-out on last 4 ms to prevent end clicks */
            const int tail = v->len - v->pos;
            if (tail < 192) env *= (float)tail / 192.0f;

            const float f1 = v->f0 + (v->f1 - v->f0) * u;
            v->ph1 += (double)f1 * dt;
            if (v->ph1 >= 1.0) v->ph1 -= 1.0;
            float sig = sinf(POT_TAU * (float)v->ph1);

            if (v->harm_mix > 0.0f && v->f2 > 0.0f) {
                const float f2 = v->f2 + (v->f2_end - v->f2) * u;
                v->ph2 += (double)f2 * dt;
                if (v->ph2 >= 1.0) v->ph2 -= 1.0;
                sig = sig * (1.0f - v->harm_mix) + sinf(POT_TAU * (float)v->ph2) * v->harm_mix;
            }
            if (v->noise_mix > 0.0f) {
                sig = sig * (1.0f - v->noise_mix) + pot_rand_bi(&v->rng) * v->noise_mix;
            }

            const float sample = sig * env * v->amp * s->fx_gain;
            const float pan = v->pan0 + (v->pan1 - v->pan0) * u;
            const float lg = pot_clampf(0.5f * (1.0f - pan) * 1.35f, 0.12f, 1.0f);
            const float rg = pot_clampf(0.5f * (1.0f + pan) * 1.35f, 0.12f, 1.0f);
            out_l[i] += sample * lg;
            out_r[i] += sample * rg;

            if (out_spk && v->spk_mix > 0.0f && v->spk_hz > 0.0f) {
                v->ph_spk += (double)v->spk_hz * dt;
                if (v->ph_spk >= 1.0) v->ph_spk -= 1.0;
                out_spk[i] += sinf(POT_TAU * (float)v->ph_spk) * env * v->spk_mix;
            }
        }
        if (v->pos >= v->len) v->active = 0;
    }

    /* Apply user scale + soft-clip tanh safety ceiling */
    for (int i = 0; i < frames; i++) {
        out_l[i] = tanhf(out_l[i] * scale);
        out_r[i] = tanhf(out_r[i] * scale);
    }
}

int pot_synth_is_silent(const PotSynth *s) {
    if (!s || !s->enabled) return 1;
    if (s->audio_layer_on) {
        if (__atomic_load_n(&s->audio.w, __ATOMIC_ACQUIRE) != __atomic_load_n(&s->audio.r, __ATOMIC_RELAXED)) return 0;
        if (s->audio.impact_l > 0.005f || s->audio.impact_r > 0.005f) return 0;
    }
    for (int i = 0; i < POT_MAX_VOICES; i++) if (s->voices[i].active) return 0;
    for (int i = 0; i < POT_LOOP_COUNT; i++) if (s->loops[i].level > 0.001f || s->loops[i].target > 0.001f) return 0;
    return 1;
}
