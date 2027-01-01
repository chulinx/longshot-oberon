/* (longshot) RenHDrum's DualSense haptics in C for the console: renhdrum_ps5.h.
   RenHDrum v0.8.1 (github.com/trzz1214/RenHDrum), used here under its MIT licence:

   Copyright (c) 2026 Three-Dola

   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software
   without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
   persons to whom the Software is furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#include "renhdrum_ps5.h"
#include <math.h>
#include <string.h>

static const double REN_PI = 3.14159265358979323846;
static const float REN_DEF_LO = 160.0f, REN_DEF_HI = 320.0f;
static const float REN_MIN_HZ = 20.0f, REN_MAX_HZ = 1000.0f;
static const float REN_SLOT_MS = (float)REN_SLOT_FRAMES * 1000.0f / (float)REN_RATE;

static inline float ren_clampf(float x, float lo, float hi) { return x != x ? lo : x < lo ? lo : x > hi ? hi : x; }
static inline float ren_amp(float a) { return a - a == 0.0f ? ren_clampf(a, 0.0f, 1.0f) : 0.0f; }   /* (not finite: silence) */
static inline float ren_hz(float hz, float otherwise) { return hz > 0.0f ? ren_clampf(hz, REN_MIN_HZ, REN_MAX_HZ) : otherwise; }
static inline float ren_coef(double ms) { return (float)(1.0 - exp(-1000.0 / ((double)REN_RATE * ms))); }

float ren_mode2_amp(float a) {
    if (!(a > 0.001f)) return 0.0f;
    const double f = 3.5 * pow((double)a, 0.75);
    return f < 1.0 ? (float)f : 1.0f;
}

/* ---- a slot's targets ---- */
static RenSideTarget make_side(const RenRawSample *raw, int nx2_mode) {
    RenSideTarget s;
    const float al = ren_amp(raw->amp_low), ah = ren_amp(raw->amp_high);
    s.freq_low = ren_hz(raw->freq_low, REN_DEF_LO);
    s.freq_high = ren_hz(raw->freq_high, REN_DEF_HI);
    s.amp_low = nx2_mode == REN_NX2_MODE_SW2 ? ren_mode2_amp(al) : sqrtf(al);
    s.amp_high = nx2_mode == REN_NX2_MODE_SW2 ? ren_mode2_amp(ah) : sqrtf(ah);
    const float sum = s.amp_low + s.amp_high;
    if (sum > 1.0f) s.amp_low *= 1.0f / sum, s.amp_high *= 1.0f / sum;
    return s;
}

enum { ACCENT_SLOTS = 2, DIP_SLOTS = 6 };
static RenRawSample crisp_slot(int *since, const RenRawSample *raw) {   /* (a note: from silence to silence) */
    RenRawSample r = *raw;
    if (!(raw->amp_low * 65535.0f >= 1.0f) && !(raw->amp_high * 65535.0f >= 1.0f)) {
        *since = -1;
        return r;
    }
    if (*since < 0) *since = 0;
    const float gain = *since < ACCENT_SLOTS ? 1.41f : *since < ACCENT_SLOTS + DIP_SLOTS ? 0.71f : 1.0f;
    if (*since < ACCENT_SLOTS + DIP_SLOTS) ++*since;
    if (gain == 1.0f) return r;
    r.amp_low = fminf(1.0f, raw->amp_low * gain), r.amp_high = fminf(1.0f, raw->amp_high * gain);
    if (gain > 1.0f) {   /* (never over what the motors take, or over the game's own where that is more) */
        const float limit = fmaxf(1.0f, raw->amp_low + raw->amp_high), sum = r.amp_low + r.amp_high;
        if (sum > limit) r.amp_low *= limit / sum, r.amp_high *= limit / sum;
    }
    return r;
}

/* ---- the studio motor ---- */
#define MOTOR_BODY_HZ 75.0f
#define MOTOR_SHIFT_MAX_HZ 220.0f      /* (above it a tone is music) */
#define MOTOR_HEAVY_LOW 0.30f
#define MOTOR_HEAVY_RISE 0.12f
#define MOTOR_HEAVY_HIGH_SHARE 0.40f
#define MOTOR_HOLD_MS 150.0f
#define MOTOR_RELEASE_MS 60.0f
#define MOTOR_BOOM_LOW 0.70f           /* (both sides, for 200 ms: an explosion) */
#define MOTOR_BOOM_MAX_HZ 200.0f
#define MOTOR_BOOM_HOLD_LOW 0.20f
#define MOTOR_BOOM_MIN_MS 200.0f
#define MOTOR_BOOM_ATTACK_MS 50.0f
#define MOTOR_BOOM_RELEASE_MS 120.0f
#define MOTOR_BOOM_DRIVE 1.25f
#define MOTOR_BOOM_NOISE 0.15f

