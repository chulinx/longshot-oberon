// (longshot) Pulse of Time on PS5: reads OoT's state in-process (the game runs in this address space),
// drives haptics (input in host/dualsense/pulse_dsp.cpp), adaptive triggers and the lightbar.
// Ported from Balemuni/pulse-of-time (GPL-3.0-or-later). Game build 1.1.1 (E0F3CCFA) offsets are the same as
// the console's own ROM (the PS5 title is this build), main is loaded at 0x80000000.
#include "pulse.h"
#include "pulse_dsp.h"
#include "ps5/platform.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// host runtime helpers (hos_main.c / hos_mem.c)
extern "C" void hos_log(const char *fmt, ...);
extern "C" uint64_t hos_npad_buttons(uint64_t *age_ms);   /* host/nn_hid.c: the Switch word the game last read */
extern "C" int hos_mem_region(uint64_t addr, uint64_t size);
extern "C" void hos_sleep_ns(int64_t ns);
#ifndef A64_HOST_BASE
#define A64_HOST_BASE 0x1000000000ULL
#endif
#ifndef GP
#define GP(a) ((void *)(A64_HOST_BASE + (uint64_t)(a)))
#endif

// PS5 SDK calls (platform.c / link resolve these against libScePad, libSceAudioOut)
extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t format);
int sceAudioOutOutput(int32_t port, const void *samples);
int sceAudioOutClose(int32_t port);
int scePadSetTriggerEffect(int32_t handle, const void *param);
int scePadRead(int32_t handle, void *samples, int32_t capacity);
int scePadSetVibrationMode(int32_t handle, int32_t mode);
int scePadSetVibration(int32_t handle, const void *vibration);
int scePadSetLightBar(int32_t handle, const void *color);
}

// On the console the stderr->klog reader is unavailable, so mirror pulse's own log lines
// straight into a file the file manager can read (only while HOS_PULSE_STATS is on).
static void (*pulse_real_hos_log)(const char *, ...) = &hos_log;
namespace pulse { bool diag_enabled(); }
static void pulse_diag_log(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (pulse::diag_enabled()) {
        static FILE *f = nullptr;
        if (!f) f = fopen("/data/homebrew/PPSA93339/logs/pulse_diag.log", "a");
        if (f) { fputs(line, f); fputc('\n', f); fflush(f); }
    }
    pulse_real_hos_log("%s", line);
}
#define hos_log(...) pulse_diag_log(__VA_ARGS__)

