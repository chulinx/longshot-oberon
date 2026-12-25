// (longshot) Pulse of Time DSP engine, C++ port of Haptics.cs / HapticFx.cs / HapticLoops.cs (GPL-3.0-or-later).
#include "pulse_dsp.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <algorithm>

extern "C" void hos_log(const char *fmt, ...);

namespace pulse {

static const char *const kFxNames[] = {
#define X(n) #n,
    PULSE_FX_LIST(X)
#undef X
};
static const char *const kLoopNames[] = {
#define X(n) #n,
    PULSE_LOOP_LIST(X)
#undef X
};

static int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// ---- HVoice: one procedural effect, synthesised per sample for the two coils (HapticFx.cs) ----
struct HVoice {
    static constexpr double Rate = 48000.0;
    Fx Kind;
    float S;
    int N;
    float Pan;
    float G = 1.0f;
    double T = 0;
    Random _rng;
    Biquad _bp = Biquad::BandPass(230, 1.2), _bp2 = Biquad::BandPass(140, 1.0);
    float _burst = 0;
    double _nextClick = 0;
    double _speed = 1;
    Mat _mat = Mat::Default;
    bool _nextPanR = false;
    static inline float BodyRate = 1.0f, BodyWeight = 1.0f;
    static inline Mat Material = Mat::Default;

