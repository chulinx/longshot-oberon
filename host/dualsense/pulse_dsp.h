// (longshot) Pulse of Time DSP engine, C++ port of Haptics.cs / HapticFx.cs / HapticLoops.cs.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace pulse {

#define PULSE_FX_LIST(X) X(Hello) X(Hit) X(Heal) X(Heartbeat) X(Land) X(Jump) X(Roll) X(Swing) X(SpinRelease) X(ShieldBlock) X(LockOn) X(Grip) X(Spur) X(Revive) X(Death) X(DeathFire) X(DeathDrown) X(DeathShock) X(BowRelease) X(SlingRelease) X(DryFire) X(EnemyHit) X(KillPop) X(KillCrunch) X(KillBones) X(KillArmor) X(KillSquish) X(KillGhost) X(KillHeavy) X(KillMidBoss) X(KillBoss) X(Token) X(Coin) X(CoinSpend) X(AmmoGet) X(MagicUse) X(MagicFill) X(ItemGet) X(SongGet) X(KeyGet) X(BossKeyGet) X(MapGet) X(MedalGet) X(HeartContainer) X(AmbLava) X(AmbDrip) X(AmbOrganic) X(AmbEerie) X(AmbThunder) X(AmbSand) X(AmbCrystal) X(Splash) X(Slam) X(Thrust) X(Flip) X(DoorOpen) X(BootsClunk) X(Lift) X(Throw) X(Put) X(Bottle) X(DinFire) X(Nayru) X(Farore) X(Perfect) X(Repelled) X(GuardBreak) X(Shatter) X(Stagger) X(Down) X(Struggle) X(Abyss) X(Thunder) X(Boomerang) X(BoomerangCatch) X(HookshotFire) X(NoteOn) X(Chime) X(SwordDraw) X(Sheathe) X(EquipSword) X(EquipShieldWood) X(EquipShieldMetal) X(EquipCloth) X(EquipHeavy) X(EquipHover) X(ItemTick) X(MenuOpen) X(MenuClose) X(MenuTick) X(MenuConfirm) X(MenuBack) X(PageFlip) X(TextTick) X(Sunrise) X(Nightfall) X(Ping) X(Puddle) X(HeatPulse) X(AirGasp) X(Telegraph) X(Alert) X(Appear) X(Stun) X(Blocked) X(NutFlash) X(StickSnap) X(ChuRoll) X(Footstep) X(SwingHeavy) X(BladeRing) X(Finisher) X(Sparkle) X(Arrive) X(Unlock) X(ProfileTick) X(TimeShift) X(TimerTick) X(TimeUp) X(StartShot) X(TargetHit) X(Miss) X(Fanfare) X(Catch) X(Bite) X(Cast) X(WaterRise) X(Collapse) X(Debris) X(ShipSink) X(Melt) X(Ignite) X(Dash) X(Dodge) X(WallKick) X(ChainJump) X(SlideLand) X(QuickTurn) X(Crash) X(Slip) X(Hammer) X(PickUp) X(Terror) X(Grabbed) X(Breakfree) X(ChainRattle) X(Detent) X(Nock) X(AimTick) X(Compass) X(ArmorBreak) X(WeakSpot) X(Projectile) X(Rage) X(Relief) X(Caught) X(SwordLost) X(MaskOn) X(BottleCatch) X(Gulp) X(Peck)
#define PULSE_LOOP_LIST(X) X(Swim) X(Underwater) X(Rain) X(FallWind) X(Burn) X(Shock) X(Frozen) X(Squeeze) X(Strain) X(Grind) X(Slide) X(Wind) X(Hooves) X(Note) X(Crawl) X(Fuse) X(Motor) X(Warmth) X(Danger) X(Mist) X(Sink) X(Quake) X(Swarm) X(Flap) X(Rock) X(Ghost) X(Drag)

enum class Fx : int {
#define X(n) n,
    PULSE_FX_LIST(X)
#undef X
    Count
};
enum class Loop : int {
#define X(n) n,
    PULSE_LOOP_LIST(X)
#undef X
    Count
};
enum class Mat { Default, Grass, Stone, Wood, Sand, Water, Ice, Flesh, Metal };
constexpr int kLoopCount = (int)Loop::Count;
constexpr int kFxCount = (int)Fx::Count;

struct Random {
    uint64_t s;
    explicit Random(uint64_t seed = 1) : s(seed ? seed : 0x9e3779b97f4a7c15ull) {}
    uint64_t nextU64() {
        uint64_t x = (s += 0x9e3779b97f4a7c15ull);
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return x ^ (x >> 31);
    }
    double NextDouble() { return (double)(nextU64() >> 11) * (1.0 / 9007199254740992.0); }
    int Next(int lo, int hi) { return hi <= lo ? lo : lo + (int)(nextU64() % (uint64_t)(hi - lo)); }
};
inline Random& rng(Random& r) { return r; }