namespace pulse {

static bool g_stats = false;
bool diag_enabled() { return g_stats; }

static int64_t ms_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static volatile int g_running = 0;
static volatile int g_started = 0;
static volatile int g_haptic_open = 0;   /* the VIBRATION audio port is ours: drop the game's legacy scePadSetVibration rumble */
static pthread_t g_tick_thread, g_hap_thread;

// ---------------------------------------------------------------------------------------------------------------
// guest memory
static inline bool mem_ok(uint64_t a, size_t n) { return a >= 0x10000 && hos_mem_region(a, (uint64_t)n) != 0; }
static uint64_t rd64(uint64_t a) { if (!mem_ok(a, 8)) return 0; uint64_t v; memcpy(&v, GP(a), 8); return v; }
static uint32_t rd32(uint64_t a) { if (!mem_ok(a, 4)) return 0; uint32_t v; memcpy(&v, GP(a), 4); return v; }
static int32_t rdi32(uint64_t a) { return (int32_t)rd32(a); }
static float rdf(uint64_t a) { if (!mem_ok(a, 4)) return 0; float v; memcpy(&v, GP(a), 4); return v; }
static uint8_t rdu8(uint64_t a) { if (!mem_ok(a, 1)) return 0; return *(const uint8_t *)GP(a); }
static bool rdstr(uint64_t a, char *out, size_t cap) {
    out[0] = 0;
    for (size_t i = 0; i + 1 < cap; i++) {
        if (!mem_ok(a + i, 1)) return false;
        char c = *(const char *)GP(a + i);
        out[i] = c;
        if (!c) return true;
    }
    out[cap - 1] = 0;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// game build 1.1.1 (E0F3CCFA) addresses (Oot.cs / GameData.cs / Daemon.cs in pulse-of-time)
/* main is the module after rtld: on the PS5 image it sits at 0x80020000 (0x80000000 is rtld; image.bin has
   MOD0 at file offset 0x3C6705C = main 0x80020000 + 0x3C4705C). The earlier 0x80000000 made game_ready()
   read the wrong bytes, so the whole game-state thread never ran. */
static const uint64_t kMain = 0x80020000ULL;
static const uint64_t kMod0 = 0x3C4705C, kVtLinkObj = 0x4B25E18, kVtParam = 0x4B63438, kCameraPtr = 0x4E98068;
static const uint64_t kWorldMgr = 0x4E7EAB0, kGdMgr = 0x4C7E180, kGdIntEntry = 0xC8, kActorMgr = 0x4E90D90;

static bool game_ready(void) {
    static int cached = -1;
    if (cached >= 0) return cached != 0;
    if (!mem_ok(kMain + kMod0, 4)) return false;
    cached = memcmp(GP(kMain + kMod0), "MOD0", 4) == 0 ? 1 : 0;
    if (!cached) cached = -1;   // guest pages may not be committed yet at the first seconds
    return cached == 1;
}
static float speed_h(float vx, float vz) { return sqrtf(vx * vx + vz * vz); }

static const char *verb_name(int v) {
    static const char *const names[] = {
#include "verbs_names.inc"
    };
    return v >= 0 && v < (int)(sizeof names / sizeof *names) ? names[v] : "-";
}
static int verb_lookup(const char *name) {
    for (int i = 0; i < 300; i++) { const char *n = verb_name(i); if (!strcmp(n, name)) return i; }
    return -1;
}

struct GameState {
    bool in_game = false;
    int life = -1, life_max = -1;
    float fov = 0, vx = 0, vy = 0, vz = 0, x = 0, y = 0, z = 0;
    uint64_t link = 0;
};
struct WorldState { int use = -1, sel = -1, seconds = -1; bool indoor = false, roof = false; };

static uint64_t link_actor(void) {
    static const uint64_t paths[][2] = {
        {0x4E371D0, 0x480}, {0x4E94858, 0x2E0}, {0x4E935B8, 0xEF8}, {0x4E94860, 0x328}, {0x4E94368, 0xD70}};
    for (auto &p : paths) {
        uint64_t holder = rd64(kMain + p[0]);
        uint64_t actor = holder ? rd64(holder + p[1]) : 0;
        if (actor && rd64(actor) == kMain + kVtLinkObj) return actor;
    }
    return 0;
}
static uint64_t comp_ptr(uint64_t actor) { uint64_t c = rd64(actor + 0x270); return c ? c : 0; }
static int actor_verb(uint64_t actor, int layer) {
    uint64_t bsa = rd64(rd64(actor + 0x270) + 0x188);
    uint64_t slot = bsa ? rd64(bsa + 0x1C0 + 8 * (uint64_t)layer) : 0;
    if (!slot) return -1;
    int v = rdi32(slot + 0x28);
    if (v == 0x11A) v = rdi32(slot + 0x4C);
    return v;
}
static int first_anim_name(uint64_t actor, char *out, size_t cap) {
    out[0] = 0;
    uint64_t a = rd64(rd64(rd64(rd64(actor + 0x270) + 0x40) + 0x18) + 0x18);
    if (!a) return 0;
    int count = std::min(rdi32(a + 0x18), 4);
    uint64_t arr = rd64(a + 0x20);
    if (count <= 0 || !arr) return 0;
    uint64_t cmd = rd64(arr);
    if (!cmd) return 0;
    uint64_t name = rd64(cmd + 0x10);
    if (name) rdstr(name, out, cap);
    return 1;
}
static GameState read_state(void) {
    GameState s;
    uint64_t link = link_actor();
    if (link) {
        uint64_t state = rd64(link + 8);
        uint64_t pars = state ? rd64(state + 0x6A0) : 0;
        if (pars) {
            uint64_t pl = rd64(pars + 0x1C10), pm = rd64(pars + 0x1C18);
            if (pl && rd64(pl) == kMain + kVtParam) s.life = rdi32(pl + 8);
            if (pm && rd64(pm) == kMain + kVtParam) s.life_max = rdi32(pm + 8);
        }
        uint64_t mgr = rd64(kMain + kCameraPtr), cam = mgr ? rd64(mgr + 0x68) : 0;
        if (cam) s.fov = rdf(cam + 0x130) * (180.0f / 3.1415926535f);
        s.x = rdf(link + 0x31C), s.y = rdf(link + 0x320), s.z = rdf(link + 0x324);
        uint64_t p = comp_ptr(link);
        for (uint64_t off : {0x50ULL, 0x20ULL, 0x10ULL, 0x8ULL}) p = p ? rd64(p + off) : 0;
        if (p && rd64(p) == kMain + 0x4C34F10) {
            uint64_t body = rd64(p + 0x20);
            if (body && rd64(body) == kMain + 0x4C34658) {
                s.vx = rdf(body + 0xE0), s.vy = rdf(body + 0xE4), s.vz = rdf(body + 0xE8);
            }
        }
        s.in_game = link != 0 && s.life_max > 0;
    }
    s.link = link;
    return s;
}
static WorldState read_world(uint64_t link) {
    WorldState w;
    uint64_t comps = link ? comp_ptr(link) : 0;
    uint64_t player = comps ? rd64(comps + 0x358) : 0;
    if (player && mem_ok(player + 0x7C0, 0x20)) {
        const uint8_t *b = (const uint8_t *)GP(player + 0x7C0);
        w.sel = (int32_t)(b[1] & 1 ? *(const int32_t *)(b + 0x1C) : *(const int32_t *)(b + 0x10));
        w.use = *(const int32_t *)(b + 0x18);
    }
    uint64_t env = comps ? rd64(comps + 0x460) : 0;
    if (env) {
        uint32_t f = rd32(env + 0xA8);
        w.indoor = (f >> 14 & 1) != 0, w.roof = (f >> 5 & 1) != 0;
    }
    uint64_t t = rd64(rd64(rd64(kMain + kWorldMgr) + 0x578) + 0xD48);
    if (t) {
        uint64_t c = t;
        if (mem_ok(c, 0x60)) {
            const uint8_t *b = (const uint8_t *)GP(c);
            w.seconds = *(const int32_t *)(b + ((b[9] >> 1 & 1) ? 0x50 : 0x20) + 8);
        }
    }
    return w;
}

// ---------------------------------------------------------------------------------------------------------------
// GameData (hashes; MurmurHash3_32 seed 0 of the field name)
static uint32_t hash32(const char *s) {
    const uint32_t c1 = 0xCC9E2D51u, c2 = 0x1B873593u;
    const uint8_t *b = (const uint8_t *)s;
    const size_t len = strlen(s);
    uint32_t h = 0;
    size_t i = 0;
    for (; i + 4 <= len; i += 4) {
        uint32_t k;
        memcpy(&k, b + i, 4);
        k *= c1, k = (k << 15) | (k >> 17), k *= c2;
        h ^= k, h = (h << 13) | (h >> 19), h = h * 5 + 0xE6546B64u;
    }
    uint32_t t = 0;
    switch (len & 3) {
    case 3: t ^= (uint32_t)b[i + 2] << 16;
    case 2: t ^= (uint32_t)b[i + 1] << 8;
    case 1: t ^= b[i]; h ^= ((t * c1) << 15) | ((t * c1) >> 17); h *= c2;
    }
    h ^= (uint32_t)len;
    h = (h ^ (h >> 16)) * 0x85EBCA6Bu;
    h = (h ^ (h >> 13)) * 0xC2B2AE35u;
    return h ^ (h >> 16);
}

class GameData {
public:
    enum Kind { Int = 0, Bool = 1, Float = 2, Enum = 3 };
    void init(uint64_t main) { _main = main; }
    void refresh_hashes(void) {
        if (!game_ready()) return;
        uint64_t mgr = rd64(rd64(_main + kGdMgr));
        if (!mgr) return;
        if (mgr == _mgr && _objects[0]) return;
        _mgr = mgr;
        static const uint64_t vtables[4] = {0, 0x4C1F140, 0x4C1F3C0, 0x4C1F500};
        static const int stride[4] = {0x28, 0x18, 0x28, 0x38}, off[4] = {0x1C, 0x16, 0x1C, 0x1C};
        for (int k = 0; k < 4; k++) {
            _index[k].clear(); _objects[k] = 0;
            uint64_t entry = 0;
            if (k == 0) entry = mgr + kGdIntEntry;
            else if (mem_ok(mgr, 0x800)) {
                const uint8_t *scan = (const uint8_t *)GP(mgr);
                for (int o = 0; o + 0x28 <= 0x800; o += 8)
                    if (*(const uint64_t *)(scan + o) == _main + vtables[k]) { entry = mgr + (uint64_t)o; break; }
            }
            if (!entry) continue;
            uint32_t count = rd32(entry + 8), size = rd32(entry + 0x24);
            uint64_t objects = rd64(entry + 0x10), table = rd64(entry + 0x18);
            if (!count || count > 0x10000 || !size || size > 0x100000 || !objects || !table) continue;
            if (!mem_ok(table, (size_t)size * 8)) continue;
            const uint8_t *raw = (const uint8_t *)GP(table);
            for (uint32_t i = 0; i < size; i++) {
                uint32_t h, idx;
                memcpy(&h, raw + i * 8, 4), memcpy(&idx, raw + i * 8 + 4, 4);
                if (h && idx < count) _index[k][h] = idx;
            }
            _objects[k] = objects;
            _stride[k] = stride[k], _poff[k] = off[k];
        }
        if (_index[0].empty()) _mgr = 0;
    }
    uint64_t addr(Kind k, uint32_t h) {
        if (!_mgr) refresh_hashes();
        auto it = _index[(int)k].find(h);
        if (it == _index[(int)k].end() || !_objects[(int)k]) return 0;
        return _objects[(int)k] + (uint64_t)it->second * (uint64_t)_stride[(int)k] + (uint64_t)_poff[(int)k];
    }
    int get_int(uint32_t h, int def = 0) { uint64_t a = addr(Int, h); return a ? rdi32(a) : def; }
    bool get_bool(uint32_t h, bool def = false) { uint64_t a = addr(Bool, h); return a ? rdu8(a) != 0 : def; }
    float get_float(uint32_t h, float def = 0) { uint64_t a = addr(Float, h); return a ? rdf(a) : def; }
    uint32_t get_enum(uint32_t h, uint32_t def = 0) { uint64_t a = addr(Enum, h); return a ? rd32(a) : def; }
    bool has(Kind k, uint32_t h) { return addr(k, h) != 0; }
    bool get_str(uint32_t h, char *out, size_t cap) {
        out[0] = 0;
        if (!_mgr) refresh_hashes();
        if (!_mgr) return false;
        uint64_t e = _mgr + 0x608;
        uint32_t count = rd32(e + 8), size = rd32(e + 0x24);
        uint64_t objects = rd64(e + 0x10), table = rd64(e + 0x18);
        if (!count || !size || count > 0x10000 || size > 0x100000 || !objects || !table) return false;
        if (!mem_ok(table, (size_t)size * 8)) return false;
        const uint8_t *t = (const uint8_t *)GP(table);
        uint32_t slot = h % size;
        for (uint32_t i = 0; i < size; i++, slot = slot + 1 >= size ? 0 : slot + 1) {
            uint32_t hh, idx;
            memcpy(&hh, t + slot * 8, 4), memcpy(&idx, t + slot * 8 + 4, 4);
            if (!hh) return false;
            if (hh != h) continue;
            if (idx >= count) return false;
            uint64_t text = rd64(objects + (uint64_t)idx * 0x108ULL + 0x68);
            return text && rdstr(text, out, cap);
        }
        return false;
    }
private:
    uint64_t _main = 0, _mgr = 0;
    std::unordered_map<uint32_t, uint32_t> _index[4];
    uint64_t _objects[4] = {};
    int _stride[4] = {0x28, 0x18, 0x28, 0x38}, _poff[4] = {0x1C, 0x16, 0x1C, 0x1C};
};

// ---------------------------------------------------------------------------------------------------------------
// DualSense trigger effects (11-byte raw blocks, as upstream) and conversion to PS5 scePadSetTriggerEffect
struct Raw { uint8_t b[11]; };
static Raw raw_off(void) { Raw r{}; r.b[0] = 0x05; return r; }
static Raw raw_feedback(int start, int strength) {
    Raw r{};
    if (strength <= 0) return raw_off();
    uint32_t zones = 0, force = 0;
    for (int i = std::clamp(start, 0, 9); i < 10; i++) { zones |= 1u << i; force |= (uint32_t)((strength - 1) & 7) << (3 * i); }
    r.b[0] = 0x21, r.b[1] = (uint8_t)zones, r.b[2] = (uint8_t)(zones >> 8);
    r.b[3] = (uint8_t)force, r.b[4] = (uint8_t)(force >> 8), r.b[5] = (uint8_t)(force >> 16), r.b[6] = (uint8_t)(force >> 24);
    return r;
}
static Raw raw_vibration(int start, int amp, int freq) {
    Raw r{};
    if (amp <= 0 || freq <= 0) return raw_off();
    uint32_t zones = 0, amps = 0;
    for (int i = std::clamp(start, 0, 9); i < 10; i++) { zones |= 1u << i; amps |= (uint32_t)((amp - 1) & 7) << (3 * i); }
    r.b[0] = 0x26, r.b[1] = (uint8_t)zones, r.b[2] = (uint8_t)(zones >> 8);
    r.b[3] = (uint8_t)amps, r.b[4] = (uint8_t)(amps >> 8), r.b[5] = (uint8_t)(amps >> 16), r.b[6] = (uint8_t)(amps >> 24);
    r.b[9] = (uint8_t)std::clamp(freq, 1, 255);
    return r;
}
static Raw raw_slope(int start, int end, int from, int to) {
    start = std::clamp(start, 0, 9), end = std::clamp(end, start, 9);
    uint32_t zones = 0, force = 0;
    for (int i = start; i <= end; i++) {
        int s = end == start ? to : from + (to - from) * (i - start) / (end - start);
        if (s <= 0) continue;
        zones |= 1u << i, force |= (uint32_t)((s - 1) & 7) << (3 * i);
    }
    if (!zones) return raw_off();
    Raw r{}; r.b[0] = 0x21, r.b[1] = (uint8_t)zones, r.b[2] = (uint8_t)(zones >> 8);
    r.b[3] = (uint8_t)force, r.b[4] = (uint8_t)(force >> 8), r.b[5] = (uint8_t)(force >> 16), r.b[6] = (uint8_t)(force >> 24);
    return r;
}
static Raw raw_weapon(int start, int end, int strength) {
    if (strength <= 0) return raw_off();
    start = std::clamp(start, 2, 7), end = std::clamp(end, start + 1, 8);
    uint32_t mask = (1u << start) | (1u << end);
    Raw r{}; r.b[0] = 0x25, r.b[1] = (uint8_t)mask, r.b[2] = (uint8_t)(mask >> 8), r.b[3] = (uint8_t)(std::clamp(strength, 1, 8) - 1);
    return r;
}
static Raw raw_bow(int start, int end, int strength, int snap) {
    start = std::clamp(start, 0, 8), end = std::clamp(end, start + 1, 8);
    uint32_t zones = (1u << start) | (1u << end);
    uint32_t force = (uint32_t)((std::clamp(strength, 1, 8) - 1) & 7) | (uint32_t)(((std::clamp(snap, 1, 8) - 1) & 7) << 3);
    Raw r{}; r.b[0] = 0x22, r.b[1] = (uint8_t)zones, r.b[2] = (uint8_t)(zones >> 8), r.b[3] = (uint8_t)force, r.b[4] = (uint8_t)(force >> 8);
    return r;
}
static Raw raw_machine(int start, int end, int ampA, int ampB, int freq, int period) {
    start = std::clamp(start, 0, 8), end = std::clamp(end, start + 1, 9);
    uint32_t zones = (1u << start) | (1u << end);
    uint32_t amps = (uint32_t)(std::clamp(ampA, 0, 7) & 7) | (uint32_t)((std::clamp(ampB, 0, 7) & 7) << 3);
    Raw r{}; r.b[0] = 0x27, r.b[1] = (uint8_t)zones, r.b[2] = (uint8_t)(zones >> 8), r.b[3] = (uint8_t)amps,
               r.b[4] = (uint8_t)std::clamp(freq, 1, 255), r.b[5] = (uint8_t)std::clamp(period, 0, 255);
    return r;
}
static bool raw_equal(const Raw &a, const Raw &b) { return memcmp(a.b, b.b, 11) == 0; }
static Raw raw_scale(const Raw &e, float k) {   /* Effects.Scale: per-trigger strength from tuning */
    if (fabsf(k - 1.0f) < 0.01f || (e.b[0] != 0x21 && e.b[0] != 0x22 && e.b[0] != 0x25)) return e;
    if (k < 0.05f) return raw_off();
    Raw s = e;
    auto F = [&](int strength, float kk) { return std::clamp((int)lroundf(strength * kk), 1, 8); };
    switch (s.b[0]) {
    case 0x21: {
        uint32_t zones = (uint32_t)s.b[1] | ((uint32_t)s.b[2] << 8);
        uint32_t force = (uint32_t)s.b[3] | ((uint32_t)s.b[4] << 8) | ((uint32_t)s.b[5] << 16) | ((uint32_t)s.b[6] << 24);
        uint32_t scaled = 0;
        for (int i = 0; i < 10; i++)
            if (zones >> i & 1) scaled |= (uint32_t)(F((int)((force >> (3 * i)) & 7) + 1, k) - 1) << (3 * i);
        s.b[3] = (uint8_t)scaled, s.b[4] = (uint8_t)(scaled >> 8), s.b[5] = (uint8_t)(scaled >> 16), s.b[6] = (uint8_t)(scaled >> 24);
        break;
    }
    case 0x25: s.b[3] = (uint8_t)(F(s.b[3] + 1, k) - 1); break;
    case 0x22: s.b[3] = (uint8_t)((F((s.b[3] & 7) + 1, k) - 1) | (F(((s.b[3] >> 3) & 7) + 1, k) - 1) << 3); break;
    }
    return s;
}

static uint32_t raw_zones(const Raw &r) { return (uint32_t)r.b[1] | ((uint32_t)r.b[2] << 8); }
static void put_mode(uint8_t *p, int trigger, const Raw &e) {
    std::memset(p, 0, 120);
    p[0] = 0x03;   // both L2 (bit 0) and R2 (bit 1) written
    uint8_t *d = p + 16 + 56 * trigger;   // command block at +8, its data 8 bytes in
    uint32_t mode = 0;
    switch (e.b[0]) {
    case 0x21: {   // feedback / slope: PS5 mode 1 resists from one position at one strength
        uint32_t z = raw_zones(e);
        if (!z) break;
        uint32_t force = (uint32_t)e.b[3] | ((uint32_t)e.b[4] << 8) | ((uint32_t)e.b[5] << 16) | ((uint32_t)e.b[6] << 24);
        int s = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) { s = i; break; }
        int st = (int)((force >> (3 * s)) & 7) + 1;
        mode = 1;
        d[0] = (uint8_t)std::clamp(s, 0, 9);
        d[1] = (uint8_t)std::clamp(st, 1, 8);
        break;
    }
    case 0x22: {   // bow / slingshot: like L2, a steady resistance instead of a gun-trigger break
        uint32_t z = raw_zones(e);
        if (!z) break;
        int s = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) { s = i; break; }
        int fs = (e.b[3] & 7) + 1, fe = ((e.b[3] >> 3) & 7) + 1;
        mode = 1;
        d[0] = (uint8_t)std::clamp(s, 0, 9);
        d[1] = (uint8_t)std::clamp(std::max(fs, fe), 1, 8);
        break;
    }
    case 0x25: {   // weapon: steady resistance from the start zone (no break/click)
        uint32_t z = raw_zones(e);
        if (!z) break;
        int s = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) { s = i; break; }
        mode = 1;
        d[0] = (uint8_t)std::clamp(s, 0, 9);
        d[1] = (uint8_t)std::clamp((int)e.b[3] + 1, 1, 8);
        break;
    }
    case 0x26: {   // vibration: position, amplitude, frequency
        uint32_t z = raw_zones(e);
        if (!z) break;
        int s = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) { s = i; break; }
        uint32_t amps = (uint32_t)e.b[3] | ((uint32_t)e.b[4] << 8) | ((uint32_t)e.b[5] << 16) | ((uint32_t)e.b[6] << 24);
        mode = 3;
        d[0] = (uint8_t)std::clamp(s, 0, 9);
        d[1] = (uint8_t)std::clamp((int)((amps >> (3 * s)) & 7) + 1, 1, 8);
        d[2] = (uint8_t)std::clamp((int)(e.b[9] ? e.b[9] : 30), 1, 255);
        break;
    }
    case 0x23: {   // galloping: approximate with vibration at the given frequency
        uint32_t z = raw_zones(e);
        if (!z) break;
        int s = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) { s = i; break; }
        mode = 3;
        d[0] = (uint8_t)std::clamp(s, 0, 9);
        d[1] = 5;
        d[2] = (uint8_t)std::clamp((int)(e.b[4] ? e.b[4] : 20), 1, 255);
        break;
    }
    case 0x27: {   // machine: approximate with vibration at the given frequency
        uint32_t z = raw_zones(e);
        if (!z) break;
        int s = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) { s = i; break; }
        int a = std::max((e.b[3] & 7), ((e.b[3] >> 3) & 7)) + 1;
        mode = 3;
        d[0] = (uint8_t)std::clamp(s, 0, 9);
        d[1] = (uint8_t)std::clamp(a, 1, 8);
        d[2] = (uint8_t)std::clamp((int)(e.b[4] ? e.b[4] : 30), 1, 255);
        break;
    }
    default: break;
    }
    uint32_t m = mode;
    std::memcpy(p + 8 + 56 * trigger, &m, 4);
}