static void motor_side(RenMotor *m, float al, float fl, float ah, float w_boom, RenSideTarget *slot) {
    const float two_ago = m->before[1];
    m->before[1] = m->before[0], m->before[0] = al;
    const float step = REN_SLOT_MS / MOTOR_RELEASE_MS;
    const int most = (int)(MOTOR_HOLD_MS / REN_SLOT_MS);
    if (m->holding) {
        if (m->hold_slots < most && al >= 0.5f * m->peak && fl <= MOTOR_SHIFT_MAX_HZ) {
            m->hold_slots++;
            if (al > m->peak) m->peak = al;
            m->w = 1.0f;
        } else {
            m->holding = 0, m->w = fmaxf(m->w - step, 0.0f);
        }
    } else if (al >= MOTOR_HEAVY_LOW && al - two_ago >= MOTOR_HEAVY_RISE && ah / (al + ah + 1e-9f) < MOTOR_HEAVY_HIGH_SHARE && fl <= MOTOR_SHIFT_MAX_HZ) {
        m->holding = 1, m->hold_slots = 1, m->peak = al, m->w = 1.0f;
    } else if (m->w > 0.0f) {
        m->w = fmaxf(m->w - step, 0.0f);
    }
    const int low = fl <= MOTOR_SHIFT_MAX_HZ && slot->freq_low <= MOTOR_SHIFT_MAX_HZ;
    m->w_shift = low ? m->w : 0.0f;
    m->w_boom = low ? w_boom : 0.0f;
    m->raw_low = al;
    if (m->w_boom <= 0.0f) memset(m->bx, 0, sizeof m->bx), memset(m->by, 0, sizeof m->by);
    const float w = fmaxf(m->w_shift, m->w_boom);
    if (w > 0.0f) slot->freq_low -= w * fmaxf(slot->freq_low - MOTOR_BODY_HZ, 0.0f);
}

static void motor_slot(RenDsp *d, const RenRawSample raw[2]) {
    float al[2], fl[2], ah[2];
    int starts = 1, goes_on = 1;
    for (int s = 0; s < 2; s++) {
        al[s] = ren_amp(raw[s].amp_low), ah[s] = ren_amp(raw[s].amp_high), fl[s] = ren_hz(raw[s].freq_low, REN_DEF_LO);
        starts &= al[s] >= MOTOR_BOOM_LOW && fl[s] <= MOTOR_BOOM_MAX_HZ;
        goes_on &= al[s] >= MOTOR_BOOM_HOLD_LOW && fl[s] <= MOTOR_BOOM_MAX_HZ;
    }
    const float up = REN_SLOT_MS / MOTOR_BOOM_ATTACK_MS, down = REN_SLOT_MS / MOTOR_BOOM_RELEASE_MS;
    int rises = 0;
    if (d->boom_holding) {
        if (goes_on) rises = 1;
        else d->boom_holding = 0, d->boom_slots = 0;
    } else if (starts) {
        if ((float)++d->boom_slots * REN_SLOT_MS >= MOTOR_BOOM_MIN_MS) d->boom_holding = rises = 1;
    } else {
        d->boom_slots = 0;
    }
    d->w_boom = rises ? fminf(d->w_boom + up, 1.0f) : fmaxf(d->w_boom - down, 0.0f);
    for (int s = 0; s < 2; s++) motor_side(&d->motor[s], al[s], fl[s], ah[s], d->w_boom, &d->slot[s]);
}

static double motor_boom(RenMotor *m, double low) {   /* (an explosion: driven, and a rumble of 50 to 130 Hz with it) */
    if (m->w_boom <= 0.0f) return low;
    double v = low + (double)m->w_boom * (tanh(low * (double)MOTOR_BOOM_DRIVE) - low);
    uint32_t r = m->rng;
    r ^= r << 13, r ^= r >> 17, r ^= r << 5;
    m->rng = r;
    const double x = (double)((float)r / 2147483648.0f - 1.0f);
    const double y = 0.005208618805 * x - 0.005208618805 * m->bx[1] + 1.989471967788 * m->by[0] - 0.989582762390 * m->by[1];
    m->bx[1] = m->bx[0], m->bx[0] = x;
    m->by[1] = m->by[0], m->by[0] = y;
    return v + y * 13.856 * (double)(MOTOR_BOOM_NOISE * m->raw_low * m->w_boom);
}