struct CMath {
    static constexpr double PI = 3.14159265358979323846;
    template <class A, class B> static auto Max(A a, B b) { using R = typename std::common_type<A, B>::type; return (R)a > (R)b ? (R)a : (R)b; }
    template <class A, class B> static auto Min(A a, B b) { using R = typename std::common_type<A, B>::type; return (R)a < (R)b ? (R)a : (R)b; }
    template <class T, class A, class B> static T Clamp(T v, A lo, B hi) { T l = (T)lo, h = (T)hi; return v < l ? l : v > h ? h : v; }
    template <class T> static auto Abs(T x) { return x < 0 ? -x : x; }
    static double Sin(double x) { return __builtin_sin(x); }
    static double Cos(double x) { return __builtin_cos(x); }
    static double Tan(double x) { return __builtin_tan(x); }
    static double Tanh(double x) { return __builtin_tanh(x); }
    static double Exp(double x) { return __builtin_exp(x); }
    static double Pow(double a, double b) { return __builtin_pow(a, b); }
    static double Sqrt(double x) { return __builtin_sqrt(x); }
    static double Atan2(double y, double x) { return __builtin_atan2(y, x); }
    static double Floor(double x) { return __builtin_floor(x); }
    static double Round(double x) { return __builtin_round(x); }
    static double Log(double x) { return __builtin_log(x); }
};
static CMath Math, MathF;