struct Quad {
    struct Ev { float l, r; int freq; int64_t start, end; bool decay, tremor; };
    std::vector<Ev> ev;
    int64_t frame = 0;
    void pulse(int64_t now, float ampL, float ampR, int freq, int ms, int delay = 0, bool decay = true, bool tremor = false) {
        if (ampL < 0.5f && ampR < 0.5f) return;
        ev.push_back({ampL, ampR, freq, now + delay, now + delay + ms, decay, tremor});
    }
    static void place(float side, float front, float strength, float &palm, float &pan, float &tl, float &tr) {
        float ahead = std::max(0.0f, front), behind = std::max(0.0f, -front);
        palm = strength * (0.5f + 0.5f * behind);
        pan = side;
        float trig = 8 * strength * ahead;
        tl = trig * std::clamp(1 - side, 0.0f, 1.0f);
        tr = trig * std::clamp(1 + side, 0.0f, 1.0f);
    }
    void apply(int64_t now, Raw &r, Raw &l) {
        frame++;
        float gain = 1.15f;   // triggers.tremor default
        float aL = 0, aR = 0; int fL = 40, fR = 40; bool tL = false, tR = false;
        for (int i = (int)ev.size() - 1; i >= 0; i--) {
            const Ev &e = ev[i];
            if (now >= e.end) { ev.erase(ev.begin() + i); continue; }
            if (now < e.start) continue;
            float k = e.decay ? 1 - (now - e.start) / (float)std::max<int64_t>(1, e.end - e.start) * 0.7f : 1;
            if (e.l * k > aL) { aL = e.l * k; fL = e.freq; tL = e.tremor; }
            if (e.r * k > aR) { aR = e.r * k; fR = e.freq; tR = e.tremor; }
        }
        aL *= gain, aR *= gain;
        bool odd = (frame & 1) == 1;
        if (aL >= 1 && !(tL && odd)) l = raw_vibration(0, (int)lroundf(std::min(8.0f, aL)), fL);
        if (aR >= 1 && !(tR && odd)) r = raw_vibration(0, (int)lroundf(std::min(8.0f, aR)), fR);
    }
};

// ---------------------------------------------------------------------------------------------------------------
// trigger / light output to the pad
static int32_t g_handle = -1;
static uint8_t g_trig_last[120];
static bool g_trig_sent = false;
static uint8_t g_light_last[3] = {255, 255, 255};
static bool g_light_sent = false;

static void raw_desc(const Raw &e, char *o, size_t cap) {
    uint32_t z = raw_zones(e);
    if (e.b[0] == 0x21) {
        uint32_t force = (uint32_t)e.b[3] | ((uint32_t)e.b[4] << 8) | ((uint32_t)e.b[5] << 16) | ((uint32_t)e.b[6] << 24);
        int mn = 99, mx = 0;
        for (int i = 0; i < 10; i++) if (z >> i & 1) {
            int st = (int)((force >> (3 * i)) & 7) + 1;
            if (st < mn) mn = st;
            if (st > mx) mx = st;
        }
        std::snprintf(o, cap, "fb(z%03x %d..%d)", z, mn == 99 ? 0 : mn, mx);
    } else if (e.b[0] == 0x25) std::snprintf(o, cap, "weapon(z%03x st%d)", z, e.b[3] + 1);
    else if (e.b[0] == 0x26) std::snprintf(o, cap, "vib(z%03x f%d)", z, e.b[9]);
    else if (e.b[0] == 0x22) std::snprintf(o, cap, "bow(z%03x)", z);
    else if (e.b[0] == 0x05) std::snprintf(o, cap, "off");
    else std::snprintf(o, cap, "0x%02x", e.b[0]);
}