/* ---- the two sides ---- */
void ren_dsp_init(RenDsp *d, int nx2_mode, int crisp_notes) {
    memset(d, 0, sizeof *d);
    d->nx2_mode = nx2_mode;
    d->crisp_notes = crisp_notes != 0;
    d->motor_studio = 1;
    d->smoothing = ren_coef(4.0);
    d->motor_glide = ren_coef(15.0);
    d->duck_gain = d->duck_target = 1.0f;
    for (int s = 0; s < 2; s++) {
        d->latest[s].freq_low = d->peak[s].freq_low = d->slot[s].freq_low = d->voice[s].freq_low = REN_DEF_LO;
        d->latest[s].freq_high = d->peak[s].freq_high = d->slot[s].freq_high = d->voice[s].freq_high = REN_DEF_HI;
        d->crisp[s] = -1;
        d->motor[s].rng = s ? 0xC8013EA4u : 0xA341316Cu;
    }
}

void ren_dsp_reset(RenDsp *d) {
    const int mode = d->nx2_mode, crisp = d->crisp_notes, motor = d->motor_studio;
    const uint32_t l = d->pushes[0], r = d->pushes[1];
    ren_dsp_init(d, mode, crisp);
    d->motor_studio = motor;
    d->pushes[0] = l, d->pushes[1] = r;
}

void ren_dsp_push(RenDsp *d, int side, const float v[4], int64_t now_ms) {
    side &= 1;
    RenRawSample s = {ren_amp(v[0]), ren_hz(v[1], REN_DEF_LO), ren_amp(v[2]), ren_hz(v[3], REN_DEF_HI)};
    if (d->nx2_mode == REN_NX2_MODE_SW2) {   /* (its noise floor) */
        if (!(s.amp_low > 0.001f)) s.amp_low = 0.0f;
        if (!(s.amp_high > 0.001f)) s.amp_high = 0.0f;
    }
    d->latest[side] = s;
    d->last_ms[side] = now_ms;
    d->pushes[side]++;
    if (!d->has_peak[side] || s.amp_low + s.amp_high >= d->peak[side].amp_low + d->peak[side].amp_high) d->peak[side] = s, d->has_peak[side] = 1;   /* (the strongest of a slot plays) */
}

void ren_dsp_set_duck(RenDsp *d, float ratio) { d->duck_target = ren_clampf(ratio, 0.20f, 1.0f); }

int ren_dsp_is_silent(const RenDsp *d, int64_t now_ms) {
    for (int s = 0; s < 2; s++) {
        const int stale = d->last_ms[s] == 0 || now_ms - d->last_ms[s] > REN_STALE_MS;
        if (!stale && (d->latest[s].amp_low + d->latest[s].amp_high > 0.001f || (d->has_peak[s] && d->peak[s].amp_low + d->peak[s].amp_high > 0.001f))) return 0;
        if (d->voice[s].amp_low > 0.0005f || d->voice[s].amp_high > 0.0005f || d->motor[s].w_boom > 0.0f) return 0;
    }
    return 1;
}

static void start_slot(RenDsp *d, int64_t now_ms, float soft_att) {
    RenRawSample raw[2];
    for (int s = 0; s < 2; s++) {
        if (d->last_ms[s] == 0 || now_ms - d->last_ms[s] > REN_STALE_MS) {
            raw[s] = (RenRawSample){0.0f, REN_DEF_LO, 0.0f, REN_DEF_HI};
            d->latest[s].amp_low = d->latest[s].amp_high = 0.0f;
        } else {
            raw[s] = d->has_peak[s] ? d->peak[s] : d->latest[s];
        }
        d->has_peak[s] = 0;
        /* (ours) What goes on and on while a bow or a slingshot is drawn is turned down for the draw's own feel; a new hit starts the count again */
        const float sum = raw[s].amp_low + raw[s].amp_high;
        if (sum <= 0.002f || sum - d->sum_before[s] > 0.08f) d->held_slots[s] = 0;
        else if (d->held_slots[s] < 1000) d->held_slots[s]++;
        d->sum_before[s] = sum;
        if (d->held_slots[s] >= 16 && soft_att < 1.0f) raw[s].amp_low *= soft_att, raw[s].amp_high *= soft_att;

        const RenRawSample shaped = d->crisp_notes ? crisp_slot(&d->crisp[s], &raw[s]) : raw[s];
        d->slot[s] = make_side(&shaped, d->nx2_mode);
    }
    if (d->motor_studio) motor_slot(d, raw);
    d->slot_frames_left = REN_SLOT_FRAMES;
}