struct Biquad {
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    Biquad() = default;
    Biquad(double nb0, double nb1, double nb2, double a0, double na1, double na2)
        : b0((float)(nb0 / a0)), b1((float)(nb1 / a0)), b2((float)(nb2 / a0)), a1((float)(na1 / a0)), a2((float)(na2 / a0)) {}
    static Biquad LowPass(double f, double q = 0.7071) {
        double w = 2 * Math.PI * f / 48000.0, c = Math.Cos(w), a = Math.Sin(w) / (2 * q);
        return Biquad((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a);
    }
    static Biquad HighPass(double f, double q = 0.7071) {
        double w = 2 * Math.PI * f / 48000.0, c = Math.Cos(w), a = Math.Sin(w) / (2 * q);
        return Biquad((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + a, -2 * c, 1 - a);
    }
    static Biquad BandPass(double f, double q) {
        double w = 2 * Math.PI * f / 48000.0, c = Math.Cos(w), a = Math.Sin(w) / (2 * q);
        return Biquad(a, 0, -a, 1 + a, -2 * c, 1 - a);
    }
    float Run(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        if (Math.Abs(z1) < 1e-15f) z1 = 0;
        if (Math.Abs(z2) < 1e-15f) z2 = 0;
        return y;
    }
};

struct Follower {
    float _a = 0, _r = 0, Value = 0;
    Follower(double attackS, double releaseS) {
        _a = (float)(1 - Math.Exp(-1.0 / (attackS * 48000)));
        _r = (float)(1 - Math.Exp(-1.0 / (releaseS * 48000)));
    }
    float Run(float x) {
        Value += (x - Value) * (x > Value ? _a : _r);
        if (Math.Abs(Value) < 1e-15f) Value = 0;
        return Value;
    }
};

struct HVoice;
struct Grain { double t0, f; float amp, pan; double len; };

class Haptics {
public:
    static constexpr int Rate = 48000;
    float Gain = 1.0f, SoundGain = 1.0f;
    float OutputGain = 1.25f;  // PS5 voice-coil port drive; tuned from console measurements so action transients
                               // stay dynamic instead of flat-topping tanh (HOS_PULSE_GAIN overrides)
    float MusicSuppress = 1.0f;  // upstream default: hold back sustained background music; HOS_PULSE_MUSIC
    bool DebugStats = false;
    std::atomic<float> Charge{0}, Impact{0}, LowImpact{0}, ImpactL{0}, ImpactR{0};
    std::atomic<bool> Aiming{false}, Rubber{false};
    float LowBoost = 1.0f;
    std::atomic<float> Pull{-1.0f};
    float FxScale = 1.0f;
    float Loops[kLoopCount] = {};
    float LoopSpeed = 0;
    float SwimRate = 0.8f, HoofRate = 2.0f, NoteHz = 200.0f;
    bool RainRoof = false, Muffle = false;
    double HoofPhase = 0, SwimPhase = 0;
    float MotorUp = 0, WarmPan = 0, DangerPan = 0, MistPan = 0, GhostPan = 0, DragPan = 0, HoofPan = 0;

    Haptics();
    void Play(Fx fx, float strength = 1.0f, int n = 1, float pan = 0.0f);
    void Duck(int ms);
    void Hush(int ms);
    void Reset();
    /* the game's stereo 48 kHz mix, fed from nn_audio's renderer thread */
    void Capture(const int16_t *pcm, int frames, int channels);
    /* render `frames` stereo S16 haptic samples (left/right voice coils) */
    void Render(int16_t *stereo, int frames);

    double HoofPhaseValue() const { return HoofPhase; }
    double SwimPhaseValue() const { return SwimPhase; }

private:
    struct Side {
        Biquad Lp1 = Biquad::LowPass(140), Lp2 = Biquad::LowPass(140);
        Biquad MHp = Biquad::HighPass(180), MLp = Biquad::LowPass(1200);
        Biquad Hp1 = Biquad::HighPass(1800), Hp2 = Biquad::HighPass(1800);
        Biquad GrainDull = Biquad::BandPass(190, 1.4), GrainBright = Biquad::BandPass(330, 1.6);
        Follower LowF{0.002, 0.040}, MidF{0.001, 0.030}, HighF{0.0007, 0.018};
        Follower LowS{0.150, 0.600}, MidS{0.150, 0.600}, HighS{0.150, 0.600};
        Follower GateL{0.001, 0.060}, GateM{0.001, 0.050}, GateH{0.0005, 0.035};
        double Phase = 0;
    };
    Side _l, _r2;
    float _normLow = 0, _normMid = 0, _normHigh = 0;
    static constexpr float RefLow = 0.12f, RefMid = 0.08f, RefHigh = 0.04f;
    static constexpr float FloorLow = 0.012f, FloorMid = 0.008f, FloorHigh = 0.004f;

    float SoundSide(Side &s, float x, float bright, bool right);
    static float Onset(float fast, float slow, float thr, float floor);
    void RenderLoops(float &l, float &r);
    void UpdateDuck();
    float Tune(const char *key, float def);
    float FxGain(Fx fx);
    float LoopGain(Loop lp);

    std::mutex _lock;
    float _ring[Rate * 2] = {};
    int64_t _w = 0, _r = 0;
    std::mutex _q_lock;
    std::vector<HVoice *> _pending;
    std::vector<HVoice *> _voices;
    std::unordered_map<std::string, float> _tuning;
    Random _rng{1};
    double _tension = 0, _creakPhase = 0, _t = 0;
    double _chargePhase = 0;
    float _loopLvl[kLoopCount] = {}, _loopGain[kLoopCount] = {};
    std::vector<Grain> _grains;
    double _swarmNext = 0, _flapPh = 0, _creakNext = 0, _motorPh = 0, _mistNext = 0;
    double _swimPh = 0, _hoofPh = 0, _notePh = 0, _sqPh = 0, _rainNext = 0, _bubNext = 0, _crackNext = 0, _fireNext = 0, _crawlPh = 0;
    Biquad _wMist = Biquad::BandPass(260, 1.2), _wRumL = Biquad::BandPass(38, 0.9), _wRumR = Biquad::BandPass(38, 0.9);
    Biquad _wFlowL = Biquad::BandPass(55, 0.9), _wFlowR = Biquad::BandPass(55, 0.9);
    Biquad _wAirL = Biquad::BandPass(120, 0.8), _wAirR = Biquad::BandPass(120, 0.8);
    Biquad _wGrind = Biquad::BandPass(70, 1.2), _wSlide = Biquad::BandPass(180, 1.0), _wWind = Biquad::BandPass(100, 0.7);
    std::atomic<int64_t> _duckUntil{0}, _hushUntil{0};
    float _duckLvl = 1.0f;
    float _peakIn = 0, _peakOut = 0;
    double _hoofPhaseStore = 0, _swimPhaseStore = 0;
    uint32_t _seed = 0;
    uint32_t _played[kFxCount] = {};
    long _stN = 0;
    float _stInPeak = 0, _stSndPeak = 0, _stMixPeak = 0;
    double _stInSq = 0, _stSndSq = 0, _stMixSq = 0;
    float N() { return (float)(_rng.NextDouble() * 2 - 1); }
    double Exp(double rate) { return -Math.Log(1 - _rng.NextDouble()) / Math.Max(rate, 0.01); }
    static float Hann(double t, double len) { return t < 0 || t > len ? 0 : (float)(0.5 - 0.5 * Math.Cos(2 * Math.PI * t / len)); }
};

void set_body(float rate, float weight, int material);
extern Haptics &hx();

} // namespace pulse