static void send_triggers(const Raw &r, const Raw &l) {
    if (g_handle < 0) return;
    static Raw lastR, lastL; static bool have = false;
    if (have && raw_equal(lastR, r) && raw_equal(lastL, l)) return;
    lastR = r, lastL = l, have = true;
    if (g_stats) {
        static int64_t last_log = 0;
        const int64_t now = ms_now();
        if (now - last_log >= 250) {
            char dr[40], dl[40];
            raw_desc(r, dr, sizeof dr), raw_desc(l, dl, sizeof dl);
            hos_log("pulse: triggers R2=%s L2=%s", dr, dl);
            last_log = now;
        }
    }
    uint8_t p[120];
    put_mode(p, 0, l);   // PS5 trigger 0 = L2
    uint8_t p2[120];
    put_mode(p2, 1, r);  // PS5 trigger 1 = R2
    // merge both modes into one 120-byte call
    memcpy(p, p2, 8);                    // mask byte and reserved
    memcpy(p + 8 + 56, p2 + 8 + 56, 56);
    const int rc = scePadSetTriggerEffect(g_handle, p);
    if (rc < 0) {
        static int warned = 0;
        if (warned++ < 8) hos_log("pulse: scePadSetTriggerEffect failed 0x%08x (R2=%s)", (unsigned)rc, "");
    }
}
static void send_light(float r, float g, float b) {
    if (g_handle < 0) return;
    uint8_t c[4] = {(uint8_t)std::clamp((int)lroundf(r), 0, 255), (uint8_t)std::clamp((int)lroundf(g), 0, 255),
                    (uint8_t)std::clamp((int)lroundf(b), 0, 255), 0};
    if (g_light_sent && c[0] == g_light_last[0] && c[1] == g_light_last[1] && c[2] == g_light_last[2]) return;
    g_light_sent = true;
    memcpy(g_light_last, c, 3);
    const int rc = scePadSetLightBar(g_handle, c);
    if (rc < 0) {
        static int warned = 0;
        if (warned++ < 3) hos_log("pulse: scePadSetLightBar failed 0x%08x", (unsigned)rc);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// game state -> haptics / triggers / lights (condensed port of Daemon.cs + Actions.cs)
static const uint32_t H(const char *s) { return hash32(s); }

static int material_of(const std::string &map) {
    auto has = [&](const char *s) { return map.find(s) != std::string::npos; };
    if (has("WaterTemple") || has("Zora") || has("Lake") || has("JabuJabu")) return (int)Mat::Water;
    if (has("Ice") || has("Frozen")) return (int)Mat::Ice;
    if (has("FireTemple") || has("Crater") || has("Dodongo") || has("Volvagia")) return (int)Mat::Stone;
    if (has("Forest") || has("Kokiri") || has("LostWood") || has("Mido")) return (int)Mat::Grass;
    if (has("SpiritTemple") || has("Wasteland") || has("Desert") || has("Haunted")) return (int)Mat::Sand;
    if (has("ShadowTemple") || has("Graveyard") || has("Well")) return (int)Mat::Stone;
    if (has("Ganon") || has("FinalBattle")) return (int)Mat::Metal;
    if (has("Market") || has("Castle") || has("TempleOfTime")) return (int)Mat::Stone;
    return (int)Mat::Grass;
}

struct Daemon {
    GameData gd;
    std::unordered_map<std::string, int64_t> seen;
    std::unordered_map<uint32_t, uint32_t> prev_flags;
    std::unordered_map<uint32_t, int> prev_kills;
    bool flags_ready = false, kills_ready = false;
    int last_life = -1, last_ammo = -1, last_rupee = -1, last_mp = -1, last_max_life = -1;
    int last_nuts = -1, last_bombs = -1, last_chus = -1, last_sticks = -1;
    int last_sel = -1, last_hour = -1;
    std::string armor, boot, weapon, shield, map, last_anim;
    int prev_buttons = 0;
    int64_t flash_until = 0, flash_ms = 1; float flash_r = 255, flash_g = 255, flash_b = 255;
    int64_t next_beat = 0, next_rupee_fx = 0, last_heal_fx = 0, last_fill_fx = 0, last_mp_drop = 0;
    int64_t swing_since = -1, last_swing = 0, charge = 0; bool full_charge = false;
    int swing_dir = 1, combo = 0;
    int64_t aim_since = -1, aim_end = -1; bool was_aiming = false, dry_clicked = false, full_draw = false;
    bool was_paused = false, was_grabbed = false;
    int64_t square_down = -1, dead_until = 0, dead_at = -1, grabbed_until = 0;
    // a sword press that may still turn out to be a spin charge: the slash FX waits until ChargeWait is ruled out
    int64_t pending_swing = -1;
    int pending_dir = 1;
    float pending_cs = 1.0f, pending_light = 1.0f;
    bool pending_two = false, pending_ring = false;
    bool in_charge = false;   // the game is in ChargeWait: holding the sword button for a spin attack
    int last_l2 = 0, last_r2 = 0;
    int64_t fuse_until = 0;
    int wall_side = 1;
    int64_t last_tick_ms = 0, air_min_at = 0, jolt_until = 0, r_tick_until = 0, l_kick_until = 0;
    float min_vy = 0;
    double iron_ph = 0;
    bool in_air = false;
    Quad quad;
    std::string last_error;
    bool logged_ok = false;

    struct SceneColor { uint8_t r, g, b; bool valid; };
    SceneColor scene_color(const std::string &m) {
        auto has = [&](const char *s) { return m.find(s) != std::string::npos; };
        if (has("Dream")) return {150, 50, 255, true};
        if (has("Ganon") || has("FinalBattle")) return {200, 0, 20, true};
        if (has("FireTemple") || has("Crater") || has("Dodongo") || has("Volvagia")) return {255, 90, 10, true};
        if (has("JabuJabu")) return {210, 40, 70, true};
        if (has("IceCavern") || has("Ice")) return {110, 210, 255, true};
        if (has("WaterTemple") || has("Zora") || has("Lake")) return {20, 110, 255, true};
        if (has("ShadowTemple") || has("Well") || has("Graveyard")) return {90, 0, 150, true};
        if (has("SpiritTemple") || has("Colossus") || has("Wasteland") || has("Gerudo") || has("Desert")) return {235, 160, 40, true};
        if (has("ForestTemple") || has("LostWood") || has("Kokiri") || has("Forest")) return {20, 200, 60, true};
        if (has("TempleOfTime") || has("ShrineOfTime") || has("DoorOfTime")) return {255, 225, 160, true};
        return {0, 0, 0, false};
    }
    void flash(float r, float g, float b, int ms) {
        flash_r = r, flash_g = g, flash_b = b, flash_ms = ms, flash_until = ms_now() + ms;
    }
    void play(Fx fx, float st = 1.0f, int n = 1, float pan = 0.0f) { hx().Play(fx, st, n, pan); }

    void tick(void) {
        if (g_stats) {
            static int64_t next_hb = 0;
            const int64_t t = ms_now();
            if (t >= next_hb) {
                next_hb = t + 3000;
                int32_t hu = -1, hh = -1;
                const bool pad_ok = pad_player_ids(0, &hu, &hh);
                hos_log("pulse: tick alive ready=%d pad=%d handle=%d", (int)game_ready(), (int)pad_ok, (int)hh);
            }
        }
        if (!game_ready()) return;
        gd.init(kMain);
        // pad owner / handle (the same player 0 platform.c drives)
        int32_t user = -1, handle = -1;
        if (!pad_player_ids(0, &user, &handle) || handle < 0) return;
        if (g_handle != handle) { g_handle = handle; g_trig_sent = g_light_sent = false; }
        if (!logged_ok) {
            logged_ok = true;
            hos_log("pulse: running (main %#llx, pad handle %d, user %d)", (unsigned long long)kMain, (int)handle, (int)user);
        }
        const int64_t now = ms_now();
        const float dt = last_tick_ms ? std::clamp((now - last_tick_ms) / 1000.0f, 0.005f, 0.2f) : 0.016f;
        last_tick_ms = now;
        // platform pad_player keeps the last sample: scePadRead returns 0 when the pad produced no new sample
        // since the previous tick; reading it raw made held/R2 flicker to zero every other frame.
        struct pad gp{};
        pad_player(0, &gp);
        struct { uint32_t held; float l2, r2; } p{gp.held, gp.l2, gp.r2};
        const float pull = p.r2;
        if (g_stats) {
            static uint32_t last_held = 0;
            if (p.held != last_held) {
                last_held = p.held;
                hos_log("pulse: pad held 0x%08x l2=%.2f r2=%.2f", p.held, p.l2, p.r2);
            }
        }
        // Follow the word the game itself reads (Switch bits, after the Controls page's bindings / layout preset):
        // remapping a control (e.g. sword on another button) moves its haptics with it. No game read for 200 ms: none.
        uint64_t nsw = 0;
        {
            uint64_t age = ~0ULL;
            nsw = hos_npad_buttons(&age);
            if (age > 200) nsw = 0;
        }
        int buttons = 0;
        if (nsw & (1ULL << 2)) buttons |= 1 | 4;   // Switch X = the game's N64 B (console telemetry 2026-12-27): sword, charge, back
        if (nsw & (1ULL << 1)) buttons |= 2;       // Switch B = the game's N64 A: action / confirm (also advances text)
        if (nsw & (1ULL << 3)) buttons |= 8;       // flute note: Switch Y
        if (nsw & (1ULL << 0)) buttons |= 64;      // flute note: Switch A
        if (nsw & (1ULL << 6)) buttons |= 16;      // flute note: Switch L
        if (nsw & (1ULL << 7)) buttons |= 32;      // flute note: Switch R
        const bool released_l = (p.held & PAD_L1) == 0 && (p.held & PAD_R1) == 0;

        GameState s = read_state();
        if (g_stats) {
            static int64_t next_st = 0;
            static int last_in = -1;
            if (now >= next_st || (int)s.in_game != last_in) {
                next_st = now + 3000; last_in = s.in_game;
                hos_log("pulse: state in_game=%d life=%d/%d fov=%.1f link=0x%llx", (int)s.in_game, s.life, s.life_max, s.fov, (unsigned long long)s.link);
            }
        }
        if (!s.in_game) { send_light(20, 20, 40); send_triggers(raw_off(), raw_off()); return; }

        // ---------- strings / world / verbs ----------
        char buf[128];
        if (gd.get_str(H("Sequence_CurrentBanc"), buf, sizeof buf)) map = buf;
        if (gd.get_str(H("PlayerStatus.EquipArmor"), buf, sizeof buf)) armor = buf;
        if (gd.get_str(H("PlayerStatus.EquipBoot"), buf, sizeof buf)) boot = buf;
        if (gd.get_str(H("PlayerStatus.EquipWeapon"), buf, sizeof buf)) weapon = buf;
        if (gd.get_str(H("PlayerStatus.EquipShield"), buf, sizeof buf)) shield = buf;
        int verbs[5] = {-1, -1, -1, -1, -1};
        for (int i = 0; i < 5; i++) verbs[i] = actor_verb(s.link, i);
        char anim[64] = "";
        first_anim_name(s.link, anim, sizeof anim);
        WorldState world = read_world(s.link);
        const bool iron = boot.find("HeavyBoot") != std::string::npos, hover = boot.find("HoverBoot") != std::string::npos;
        const bool sword = !weapon.empty(), child = gd.get_bool(H("Sequence_IsChildhood"), false);
        const bool paused = gd.get_bool(H("Sequence_IsPause"), false) || gd.get_bool(H("Sequence_IsPreGamePause"), false) ||
                            gd.get_int(H("Sequence_GamePauseRequestCount"), 0) > 0;
        const bool loading = gd.get_bool(H("Sequence_IsLoadingBanc"), false);
        if (loading) return;
        // active verbs with the upstream 150 ms latch
        for (int i = 0; i < 5; i++) if (verbs[i] > 0) seen[verb_name(verbs[i])] = now;
        std::vector<std::string> active;
        for (auto it = seen.begin(); it != seen.end();) {
            if (now - it->second > 150) it = seen.erase(it);
            else { active.push_back(it->first); ++it; }
        }
        static std::vector<std::string> prev_active;
        auto has = [&](const char *v) { for (auto &a : active) if (a == v) return true; return false; };
        auto entered = [&](const char *v) {
            bool inNow = has(v), inPrev = false;
            for (auto &a : prev_active) if (a == v) { inPrev = true; break; }
            return inNow && !inPrev;
        };
        auto entered_any = [&](std::initializer_list<const char *> vs) { for (auto v : vs) if (entered(v)) return true; return false; };
        auto has_any = [&](std::initializer_list<const char *> vs) { for (auto v : vs) if (has(v)) return true; return false; };
        const float speed = speed_h(s.vx, s.vz);
        const bool in_event = anim[0] && !strncmp(anim, "Evt", 3);
        const bool talk = has("Talk") || has("Listen");
        const bool swim = has("Swim"), under = has_any({"Dive", "QuickDive", "WaterDive", "AirDive", "GuideDive"});
        const bool climb = has_any({"Climb", "ClimbLadder"}), cliff = has("CliffHold");
        const bool push = has("GrabPushPull"), lift = has("Lift") || has("PreLift"), crawl = has("Crawl");
        const bool slide = has_any({"Slide", "SlippingDown"}), hook = has_any({"HookshotShoot", "UseHookshot"});
        const bool ride = has("Ride"), fishing = has("Fishing");
        const bool music = has("PlayMusic") || strstr(anim, "Ocarina") != nullptr;
        const bool falling = has("Fall") && s.vy < -4.0f;
        const bool busy = music || talk || has("Sleep") || in_event;
        const bool hands_busy = climb || cliff || crawl || push || lift || (swim && !under) || hook;

        // ---------- GameData deltas ----------
        const int life = s.life, max_life = s.life_max;
        const int ammo = child ? gd.get_int(H("PouchData.Item_DekuSeed.StockNum"), 0) : gd.get_int(H("PouchData.Item_Arrow_Normal.StockNum"), 0);
        const int rupee = gd.get_int(H("PlayerStatus.CurrentRupee"), -1), mp = gd.get_int(H("PlayerStatus.MP"), -1);
        const int max_mp = gd.get_int(H("PlayerStatus.MPMax"), 0);
        const bool critical = life > 0 && life <= 4;

        // animation one-shots (first animation command changed to `name` this tick)
        auto ent_anim = [&](const char *name) { return anim[0] && !strcmp(anim, name) && last_anim != name; };

        // ---------- one-shot action reactions (Actions.cs) ----------
        if (entered("Rolling")) { play(Fx::Roll); quad.pulse(now, 4, 0, 40, 60); quad.pulse(now, 0, 4, 40, 60, 150); }
        if (entered("BackFlip")) play(Fx::Flip, 1, 1);
        if (entered("SideStep")) play(Fx::Flip, 0.8f, 1 + (int)(now & 1));
        if (entered_any({"Jump", "StepJump", "CliffHoldJump", "RideJump"})) play(Fx::Jump);
        if (entered("WaterJump") || (under && entered_any({"Dive", "QuickDive"}))) play(Fx::Splash);
        if (entered("Clamber")) { play(Fx::Grip, 1, 1, -0.7f); play(Fx::Lift); }
        if (entered_any({"JumpAttack", "FallAttack"})) { play(Fx::Slam); quad.pulse(now, 8, 8, 35, 150, 200); }
        if (entered("ThrustAttack")) { play(Fx::Thrust); quad.pulse(now, 2, 7, 70, 60); }
        if (entered_any({"DashAttack", "LargeAttack"})) play(Fx::Swing, 1.2f, 1);
        if (entered("LockOnWait") || entered("LockOnMove")) play(Fx::LockOn, 1, 1, -0.4f);
        if (entered("OpenDoor")) { play(Fx::DoorOpen); quad.pulse(now, 4, 4, 25, 700, 0, false, true); }
        if (entered("BootsChange")) play(Fx::BootsClunk);
        if (entered_any({"Lift", "PreLift"})) play(Fx::Lift);
        if (entered("Throw")) play(Fx::Throw);
        if (entered("Put")) play(Fx::Put);
        if (entered("UseEmptyBottle")) play(Fx::Bottle);
        if (entered("UseDinFire")) play(Fx::DinFire);
        if (entered("UseNayruLove")) play(Fx::Nayru);
        if (entered("UseWarpItem")) play(Fx::Farore);
        if (entered_any({"HookshotShoot", "UseHookshot"})) play(Fx::HookshotFire);
        if (entered("InterruptBoomerang")) play(Fx::Boomerang);
        if (entered("BoomerangCatch")) play(Fx::BoomerangCatch);
        if (entered_any({"InterruptGuard", "InterruptCrouchGuard", "InterruptNayruLoveGuard"})) { play(Fx::ShieldBlock, 1, 1, -0.6f); quad.pulse(now, 8, 3, 35, 140, 0, true, true); }
        if (entered_any({"InterruptGuardJustRepelled", "InterruptGuardAndRiposte"})) { play(Fx::Perfect, 1, 1, -0.5f); flash(255, 255, 255, 150); }
        if (entered_any({"InterruptGuardBreak", "InterruptNayruLoveGuardBreak"})) play(Fx::GuardBreak);
        if (entered("InterruptRepelled")) { play(Fx::Repelled, 1, 1, 0.5f); quad.pulse(now, 0, 8, 90, 90); }
        if (entered_any({"InterruptHugeHit", "InterruptSmash", "InterruptCriticalHit"})) play(Fx::Down);
        if (entered_any({"InterruptDown", "InterruptDownDamage", "InterruptThrown", "InterruptThrownToOnGround"})) play(Fx::Down);
        if (entered_any({"InterruptBigFall", "InterruptFallDamage"})) play(Fx::Land, 1.3f);
        if (entered("InterruptStagger")) play(Fx::Stagger);
        if (entered_any({"InterruptStruggle", "Struggle"})) play(Fx::Struggle);
        if (entered("InterruptAbyssFall")) play(Fx::Abyss);
        if (entered_any({"InterruptFrozenBreak", "BreakFrozen"})) play(Fx::Shatter);
        if (entered("InterruptLightArrow") || entered("InterruptOcarinaNotice")) play(Fx::Chime);
        if (entered_any({"InterruptSongOfTheStormNoticeOutside", "InterruptSongOfTheStormNoticeInside"})) { play(Fx::Thunder); flash(230, 230, 255, 200); quad.pulse(now, 6, 6, 30, 400, 0, true, true); }
        if (entered("Drawn")) { play(Fx::SwordDraw); quad.pulse(now, 0, 5, 60, 70, 200); }
        if (entered("Sheathed")) { play(Fx::Sheathe); quad.pulse(now, 0, 3, 80, 40, 120); }
        if ((talk || (anim[0] && !strncmp(anim, "EvtTalk", 7))) && (buttons & 2) && !(prev_buttons & 2)) play(Fx::TextTick);
        if (entered("Dash")) { play(Fx::Dash); quad.pulse(now, 3, 3, 45, 90); }
        if (entered("DodgeAttack")) { play(Fx::Dodge); quad.pulse(now, 4, 0, 80, 60); }
        if (entered("BackStep")) { play(Fx::Dodge, 0.9f); quad.pulse(now, 2, 2, 60, 50, 60); }
        if (entered("WallJump")) { wall_side = -wall_side; play(Fx::WallKick, 1, 1, 0.7f * wall_side); quad.pulse(now, wall_side < 0 ? 6 : 0, wall_side > 0 ? 6 : 0, 60, 70); }
        if (entered("WallSlip")) play(Fx::Slip, 0.7f);
        if (entered_any({"ContinuousJump01", "ContinuousJump02", "TurnJump"})) play(Fx::ChainJump);
        if (entered("SlideLand")) play(Fx::SlideLand);
        if (entered("QuickTurn")) play(Fx::QuickTurn);
        if (entered("RideJumpAttack")) { play(Fx::Slam, 1.2f); quad.pulse(now, 8, 8, 35, 150, 200); }
        if (entered("InterruptCrashedByObject")) { play(Fx::Crash); quad.pulse(now, 8, 8, 35, 140); flash(255, 255, 255, 120); }
        if (entered("InterruptSlip")) play(Fx::Slip);
        if (entered_any({"InterruptFallFromRidable", "ForceDismount"})) play(Fx::Down, 1.2f);
        if (entered("InterruptDrown")) play(Fx::DeathDrown, 0.8f);
        if (entered("InterruptHammer")) { play(Fx::Hammer); quad.pulse(now, 8, 8, 30, 160); }
        // Megaton Hammer: the game's own swing plays CutS1 then CutHammerAfter (the blow has landed; console
        // telemetry 2026-12-27); world.use is not an ItemID there (it read 7 during the hammer)
        if (ent_anim("CutHammerAfter")) {
            play(Fx::Hammer, 1.25f);
            quad.pulse(now, 8, 8, 30, 170);
            quad.pulse(now, 8, 8, 55, 80, 90);
            if (g_stats) hos_log("pulse: hammer down (anim)");
        }
        if (entered("PickUp")) { play(Fx::PickUp); if (g_stats) hos_log("pulse: verb PickUp"); }
        if (entered("AttachChemical") || entered("InterruptLightChemical")) { play(Fx::Ignite); flash(255, 140, 40, 300); }
        if (entered("Fishing")) play(Fx::Cast);
        if (entered("ChangeLure")) play(Fx::PickUp);
        if (entered_any({"InterruptRestraintRideOnPlayer", "InterruptRestraintRideOnEnemy", "InterruptRestraintRideOnSword"})) grabbed_until = std::max(grabbed_until, now + 300);
        if (entered("InterruptTerror")) play(Fx::Terror);
        bool grabbed = now < grabbed_until;
        if (grabbed && !was_grabbed) { play(Fx::Grabbed); quad.pulse(now, 8, 8, 30, 120); }
        if (grabbed && (buttons & ~prev_buttons & 0x3F)) { play(Fx::Struggle, 0.6f); }
        if (!grabbed && was_grabbed) play(Fx::Breakfree);
        was_grabbed = grabbed;

        // ---------- continuous loops (Actions.cs) ----------
        auto &h = hx();
        auto set_loop = [&](Loop l, float v) { h.Loops[(int)l] = v; };
        set_loop(Loop::Swim, swim && !under ? 0.5f + std::min(0.5f, speed / 4.0f) : 0);
        h.SwimRate = 0.5f + speed * 0.25f;
        set_loop(Loop::Underwater, under ? 0.6f + 0.7f * std::min(1.0f, 0.5f) : 0);
        h.Muffle = under;
        set_loop(Loop::FallWind, falling ? std::clamp((-s.vy - 4.0f) / 12.0f, 0.1f, 1.0f) : 0);
        set_loop(Loop::Burn, has("InterruptCombust") ? 1.0f : 0);
        set_loop(Loop::Frozen, has_any({"InterruptFrozen", "FrozenInIce", "FeelCold"}) ? 1.0f : 0);
        set_loop(Loop::Shock, has_any({"InterruptShock", "InterruptParalyze", "InterruptSleepParalysis"}) ? 1.0f : 0);
        set_loop(Loop::Squeeze, has("InterruptEaten") ? 1.0f : 0);
        set_loop(Loop::Wind, has_any({"InterruptStrongGust", "InterruptWeakGust", "InterruptGust"}) ? 0.8f : 0);
        set_loop(Loop::Strain, cliff ? std::min(1.0f, 0.3f + (now % 4000) / 4000.0f) : 0);
        set_loop(Loop::Grind, push && speed > 0.05f ? 0.7f : push ? 0.15f : 0);
        set_loop(Loop::Slide, slide ? 0.8f : 0);
        set_loop(Loop::Crawl, crawl && speed > 0.1f ? 0.7f : 0);
        h.LoopSpeed = speed;
        set_loop(Loop::Hooves, ride && speed > 1 ? std::min(1.0f, 0.35f + speed / 14.0f) : 0);
        h.HoofRate = std::clamp(speed / 4.5f, 1.1f, 4.0f);
        set_loop(Loop::Rock, map.find("ShadowTemple") != std::string::npos && map.find("Ship") != std::string::npos ? 0.8f : 0);
        set_loop(Loop::Quake, map.find("Ganon") != std::string::npos && gd.get_bool(H("EscapeFromCrumblingGanonCastle_StartFireTrap_3F"), false) ? 0.55f : 0);
        // ocarina: each note button pitches the loop while held (Actions.cs); with the ocarina merely out the loop is silent
        float note_loop = 0.0f;
        if (music) {
            // the game's flute buttons (upstream Actions.cs Notes): Circle (Switch A), L1, R1, Square (Switch Y), Triangle (Switch X)
            if (buttons & 64) { h.NoteHz = 150; note_loop = 1.0f; }
            else if (buttons & 16) { h.NoteHz = 178; note_loop = 1.0f; }
            else if (buttons & 32) { h.NoteHz = 224; note_loop = 1.0f; }
            else if (buttons & 8) { h.NoteHz = 252; note_loop = 1.0f; }
            else if (buttons & 1) { h.NoteHz = 300; note_loop = 1.0f; }
            else h.NoteHz = 150;
            if (note_loop > 0.0f && !(prev_buttons & 0x7F)) play(Fx::NoteOn);
        }
        set_loop(Loop::Note, note_loop);
        h.HoofPan = std::clamp(-(pull - 0.5f) * 0.0f, -1.0f, 1.0f);

        // loops age out on their own (Actions.cs keeps them a little after the verb flickers): clear stale when not active
        static int64_t last_verb[32] = {}; (void)last_verb;
        for (Loop l = (Loop)0; l < Loop::Count; l = (Loop)((int)l + 1)) {
            int i = (int)l;
            // nothing else: set_loop assigned this frame's target; unset loops stay from previous frame: clear explicitly
        }
        // (the targets above cover all loops except those driven by Moments; clear the ones we do not set here)
        set_loop(Loop::Rain, 0);
        set_loop(Loop::Motor, 0); set_loop(Loop::Warmth, 0); set_loop(Loop::Danger, 0); set_loop(Loop::Mist, 0);
        set_loop(Loop::Sink, 0); set_loop(Loop::Swarm, 0); set_loop(Loop::Flap, 0); set_loop(Loop::Ghost, 0);
        set_loop(Loop::Drag, 0); set_loop(Loop::Fuse, now < fuse_until ? 1.0f : 0);

        // ---------- movement triggers (Actions.cs; overrides the default hand feel below) ----------
        Raw mr = raw_off(), ml = raw_off();
        bool move_r = false, move_l = false;
        auto set_move = [&](const Raw &x) { mr = x; ml = x; move_r = move_l = true; };
        if (swim && !under) set_move(speed > 3.5f ? raw_vibration(0, 3, 25) : raw_feedback(0, 2));
        if (under) set_move(raw_feedback(0, std::clamp(3 + (int)(5 * 0.9f), 3, 8)));
        if (climb) set_move(raw_feedback(0, 5));
        if (cliff) set_move(raw_feedback(0, 7));
        if (push) set_move(raw_feedback(0, 8));
        if (lift) set_move(raw_feedback(0, 6));
        if (crawl) set_move(raw_feedback(0, 3));
        if (slide) set_move(raw_vibration(0, 4, 40));
        if (falling) set_move(raw_vibration(0, std::clamp(1 + (int)((-s.vy - 4.0f) / 3.0f), 1, 6), 50));
        if (hook) { mr = raw_feedback(1, 3); move_r = true; }
        if (fishing) { mr = raw_feedback(2, 4); move_r = true; }
        if (has("InterruptCombust")) set_move(raw_vibration(0, 5, 90));
        if (has_any({"InterruptFrozen", "FrozenInIce", "FeelCold"})) set_move(raw_feedback(0, 8));
        if (has_any({"InterruptShock", "InterruptParalyze", "InterruptSleepParalysis"})) set_move(raw_vibration(0, 8, 120));
        if (has("InterruptEaten")) { int p = 3 + (int)(5 * (0.5 + 0.5 * sin(now / 1000.0 * 2 * 3.14159 * 1.2))); mr = raw_feedback(0, p); ml = raw_feedback(0, 11 - p); move_r = move_l = true; }
        if (grabbed) set_move(raw_feedback(0, 8));

        // ---------- aiming / bow / spin / swings ----------
        const bool at_aim = fabsf(s.fov - 40.0f) < 0.6f;
        aim_since = at_aim ? (aim_since < 0 ? now : aim_since) : -1;
        const bool aiming = aim_since >= 0 && now - aim_since >= 120 && !busy;
        const bool prev_aiming = was_aiming;
        if (was_aiming && !aiming) aim_end = now;
        was_aiming = aiming;
        if (g_stats && aiming != prev_aiming)
            hos_log("pulse: aiming %s (child=%d ammo=%d fov=%.1f)", aiming ? "start" : "end", (int)child, ammo, s.fov);
        h.Aiming = aiming && ammo > 0;
        h.Rubber = child;
        // Running makes the game's own low-frequency mix loud and continuous; hold it back so
        // the procedural footsteps stay discrete instead of blurring into a constant buzz.
        h.LowBoost = iron ? 1.45f : (speed > 3.5f ? 0.55f : 1.0f);
        h.Pull = aiming ? pull : -1.0f;
        if (aiming && ammo > 0) {
            if (pull >= 0.95f && !full_draw) { play(Fx::Detent); quad.pulse(now, 0, 3, 250, 20); full_draw = true; }
            if (pull < 0.85f) full_draw = false;
        } else full_draw = false;
        if (last_ammo >= 0 && ammo < last_ammo && (aiming || now - aim_end < 400)) play(child ? Fx::SlingRelease : Fx::BowRelease);
        else if (last_ammo >= 0 && ammo > last_ammo) play(Fx::AmmoGet);
        last_ammo = ammo;
        if (aiming && ammo == 0 && pull > 0.85f && !dry_clicked) { play(Fx::DryFire); dry_clicked = true; }
        if (pull < 0.5f) dry_clicked = false;

        const bool can_swing = sword && !aiming && !paused && !busy && !hands_busy;
        static const bool anim_log = []() { const char *e = getenv("HOS_PULSE_ANIMLOG"); return e && *e && strcmp(e, "0") != 0; }();
        if (g_stats && anim_log) {
            static char last_diag_anim[64] = "";
            if (strcmp(anim, last_diag_anim) != 0) {
                snprintf(last_diag_anim, sizeof last_diag_anim, "%s", anim);
                hos_log("pulse: anim %s (use=%d speed=%.2f)", anim, world.use, speed);
            }
        }
        if (g_stats) {
            static int64_t next_dbg = 0;
            if (now >= next_dbg) {
                next_dbg = now + 500;
                hos_log("pulse: dbg speed=%.2f sword=%d aiming=%d busy=%d hands=%d paused=%d charge=%d anim=%s weapon=%s",
                        speed, (int)sword, (int)aiming, (int)busy, (int)hands_busy, (int)paused, (int)charge, anim, weapon.c_str());
            }
        }
        const bool sword_down = (buttons & 1) != 0;
        if (can_swing && sword_down && !(prev_buttons & 1)) {
            square_down = now;
            in_charge = false;
            pending_swing = -1;
            if (now - last_swing > 120) {
                combo = now - last_swing < 650 ? std::min(combo + 1, 3) : 1;
                pending_cs = combo == 1 ? 1.0f : combo == 2 ? 1.2f : 1.5f;
                pending_two = weapon.find("Giant") != std::string::npos || weapon.find("Biggoron") != std::string::npos;
                pending_light = weapon.find("Kokiri") != std::string::npos ? 0.85f : 1.0f;
                pending_ring = weapon.find("Master") != std::string::npos;
                pending_dir = swing_dir;
                pending_swing = now;
                swing_dir = 3 - swing_dir;
                last_swing = now;
            }
        }
        // A press is a slash unless the game enters its spin-charge stance (ChargeWait): then no slash thump at
        // all, only the rising charge buzz and the release. A quick tap vibrates as it is let go.
        if (pending_swing >= 0) {
            if (!strncmp(anim, "Charge", 6)) {
                in_charge = true;
                pending_swing = -1;
            } else if (!sword_down || now - pending_swing >= 90) {
                const int64_t at = now;
                if (pending_two) {
                    play(Fx::SwingHeavy, pending_cs, pending_dir);
                    quad.pulse(at, 5, 5, 45, 160, 0, true, true);
                } else {
                    int tf = pending_light < 1.0f ? 110 : 85;
                    play(Fx::Swing, pending_cs * pending_light, pending_dir);
                    int a1 = (int)(3 * pending_cs), a2 = (int)(4.5f * pending_cs);
                    if (pending_dir == 1) { quad.pulse(at, a1, 0, tf, 50); quad.pulse(at, 0, a2, tf, 60, 70); }
                    else { quad.pulse(at, 0, a1, tf, 50); quad.pulse(at, a2, 0, tf, 60, 70); }
                    if (pending_ring) play(Fx::BladeRing, pending_cs);
                }
                pending_swing = -1;
            }
        }
        int charge_target = 0;
        if (sword_down && square_down >= 0 && can_swing && now - square_down > 350)
            charge_target = (int)std::min(100.0f, (now - square_down - 350) * 100.0f / 900.0f);
        if ((!sword_down || !can_swing) && charge_target == 0) {
            if ((in_charge || charge >= 35) && can_swing) {
                // the game played ChargeAttack: any spin, even a short one, gets the release thump
                const float cf = std::clamp(std::max<int64_t>(charge, 30) / 100.0f, 0.0f, 1.0f);
                play(Fx::SpinRelease, 1.0f + 0.4f * cf);
                play(Fx::Finisher, 0.7f + 0.35f * cf);   // low body thump: stronger than a plain swing, without flat-topping tanh
                flash(140, 200, 255, 300);
                quad.pulse(now, 8, 8, 45, 150);
                quad.pulse(now, 8, 0, 60, 110); quad.pulse(now, 0, 8, 60, 110, 120);
                if (g_stats) hos_log("pulse: spin release charge=%d strength=%.2f", (int)charge, 1.0f + 0.4f * cf);
            }
            if (!sword_down) { charge = 0; square_down = -1; pending_swing = -1; in_charge = false; }
        } else charge = charge_target;
        h.Charge = charge / 100.0f;
        if (charge >= 100 && !full_charge) { play(Fx::Detent); quad.pulse(now, 3, 3, 250, 25); flash(140, 200, 255, 120); full_charge = true; }
        if (charge < 100) full_charge = false;

        // ---- air / landing: a real jump or fall (the game's own verb/animation), not the small vy dips of
        //      running over uneven ground: those used to fire Land, suppress steps and reset the step phase ----
        const bool air_now = has_any({"Jump", "StepJump", "CliffHoldJump", "RideJump", "BackFlip", "JumpAttack",
                                      "FallAttack", "Fall", "WaterJump"}) ||
                             !strncmp(anim, "Jump", 4) || !strncmp(anim, "Fall", 4) || s.vy < -8.0f;
        if (air_now) {
            if (!in_air) { in_air = true; air_min_at = now; min_vy = 0; }
            if (s.vy < min_vy) min_vy = s.vy;
        }
        if (in_air) {
            if (now - air_min_at > 60 && !air_now) {   // the game left its jump/fall: touched down
                if (min_vy < -1.2f) {
                    float st = std::clamp((-min_vy - 0.8f) / 6.0f, 0.35f, 1.15f);
                    play(Fx::Land, st * (iron ? 1.4f : 1.0f));
                    if (g_stats) hos_log("pulse: land vy=%.2f st=%.2f", min_vy, st);
                }
                in_air = false; min_vy = 0; iron_ph = 0;
            } else if (now - air_min_at > 2500) { in_air = false; min_vy = 0; }
        }
        // ---- walking / running / iron-boot steps (no trigger chatter: coils only) ----
        {
            const bool grounded = !in_air && !air_now && fabsf(s.vy) < 2.5f && !under && !ride && !swim && !climb && !crawl && !cliff;
            if (grounded && speed > 0.45f && !paused && !busy && !hands_busy) {
                double before = iron_ph;
                iron_ph += (1.2f + speed * 0.32f) * dt;   // walk ~1.9/s, run ~2.9/s: clear gap between steps
                if (floor(iron_ph) != floor(before)) {
                    bool left_foot = ((long)floor(iron_ph) & 1) == 0;
                    float pan = left_foot ? -0.5f : 0.5f;
                    if (iron) play(Fx::Footstep, 1.0f, 1, pan);
                    else {
                        float st = std::clamp(0.10f + speed * 0.035f, 0.12f, 0.30f);   // walk ~0.17, run ~0.28
                        play(Fx::Footstep, st, 1, pan);
                    }
                }
            }
        }

        // ---------- triggers (Daemon.cs full hand feel + Actions.cs movement overrides) ----------
        {
            const bool low = life > 0 && life * 4 <= max_life;
            const int heavy = iron ? 1 : hover ? -2 : 0;
            Raw tr = raw_off(), tl = raw_off();
            if (now < dead_until) { tr = tl = raw_off(); }
            else if (paused) {
                tr = tl = raw_weapon(3, 5, 3);
                quad.apply(now, tr, tl);
            } else {
                if (aiming && ammo > 0) tr = child ? raw_bow(0, 6, std::clamp(7 + heavy, 1, 8), 8) : raw_bow(0, 7, 8, 8);
                else if (aiming && dry_clicked) tr = raw_feedback(2, 8);
                else if (aiming) tr = raw_feedback(1, 2);
                else tr = raw_weapon(2, 4, std::clamp(8 + heavy, 1, 8));
                // L2 carries the shield: the Deku (wooden) shield is light and starts further in; the metal
                // shields (Hylian, Mirror) press from the top; any other shield in between.
                bool tl_scaled = true;
                if (shield.find("Mirror") != std::string::npos || shield.find("Hylian") != std::string::npos)
                    tl = raw_scale(raw_feedback(0, std::clamp(8 + heavy, 1, 8)), 0.60f);   // 8 -> 5
                else if (shield.find("Deku") != std::string::npos)
                    tl = raw_scale(raw_feedback(1, std::clamp(4 + heavy, 1, 8)), 0.45f);   // 4 -> 2, from position 1
                else
                    tl = raw_scale(raw_feedback(1, std::clamp(6 + heavy, 1, 8)), 0.45f);   // 6 -> 3, from position 1
                if (move_r) tr = mr;
                if (move_l) { tl = ml; tl_scaled = false; }
                if (charge > 0) {
                    float cf = charge / 100.0f;
                    tr = tl = raw_vibration(0, 2 + (int)(6 * cf), 30 + (int)(60 * cf));
                }
                if (ride) { tr = tl = raw_feedback(1, 4); tl_scaled = false; }
                if (low && now >= next_beat) {
                    play(Fx::Heartbeat, critical ? 1.1f : 0.8f);
                    if (!busy) {
                        quad.pulse(now, critical ? 8 : 5, critical ? 8 : 5, 30, 75, 0, false, true);
                        quad.pulse(now, critical ? 5 : 3, critical ? 5 : 3, 30, 65, 170, false, true);
                    }
                    next_beat = now + (critical ? 650 : 1000);
                }
                if (busy) tr = tl = raw_off();
                tr = raw_scale(tr, 0.45f);    // triggers.R2: gentle, L2-like damping
                if (!tl_scaled) tl = raw_scale(tl, 0.45f);    // triggers.L2: lighter than the upstream 0.75 (shields scale their own)
                quad.apply(now, tr, tl);
                if (now < r_tick_until) tr = raw_vibration(3, 6, 60);
                if (now < l_kick_until) tl = raw_vibration(0, 8, 35);
            }
            send_triggers(tr, tl);
        }

        // ---------- life / rupees / magic / items ----------
        if (last_life >= 0 && life < last_life) {
            if (life <= 0) {
                uint32_t reason = gd.get_enum(H("PlayerDeadReason"), 0);
                Fx fx = reason == H("LifeDepleted_Fire") || reason == H("LifeDepleted_Lava") ? Fx::DeathFire :
                        reason == H("LifeDepleted_Drown") ? Fx::DeathDrown :
                        reason == H("LifeDepleted_Lightning") ? Fx::DeathShock : Fx::Death;
                play(fx); dead_until = now + 2500; dead_at = now;
            } else {
                float st = 0.6f + (last_life - life) / 8.0f;
                play(Fx::Hit, std::min(1.0f, st));
                quad.pulse(now, 3, 3, 40, 220);
            }
            flash(255, 0, 0, 260);
        }
        if (last_life == 0 && life > 0 && dead_at >= 0 && now - dead_at < 15000) { play(Fx::Revive); flash(255, 150, 220, 1200); dead_until = 0; dead_at = -1; }
        else if (last_life > 0 && life > last_life && now - last_heal_fx > 600) { play(Fx::Heal); flash(60, 255, 120, 350); last_heal_fx = now; }
        if (last_max_life > 0 && max_life > last_max_life) { play(Fx::HeartContainer); flash(255, 60, 120, 1600); }
        last_life = life, last_max_life = max_life;

        if (last_rupee >= 0 && rupee > last_rupee) {
            int d = rupee - last_rupee;
            play(Fx::Coin, 1, d >= 50 ? 4 : d >= 20 ? 3 : d >= 5 ? 2 : 1);
            flash(255, 170, 0, 220);
        } else if (last_rupee >= 0 && rupee >= 0 && rupee < last_rupee) play(Fx::CoinSpend);
        if (g_stats) {
            static int last_log_rupee = -2;
            if (rupee != last_log_rupee) { last_log_rupee = rupee; hos_log("pulse: rupee=%d (prev %d) mp=%d ammo=%d", rupee, last_rupee, mp, ammo); }
        }
        last_rupee = rupee;

        if (last_mp >= 0 && mp < last_mp) {
            if (now - last_mp_drop < 1500) { play(Fx::MagicUse); flash(170, 60, 255, 300); }
            last_mp_drop = now;
        } else if (last_mp >= 0 && mp >= last_mp + 4 && now - last_fill_fx > 600) { play(Fx::MagicFill); last_fill_fx = now; }
        last_mp = mp;

        int nuts = gd.get_int(H("PouchData.Item_DekuNut.StockNum"), -1), bombs = gd.get_int(H("PouchData.Item_Bomb.StockNum"), -1);
        int chus = gd.get_int(H("PouchData.Item_Bombchu.StockNum"), -1), sticks = gd.get_int(H("PouchData.Item_DekuStick.StockNum"), -1);
        if (last_nuts >= 0 && nuts < last_nuts) { play(Fx::NutFlash); flash(255, 255, 240, 450); quad.pulse(now, 5, 5, 120, 80); }
        if (last_bombs >= 0 && bombs < last_bombs) fuse_until = now + 4500;
        if (last_chus >= 0 && chus < last_chus) { play(Fx::ChuRoll); quad.pulse(now, 3, 3, 45, 1200, 0, true, true); }
        if (last_sticks >= 0 && sticks < last_sticks) play(Fx::StickSnap);
        last_nuts = nuts, last_bombs = bombs, last_chus = chus, last_sticks = sticks;

        // gear changes
        static std::string p_weapon, p_shield, p_boot, p_armor;
        if (!p_weapon.empty() && weapon != p_weapon && !weapon.empty()) { play(Fx::EquipSword); quad.pulse(now, 0, 4, 90, 60); }
        if (!p_shield.empty() && shield != p_shield && !shield.empty()) { play(shield.find("Deku") != std::string::npos ? Fx::EquipShieldWood : Fx::EquipShieldMetal); quad.pulse(now, 4, 0, 70, 60); }
        if (p_boot != boot && (!p_boot.empty() || !p_armor.empty() || !p_weapon.empty())) {
            if (iron) { play(Fx::EquipHeavy); quad.pulse(now, 6, 0, 30, 90); quad.pulse(now, 0, 6, 30, 90, 180); }
            else if (hover) play(Fx::EquipHover);
            else play(Fx::EquipCloth);
        }
        if (!p_armor.empty() && armor != p_armor) play(Fx::EquipCloth);
        p_shield = shield, p_boot = boot, p_armor = armor, p_weapon = weapon;
        if (last_sel >= 0 && world.sel != last_sel && world.sel >= 0) play(Fx::ItemTick);
        last_sel = world.sel;

        // day / dawn / dusk
        int hour = world.seconds >= 0 ? world.seconds / 3600 : -1;
        if (last_hour >= 0 && hour >= 0 && hour != last_hour && !world.indoor) {
            if (hour == 6) { play(Fx::Sunrise); flash(255, 150, 80, 2500); }
            if (hour == 18) { play(Fx::Nightfall); flash(120, 60, 160, 2500); }
        }
        last_hour = hour;

        // menu ticks
        if (paused != was_paused) play(paused ? Fx::MenuOpen : Fx::MenuClose);
        was_paused = paused;
        if (paused) {
            if ((buttons & 2) && !(prev_buttons & 2)) play(Fx::MenuConfirm);
            if ((buttons & 4) && !(prev_buttons & 4)) play(Fx::MenuBack);
            // L1/R1 page flips: no haptic (the game's own page sound is enough)
        }

        // audio layer gains
        // Running makes the game's own low-frequency mix loud and continuous; hold it back so
        // the procedural footsteps stay discrete instead of blurring into a constant buzz.
        h.SoundGain = 1.0f * (talk || in_event ? 0.3f : 1.0f) * (critical ? 0.6f : 1.0f)
                    * (speed > 3.5f ? 0.45f : 1.0f);
        h.Gain = 1.0f;
        set_body(child ? 1.15f : 0.92f, child ? 0.88f : 1.08f, material_of(map));

        // ---------- lightbar ----------
        float lr = 0, lg = 0, lb = 0; bool have_light = false;
        SceneColor sc = scene_color(map);
        if (sc.r || sc.g || sc.b) { lr = sc.r, lg = sc.g, lb = sc.b; have_light = true; }
        if (!have_light) {
            if (armor.find("Zora") != std::string::npos) lr = 30, lg = 120, lb = 255;
            else if (armor.find("Goron") != std::string::npos) lr = 255, lg = 70, lb = 20;
            else if (armor.find("Gerudo") != std::string::npos) lr = 180, lg = 60, lb = 255;
            else lr = 40, lg = 180, lb = 90;
        }
        if (under) { lr = 10, lg = 50, lb = 180; }
        if (has("InterruptCombust")) { lr = 255, lg = 90, lb = 10; }
        if (has_any({"InterruptFrozen", "FrozenInIce"})) { lr = 170, lg = 230, lb = 255; }
        if (has_any({"InterruptShock", "InterruptParalyze"})) { bool on = ((now / 70) & 1) == 0; lr = on ? 255 : 60, lg = on ? 255 : 60, lb = on ? 200 : 20; }
        if (grabbed) { lr = 110, lg = 0, lb = 60; }
        if (paused) { lr *= 0.25f, lg *= 0.25f, lb *= 0.25f; }
        if (critical) {
            float p = 0.5f + 0.5f * sinf((float)(now / 1000.0 * 2 * 3.14159 * 1.5));
            lr = 120 * p + 40, lg = 0, lb = 30 * p;
        }
        if (now < flash_until) {
            float k = std::clamp((flash_until - now) / (float)flash_ms, 0.0f, 1.0f);
            lr = lr * (1 - k) + flash_r * k;
            lg = lg * (1 - k) + flash_g * k;
            lb = lb * (1 - k) + flash_b * k;
        }
        if (dead_until > now) { lr = 60, lg = 0, lb = 0; }
        send_light(lr, lg, lb);

        prev_buttons = buttons;
        prev_active = active;
        last_anim = anim;
        (void)released_l; (void)last_l2; (void)last_r2;
    }
};

// ---------------------------------------------------------------------------------------------------------------
// hardware threads
static void *haptic_thread(void *) {
    int32_t user = -1, handle = -1;
    int port = -1;
    int16_t buf[512 * 2];
    int64_t next_try = 0;
    const char *se = getenv("HOS_PULSE_STATS");
    const bool stats = se && *se && strcmp(se, "0") != 0;
    int64_t next_stats = ms_now() + 2000;
    float peak = 0; double sumsq = 0; long nsmp = 0;
    while (g_running) {
        if (port < 0) {
            if (ms_now() < next_try) { hos_sleep_ns(50000000); continue; }
            if (!pad_player_ids(0, &user, &handle) || handle < 0 || user < 0) { next_try = ms_now() + 1000; continue; }
            (void)sceAudioOutInit();
            port = sceAudioOutOpen(user, 10, 0, 512, 48000, 1);   // type 10: DualSense voice-coil (vibration) port, S16 stereo
            if (port < 0) {
                hos_log("pulse: sceAudioOutOpen(VIBRATION) failed 0x%08x (user %d): haptics off, triggers/lights continue", (unsigned)port, (int)user);
                next_try = ms_now() + 3000;
                continue;
            }
            const int rc = scePadSetVibrationMode(handle, 1);   // 1 = advanced haptics (2 = legacy compatible)
            { const uint8_t zero[2] = {0, 0}; (void)scePadSetVibration(handle, zero); }
            g_haptic_open = 1;
            hos_log("pulse: haptic port %d open (user %d, 48 kHz stereo s16), vibration mode 1 -> %d, gain %.2f", port, (int)user, rc, hx().OutputGain);
            hx().Reset();
        }
        hx().Render(buf, 512);
        if (stats) {
            for (int i = 0; i < 512 * 2; i++) {
                float v = buf[i] * (1.0f / 32768.0f), a = fabsf(v);
                if (a > peak) peak = a;
                sumsq += (double)v * v; nsmp++;
            }
        }
        const int rc = sceAudioOutOutput(port, buf);
        if (stats && ms_now() >= next_stats) {
            hos_log("pulse: haptics over the last blocks: peak %.2f rms %.3f (output gain %.2f)", peak, (float)sqrt(sumsq / (nsmp ? nsmp : 1)), hx().OutputGain);
            peak = 0; sumsq = 0; nsmp = 0; next_stats = ms_now() + 3000;
        }
        if (rc < 0) {
            hos_log("pulse: sceAudioOutOutput failed 0x%08x", (unsigned)rc);
            g_haptic_open = 0;
            sceAudioOutClose(port);
            port = -1;
            next_try = ms_now() + 2000;
        }
    }
    if (port >= 0) { sceAudioOutOutput(port, nullptr); sceAudioOutClose(port); }
    return nullptr;
}

static void *tick_thread(void *) {
    static Daemon d;
    int64_t next = ms_now();
    while (g_running) {
        next += 16;
        d.tick();
        const int64_t now = ms_now();
        if (next < now - 100) next = now;
        if (next > now) hos_sleep_ns((next - now) * 1000000);
    }
    return nullptr;
}

void pulse_start(void) {
    if (__atomic_exchange_n(&g_started, 1, __ATOMIC_ACQ_REL)) return;
    const char *e = getenv("HOS_PULSE");
    if (e && (!strcmp(e, "0") || !strcmp(e, "off"))) { hos_log("pulse: off (HOS_PULSE=0)"); return; }
    {
        const char *ge = getenv("HOS_PULSE_GAIN");
        if (ge && *ge) {
            float g = (float)atof(ge);
            if (g > 0.1f && g < 8.0f) hx().OutputGain = g;
        }
        const char *me = getenv("HOS_PULSE_MUSIC");
        if (me && *me) {
            float m = (float)atof(me);
            if (m >= 0.0f && m <= 2.0f) hx().MusicSuppress = m;
        }
        const char *se = getenv("HOS_PULSE_STATS");
        g_stats = se && *se && strcmp(se, "0") != 0;
        hx().DebugStats = g_stats;
        hos_log("pulse: build 20261225-diag-file stats %d", (int)g_stats);
        hos_log("pulse: haptic output gain %.2f, music suppress %.2f, stats %d", hx().OutputGain, hx().MusicSuppress, (int)g_stats);
    }
    g_running = 1;
    pthread_create(&g_hap_thread, nullptr, haptic_thread, nullptr);
    pthread_create(&g_tick_thread, nullptr, tick_thread, nullptr);
    hos_log("pulse: started (Pulse of Time: DualSense haptics, adaptive triggers, lightbar)");
}

} // namespace pulse

extern "C" void pulse_start(void) { pulse::pulse_start(); }
extern "C" void pulse_audio_capture(const int16_t *pcm, int frames, int channels) {
    pulse::hx().Capture(pcm, frames, channels);
}
extern "C" void pulse_shutdown(void) {
    pulse::g_running = 0;
    pulse::g_haptic_open = 0;
}
extern "C" int pulse_rumble_suppressed(void) { return pulse::g_haptic_open != 0; }

// ---- verb table (Verbs.cs, 282 names) ----