void ren_dsp_render(RenDsp *d, int64_t now_ms, float scale, float soft_att, float *out_l, float *out_r, int frames) {
    if (frames <= 0) return;
    const float k = d->smoothing;
    const float duck_step = 1.0f - expf(-1.0f / (0.150f * (float)REN_RATE));
    float *const out[2] = {out_l, out_r};
    for (int i = 0; i < frames; i++) {
        if (d->slot_frames_left <= 0) start_slot(d, now_ms, soft_att);
        d->slot_frames_left--;
        d->duck_gain += (d->duck_target - d->duck_gain) * duck_step;
        const float gain = scale > 0.0f ? scale * d->duck_gain : 0.0f;
        for (int s = 0; s < 2; s++) {
            RenVoice *v = &d->voice[s];
            const RenSideTarget *t = &d->slot[s];
            RenMotor *m = &d->motor[s];
            v->amp_low += (t->amp_low - v->amp_low) * k;
            v->amp_high += (t->amp_high - v->amp_high) * k;
            v->freq_low += (t->freq_low - v->freq_low) * (d->motor_studio && fmaxf(m->w_shift, m->w_boom) > 0.0f ? d->motor_glide : k);
            v->freq_high += (t->freq_high - v->freq_high) * k;
            v->phase_low += (double)v->freq_low / (double)REN_RATE;
            v->phase_high += (double)v->freq_high / (double)REN_RATE;
            if (v->phase_low >= 1.0) v->phase_low -= 1.0;
            if (v->phase_high >= 1.0) v->phase_high -= 1.0;
            double low = (double)v->amp_low * sin(2.0 * REN_PI * v->phase_low);
            if (d->motor_studio) low = motor_boom(m, low);
            const double both = low + (double)v->amp_high * sin(2.0 * REN_PI * v->phase_high);
            float x = (float)(both < -1.0 ? -1.0 : both > 1.0 ? 1.0 : both) * gain;
            /* (a strength over 100 %: bent into the last seventh, not cut) */
            if (x > 0.85f && gain > 1.0f) x = 0.85f + 0.15f * tanhf((x - 0.85f) / 0.15f);
            else if (x < -0.85f && gain > 1.0f) x = -0.85f - 0.15f * tanhf((-x - 0.85f) / 0.15f);
            out[s][i] = x;
        }
    }
}

/* ---- the triggers ---- */
#define TRI_HOLD_ON 12
#define TRI_HOLD_OFF 4
#define TRI_IMPACT 0.25f
#define TRI_SHARP_LEVEL 0.14f
#define TRI_SHARP_STEP 0.08f
#define TRI_GAP_MS 100u
#define TRI_STALE_MS 350u
#define TRI_ACTION_MUTE_MS 500u
#define TRI_ACTION_GAP_MS 30u
#define TRI_MUSIC_LOW_HZ 220.0f
#define TRI_MUSIC_HIGH_HZ 350.0f
#define TRI_HEAVY_LOW 0.30f
#define TRI_HEAVY_RISE 0.12f
#define TRI_HEAVY_RISE_MS 10u
#define TRI_HEAVY_HIGH_SHARE 0.4f
#define TRI_BOOM_LOW 0.70f
#define TRI_BOOM_HZ 200.0f
#define TRI_BOOM_MS 200u
#define TRI_BOOM_RELEASE_LOW 0.20f
enum { TRI_NONE = 0, TRI_SHARP, TRI_HEAVY, TRI_BOOM, TRI_START = 2 };
static const uint32_t tri_lasts[4] = {0, 70, 100, 1500};

void ren_tri_init(RenTriTrigger *t) { memset(t, 0, sizeof *t); }

static uint32_t tri_clock(RenTriTrigger *t, uint32_t now) {   /* (never backwards; it wraps after 49 days) */
    if (t->any_time && (int32_t)(now - t->time) < 0) now = t->time;
    t->any_time = 1, t->time = now;
    return now;
}

void ren_tri_note_action(RenTriTrigger *t, uint32_t now_ms) {
    const uint32_t now = tri_clock(t, now_ms);
    if (!t->any_action || now - t->action_at > TRI_ACTION_GAP_MS) t->action_from = now;
    t->any_action = 1, t->action_at = now;
}

static float tri_low_before(const RenTriTrigger *t, uint32_t now) {   /* (the low amplitude 10 ms ago) */
    for (int i = 1; i <= t->count; i++) {
        const int at = (t->next + REN_TRI_HISTORY - i) % REN_TRI_HISTORY;
        if (now - t->history[at].at >= TRI_HEAVY_RISE_MS) return t->history[at].low;
    }
    return 0.0f;
}