    HVoice(Fx k, float s, int n, float pan, int seed) : Kind(k), S(s), N(n), Pan(pan), _rng((uint64_t)seed) {
        bool exact = k == Fx::NoteOn || k == Fx::Sunrise || k == Fx::Nightfall || k == Fx::Chime || k == Fx::Heartbeat ||
                     k == Fx::Hello || k == Fx::TimerTick || k == Fx::TimeShift || k == Fx::Detent || k == Fx::AimTick;
        _speed = exact ? 1.0 : 0.95 + 0.1 * _rng.NextDouble();
        if (!exact) S *= (float)(0.94 + 0.12 * _rng.NextDouble());
        if (isBody(k)) { _speed *= BodyRate; S *= BodyWeight; }
        _mat = Material;
    }
    static bool isBody(Fx k) {
        switch (k) {
        case Fx::Land: case Fx::Jump: case Fx::Roll: case Fx::Flip: case Fx::Footstep: case Fx::Down: case Fx::Slam:
        case Fx::Stagger: case Fx::Grip: case Fx::Swing: case Fx::SwingHeavy: case Fx::Hit: case Fx::ChainJump:
        case Fx::SlideLand: case Fx::Dash: case Fx::Dodge: case Fx::WallKick: case Fx::Crash: case Fx::Slip:
        case Fx::Puddle: case Fx::QuickTurn: return true;
        default: return false;
        }
    }
    float MatTex(double t, float a) {
        switch (_mat) {
        case Mat::Grass: return a * (Hann(t, 0.09) * _bp2.Run(Noise()) * 0.9f);
        case Mat::Stone: return a * (Env(t, 0.0005, 0.012) * Sin(t, 210) * 0.35f);
        case Mat::Wood: return a * (Env(t, 0.001, 0.04) * Sin(t, 120) * 0.4f);
        case Mat::Sand: return a * (Hann(t, 0.12) * Grain() * 0.3f);
        case Mat::Water: return a * (Env(t, 0.001, 0.03) * Sin(t, 85) * 0.3f + Hann(t, 0.1) * Grain() * 0.2f);
        case Mat::Ice: return a * (Env(t, 0.0003, 0.03) * Sin(t, 330) * 0.3f);
        case Mat::Flesh: return a * (Hann(t, 0.15) * (float)Math.Sin(2 * Math.PI * (45 * t + 20 / (2 * Math.PI * 14) * Math.Sin(2 * Math.PI * 14 * t))) * 0.35f);
        case Mat::Metal: return a * (Env(t, 0.0005, 0.08) * (Sin(t, 250) + 0.5f * Sin(t, 375)) * 0.3f);
        default: return 0.0f;
        }
    }
    static float Env(double t, double a, double d) { return t < 0 ? 0 : (float)((t < a ? t / a : 1) * Math.Exp(-(t - Math.Min(t, a)) / d)); }
    static float Sin(double t, double f) { return (float)Math.Sin(2 * Math.PI * f * t); }
    static float Hann(double t, double len) { return t < 0 || t > len ? 0 : (float)(0.5 - 0.5 * Math.Cos(2 * Math.PI * t / len)); }
    static float Chirp(double t, double f0, double f1, double len) { return (float)Math.Sin(2 * Math.PI * (f0 * t + (f1 - f0) * t * t / (2 * len))); }
    float Noise() { return (float)(_rng.NextDouble() * 2 - 1); }
    float Grain() { return _bp.Run(Noise()) * 4.0f; }
    bool Click(double t, double rate) {
        if (t < _nextClick) return false;
        _nextClick = t + -Math.Log(1 - _rng.NextDouble()) / Math.Max(rate, 0.1);
        return true;
    }
    bool next(float &out_l, float &out_r, float &out_spk) {
        bool done = false;
#include "pulse_fx_next.inc"
        out_l = l * G;
        out_r = r * G;
        out_spk = spk;
        return done;
    }
};

// ---- Haptics: sound -> haptics layer + loops + voices ----
Haptics::Haptics() {
    static const std::pair<const char *, float> kDefaults[] = {
#include "tuning_defaults.inc"
    };
    for (auto &kv : kDefaults) _tuning[kv.first] = kv.second;
}
float Haptics::Tune(const char *key, float def) {
    auto it = _tuning.find(key);
    return it == _tuning.end() ? def : it->second;
}
float Haptics::FxGain(Fx fx) {
    int i = (int)fx;
    if (i < 0 || i >= (int)(sizeof kFxNames / sizeof *kFxNames)) return 1.0f;
    char key[48];
    std::snprintf(key, sizeof key, "fx.%s", kFxNames[i]);
    float v = Tune(key, 1.0f);
    return v < 0 ? 0 : v > 3 ? 3 : v;
}
float Haptics::LoopGain(Loop lp) {
    int i = (int)lp;
    if (i < 0 || i >= (int)(sizeof kLoopNames / sizeof *kLoopNames)) return 1.0f;
    char key[48];
    std::snprintf(key, sizeof key, "loop.%s", kLoopNames[i]);
    float v = Tune(key, 1.0f);
    return v < 0 ? 0 : v > 3 ? 3 : v;
}

float Haptics::Onset(float fast, float slow, float thr, float floor) {
    if (fast < floor) return 0;
    float ratio = fast / (slow + 1e-6f);
    return Math.Clamp((ratio - thr) / thr, 0.0f, 1.0f);
}

float Haptics::SoundSide(Side &s, float x, float bright, bool right) {
    float low = s.Lp2.Run(s.Lp1.Run(x));
    float mid = s.MLp.Run(s.MHp.Run(x));
    float high = s.Hp2.Run(s.Hp1.Run(x));
    float eL = s.LowF.Run(Math.Abs(low)), eM = s.MidF.Run(Math.Abs(mid)), eH = s.HighF.Run(Math.Abs(high));
    float sL = s.LowS.Run(eL), sM = s.MidS.Run(eM), sH = s.HighS.Run(eH);
    float thr = 1.4f + 0.8f * MusicSuppress;
    float gL = s.GateL.Run(Onset(eL, sL, thr, FloorLow)), gM = s.GateM.Run(Onset(eM, sM, thr, FloorMid)), gH = s.GateH.Run(Onset(eH, sH, thr, FloorHigh));
    const float decay = 0.999997f;
    _normLow = Math.Max(_normLow * decay, eL); _normMid = Math.Max(_normMid * decay, eM); _normHigh = Math.Max(_normHigh * decay, eH);
    float outLow = low / Math.Max(_normLow, RefLow) * gL * 0.9f * LowBoost;
    s.Phase += 95.0 / Rate;
    float body = (float)(Math.Sin(2 * Math.PI * s.Phase) + 0.25 * Math.Sin(4 * Math.PI * s.Phase));
    float outMid = eM / Math.Max(_normMid, RefMid) * gM * body * 0.6f;
    float white = (float)(_rng.NextDouble() * 2 - 1);
    float noise = (s.GrainDull.Run(white) * (1 - bright) + s.GrainBright.Run(white) * bright) * 4.0f;
    float outHigh = eH / Math.Max(_normHigh, RefHigh) * gH * noise * 0.6f;
    float imp = gM * eM / Math.Max(_normMid, RefMid) + gH * eH / Math.Max(_normHigh, RefHigh);
    if (imp > Impact.load(std::memory_order_relaxed)) Impact.store(imp, std::memory_order_relaxed);
    if (right) { if (imp > ImpactR.load(std::memory_order_relaxed)) ImpactR.store(imp, std::memory_order_relaxed); }
    else if (imp > ImpactL.load(std::memory_order_relaxed)) ImpactL.store(imp, std::memory_order_relaxed);
    float lowImp = gL * eL / Math.Max(_normLow, RefLow);
    if (lowImp > LowImpact.load(std::memory_order_relaxed)) LowImpact.store(lowImp, std::memory_order_relaxed);
    if (Muffle) { outHigh *= 0.2f; outMid *= 0.55f; outLow *= 1.3f; }
    return (outLow + outMid + outHigh) * SoundGain;
}

void Haptics::UpdateDuck() {
    int64_t now = nowMs();
    float tgt = now < _hushUntil.load(std::memory_order_relaxed) ? 0.03f :
                now < _duckUntil.load(std::memory_order_relaxed) ? 0.45f : 1.0f;
    // duck quickly so a procedural hit stands out, recover slowly so it doesn't pump
    _duckLvl += (tgt - _duckLvl) * (tgt < _duckLvl ? 0.45f : 0.04f);
}

void Haptics::RenderLoops(float &l, float &r) {
    const float up = 1.0f / (0.06f * Rate), down = 1.0f / (0.25f * Rate);
    bool any = false;
    for (int i = 0; i < kLoopCount; i++) {
        float tgt = Math.Clamp(Loops[i] * _loopGain[i], 0.0f, 2.5f);
        _loopLvl[i] += Math.Clamp(tgt - _loopLvl[i], -down, up);
        any |= _loopLvl[i] > 0.001f;
    }
    if (!any && _grains.empty()) return;
    double t = _t;
    float L = 0, R = 0;
#include "pulse_loops.inc"
    l += L * _duckLvl;
    r += R * _duckLvl;
}

void Haptics::Play(Fx fx, float strength, int n, float pan) {
    float g = FxGain(fx) * FxScale;
    HVoice *v = new HVoice(fx, std::clamp(strength, 0.1f, 1.5f), std::clamp(n, 1, 6), std::clamp(pan, -1.0f, 1.0f), (int)(++_seed * 2654435761u + 1));
    v->G = g;
    // Hold back the continuous game-audio layer while a procedural action voice plays,
    // otherwise the tanh output saturates on background low end and the action feels weak.
    int duck = 100;
    switch (fx) {
    case Fx::Footstep: duck = 70; break;
    case Fx::Swing: case Fx::SwingHeavy: case Fx::SpinRelease: case Fx::Finisher:
    case Fx::Hit: case Fx::EnemyHit: case Fx::Slam: case Fx::Land: case Fx::Roll:
    case Fx::ShieldBlock: case Fx::Thrust: case Fx::BowRelease: case Fx::SlingRelease:
        duck = 220; break;
    default: break;
    }
    Duck(duck);
    std::lock_guard<std::mutex> lk(_q_lock);
    _pending.push_back(v);
    if ((int)fx >= 0 && (int)fx < kFxCount) _played[(int)fx]++;
}
void Haptics::Duck(int ms) {
    int64_t until = nowMs() + ms, cur = _duckUntil.load(std::memory_order_relaxed);
    while (cur < until && !_duckUntil.compare_exchange_weak(cur, until, std::memory_order_relaxed)) {}
}
void Haptics::Hush(int ms) {
    int64_t until = nowMs() + ms, cur = _hushUntil.load(std::memory_order_relaxed);
    while (cur < until && !_hushUntil.compare_exchange_weak(cur, until, std::memory_order_relaxed)) {}
}
void Haptics::Reset() {
    std::lock_guard<std::mutex> lk(_q_lock);
    for (HVoice *v : _pending) delete v;
    for (HVoice *v : _voices) delete v;
    _pending.clear(); _voices.clear();
    _grains.clear();
    for (int i = 0; i < kLoopCount; i++) { Loops[i] = 0; _loopLvl[i] = 0; }
    _w = _r = 0;
}

void Haptics::Capture(const int16_t *pcm, int frames, int channels) {
    if (!pcm || channels < 1) return;
    const float k = 1.0f / 32768.0f;
    std::lock_guard<std::mutex> lk(_lock);
    for (int i = 0; i < frames; i++) {
        int64_t k2 = (_w % Rate) * 2;
        if (channels >= 2) {
            _ring[k2] = pcm[i * channels] * k;
            _ring[k2 + 1] = pcm[i * channels + 1] * k;
        } else {
            _ring[k2] = _ring[k2 + 1] = pcm[i * channels] * k;
        }
        _w++;
    }
    if (_w - _r > Rate / 2) _r = _w - Rate / 2;
}

void Haptics::Render(int16_t *stereo, int frames) {
    {
        std::lock_guard<std::mutex> lk(_q_lock);
        for (HVoice *v : _pending) _voices.push_back(v);
        _pending.clear();
    }
    while (_voices.size() > 14) { delete _voices.front(); _voices.erase(_voices.begin()); }
    for (int i = 0; i < kLoopCount; i++) _loopGain[i] = LoopGain((Loop)i);
    UpdateDuck();
    float creakGain = Tune("bow.creak", 1.25f), chargeGain = Tune("spin.charge", 1.0f);
    bool loopsIdle = _grains.empty();
    if (loopsIdle)
        for (int i = 0; i < kLoopCount; i++)
            if (Loops[i] != 0 || _loopLvl[i] > 0.001f) { loopsIdle = false; break; }
    std::lock_guard<std::mutex> lk(_lock);
    if (_w - _r > Rate / 40 + frames) _r = _w - Rate / 40 - frames;
    for (int i = 0; i < frames; i++) {
        float inL = 0, inR = 0;
        if (_r < _w) { int64_t k = (_r % Rate) * 2; inL = _ring[k]; inR = _ring[k + 1]; _r++; }
        _t += 1.0 / Rate;
        double t = _t;
        float bright = Math.Clamp(_l.HighF.Value / (_l.MidF.Value + _l.HighF.Value + 1e-6f), 0.0f, 1.0f);
        float l = SoundSide(_l, inL, bright, false) * _duckLvl;
        float r = SoundSide(_r2, inR, bright, true) * _duckLvl;
        const float sl_l = l, sl_r = r;

        // bow draw: creaking string under the right hand, tension builds while aiming
        float pull = Pull.load(std::memory_order_relaxed);
        float target = pull >= 0 ? pull : 1.0f;
        if (Aiming.load(std::memory_order_relaxed))
            _tension = _tension < target ? std::min((double)target, _tension + 1.0 / (0.25 * Rate)) : std::max((double)target, _tension - 1.0 / (0.05 * Rate));
        else _tension = std::max(0.0, _tension - 1.0 / (0.08 * Rate));
        if (_tension > 0) {
            _creakPhase += (14 + 22 * _tension) / Rate;
            double g = _creakPhase - std::floor(_creakPhase);
            double pitch = Rubber.load(std::memory_order_relaxed) ? 140 + 60 * _tension : 230;
            float grain = g < 0.12 ? (float)(std::sin(Math.PI * g / 0.12) * std::sin(2 * Math.PI * pitch * t)) : 0;
            r += grain * (0.12f + 0.4f * (float)_tension) * creakGain;
            l += grain * 0.08f * (float)_tension * creakGain;
        }
        // spin attack charge: buzz climbing in pitch and strength
        float c0 = Charge.load(std::memory_order_relaxed);
        if (c0 > 0) {
            _chargePhase += (60 + 140 * c0) / Rate;
            float buzz = (float)std::sin(2 * Math.PI * _chargePhase) * (0.16f + 0.58f * c0) *
                         (0.70f + 0.30f * (float)std::sin(2 * Math.PI * (8 + 14 * c0) * t)) * chargeGain;
            l += buzz; r += buzz;
        }
        if (!loopsIdle) RenderLoops(l, r);
        for (int v = (int)_voices.size() - 1; v >= 0; v--) {
            float vl, vr, vs;
            bool done = _voices[v]->next(vl, vr, vs);
            l += vl; r += vr;
            if (done) { delete _voices[v]; _voices.erase(_voices.begin() + v); }
        }
        if (DebugStats) {
            float a = std::max(std::fabs(inL), std::fabs(inR));
            if (a > _stInPeak) _stInPeak = a;
            _stInSq += (double)inL * inL + (double)inR * inR;
            a = std::max(std::fabs(sl_l), std::fabs(sl_r));
            if (a > _stSndPeak) _stSndPeak = a;
            _stSndSq += (double)sl_l * sl_l + (double)sl_r * sl_r;
            a = std::max(std::fabs(l), std::fabs(r));
            if (a > _stMixPeak) _stMixPeak = a;
            _stMixSq += (double)l * l + (double)r * r;
            _stN += 2;
        }
        l = std::tanh(l * Gain * OutputGain) * 0.8f;
        r = std::tanh(r * Gain * OutputGain) * 0.8f;
        if (!(l == l)) l = 0;
        if (!(r == r)) r = 0;
        _peakIn = std::max(_peakIn, std::max(std::fabs(inL), std::fabs(inR)));
        _peakOut = std::max(_peakOut, std::max(std::fabs(l), std::fabs(r)));
        int32_t il = (int32_t)(l * 32767.0f), ir = (int32_t)(r * 32767.0f);
        stereo[i * 2] = (int16_t)std::clamp(il, -32768, 32767);
        stereo[i * 2 + 1] = (int16_t)std::clamp(ir, -32768, 32767);
    }
    if (DebugStats && _stN >= 288000) {   // every 3 s (2 channels per frame)
        char fxbuf[360]; int off = 0; fxbuf[0] = 0;
        {
            std::lock_guard<std::mutex> qlk(_q_lock);
            for (int i = 0; i < kFxCount && off < (int)sizeof fxbuf - 40; i++) {
                uint32_t c = _played[i];
                if (!c) continue;
                int n = std::snprintf(fxbuf + off, sizeof fxbuf - (size_t)off, "%s=%u ", kFxNames[i], c);
                if (n > 0) off += n;
                _played[i] = 0;
            }
        }
        float in_pk = _stInPeak, snd_pk = _stSndPeak, mix_pk = _stMixPeak;
        float in_rms = (float)std::sqrt(_stInSq / (double)_stN), snd_rms = (float)std::sqrt(_stSndSq / (double)_stN), mix_rms = (float)std::sqrt(_stMixSq / (double)_stN);
        hos_log("pulse: 3s in %.3f/%.3f snd %.3f/%.3f mix %.3f/%.3f music %.2f | fx %s",
                in_pk, in_rms, snd_pk, snd_rms, mix_pk, mix_rms, MusicSuppress, fxbuf[0] ? fxbuf : "-");
        _stN = 0; _stInPeak = _stSndPeak = _stMixPeak = 0; _stInSq = _stSndSq = _stMixSq = 0;
    }
}

void set_body(float rate, float weight, int material) {
    HVoice::BodyRate = rate; HVoice::BodyWeight = weight; HVoice::Material = (Mat)material;
}

Haptics &hx() {
    static Haptics h;
    return h;
}

} // namespace pulse