static RenTriggerEffect tri_begin(RenTriTrigger *t, uint32_t now, int kind, int amp, int hz) {
    t->pulse = kind, t->pulse_from = now, t->pulse_at = now, t->any_pulse = 1;
    return (RenTriggerEffect){REN_TRIG_VIBRATION, TRI_START, (uint8_t)amp, (uint8_t)hz, 0};
}

void ren_tri_update(RenTriTrigger *t, uint32_t now_ms, int depth, const RenRawSample *raw, int fresh) {
    const uint32_t now = tri_clock(t, now_ms);
    const RenTriggerEffect off = {REN_TRIG_OFF, 0, 0, 0, 0};
    if (t->held) {
        if (depth < TRI_HOLD_OFF) t->held = 0;
    } else if (depth > TRI_HOLD_ON) {
        t->held = 1, t->held_since = now;
    }
    int told = 0;
    RenTriggerEffect want = off;
    if (fresh) {
        const uint32_t dt = t->any_fresh ? now - t->fresh_at : 0;
        if (t->any_fresh && dt > TRI_STALE_MS) t->boom_ms = 0, t->boom_done = t->boom_before = 0, t->count = t->next = 0, t->pulse = TRI_NONE;
        t->any_fresh = 1, t->fresh_at = now;
        const float al = raw->amp_low > 0.0f ? raw->amp_low : 0.0f, ah = raw->amp_high > 0.0f ? raw->amp_high : 0.0f;
        const float fl = raw->freq_low, fh = raw->freq_high, both = al + ah;
        const float rise = al - tri_low_before(t, now);
        t->history[t->next].at = now, t->history[t->next].low = al;
        t->next = (t->next + 1) % REN_TRI_HISTORY;
        if (t->count < REN_TRI_HISTORY) t->count++;

        const int booms = al >= TRI_BOOM_LOW && fl <= TRI_BOOM_HZ;
        if (al < TRI_BOOM_RELEASE_LOW) t->boom_ms = 0, t->boom_done = 0;
        else if (booms && t->boom_before) t->boom_ms += dt;
        t->boom_before = booms;
        if (t->pulse == TRI_BOOM && (al < TRI_BOOM_RELEASE_LOW || now - t->pulse_from >= tri_lasts[TRI_BOOM])) t->pulse = TRI_NONE, told = 1;

        const int muted = t->held && t->any_action && (int32_t)(t->action_from - t->held_since) >= 0 && now - t->action_at < TRI_ACTION_MUTE_MS;
        const int booming = t->pulse == TRI_BOOM;
        if (!told && !booming && t->held && !muted && t->boom_ms >= TRI_BOOM_MS && !t->boom_done) {
            want = tri_begin(t, now, TRI_BOOM, 4, 15);
            t->boom_done = told = 1;
        }
        const int gap = !t->any_pulse || now - t->pulse_at >= TRI_GAP_MS;
        const int music = (fl > TRI_MUSIC_LOW_HZ && al >= ah) || (ah > al && fh > TRI_MUSIC_HIGH_HZ);
        if (!told && !booming && t->held && !muted && gap && !music) {
            const int heavy = al >= TRI_HEAVY_LOW && rise >= TRI_HEAVY_RISE && fl <= TRI_MUSIC_LOW_HZ && both > 0.0f && ah / both < TRI_HEAVY_HIGH_SHARE;
            const int sharp = (t->before < TRI_SHARP_LEVEL && both >= TRI_SHARP_LEVEL && both - t->before >= TRI_SHARP_STEP) || (t->before < TRI_IMPACT && both >= TRI_IMPACT);
            if (heavy) want = tri_begin(t, now, TRI_HEAVY, 3, 20), told = 1;
            else if (sharp) want = tri_begin(t, now, TRI_SHARP, both >= 0.6f ? 3 : 2, (int)roundf(ren_clampf(fl * 0.25f, 12.0f, 36.0f))), told = 1;
        }
        t->before = both;
    }
    if (!told) {
        const int stale = !t->any_fresh || now - t->fresh_at > TRI_STALE_MS;
        if (t->pulse && now - t->pulse_from < tri_lasts[t->pulse] && !stale && t->held) return;   /* (as it is) */
        t->pulse = TRI_NONE;
        if (stale) t->boom_ms = 0, t->boom_done = t->boom_before = 0;
        want = off;
    }
    t->current = want;
}
