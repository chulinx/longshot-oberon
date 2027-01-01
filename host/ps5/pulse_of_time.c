/* (longshot) Pulse of Time game-state reader, action/combat/event/scene/quad/trigger/lightbar directors (C99 port for PS5).
   Ported from Pulse of Time by Balemuni (github.com/Balemuni/pulse-of-time, GPL-3.0). */
#include "pulse_of_time.h"
#include "platform.h"
#include <math.h>
#include <string.h>

/* ---- Verified build 1.1.1 (E0F3CCFA) main offsets (MAIN_BASE = 0x80020000ULL) ---- */
static const uint64_t OFF_GAMEDATA    = 0x4C7E180ULL;
static const uint64_t OFF_EVENT_SLOT  = 0x4C7E090ULL; /* **0x84C9E090 + 104: live event active pointer (game_state_tap.c) */
static const uint64_t OFF_EVENTMGR    = 0x4E94840ULL;
static const uint64_t OFF_ACTORMGR    = 0x4E90D90ULL;
static const uint64_t OFF_CAMERAPTR   = 0x4E98068ULL;
static const uint64_t OFF_WORLDMGR    = 0x4E7EAB0ULL;
static const uint64_t OFF_VT_CCTPROP  = 0x4C34F10ULL;
static const uint64_t OFF_VT_CCTBODY  = 0x4C34658ULL;

/* GameDataMgr container offsets (verified against host/game_state_tap.c & GameData.cs) */
static const struct { uint32_t at, stride, val_off; } GD_LAYOUT[POT_GD_KINDS] = {
    { 0x008u, 0x18u, 0x16u }, /* Bool */
    { 0x0C8u, 0x28u, 0x1Cu }, /* Int */
    { 0x188u, 0x28u, 0x1Cu }, /* Float */
    { 0x248u, 0x38u, 0x1Cu }, /* Enum */
    { 0x608u, 0x108u, 0x68u } /* String64 */
};

/* BSA action verb indices (Verbs.cs, 0..281) */
enum {
    V_WALK = 1, V_RUN = 4, V_HOOK_SHOOT = 5, V_USE_HOOK = 6, V_SIDESTEP = 8, V_BACKSTEP = 9, V_BACKFLIP = 10,
    V_CROUCH = 12, V_JUMP = 13, V_WALL_SLIP = 14, V_WALL_JUMP = 15, V_WATER_DIVE = 18, V_AIR_DIVE = 19,
    V_GUIDE_DIVE = 20, V_RIDE = 24, V_CLIFF_HOLD = 25, V_LIFT_DROP = 26, V_RIDE_JUMP = 27, V_CLIFF_JUMP = 29,
    V_STEP_JUMP = 31, V_LAND = 32, V_FALL = 33, V_SLIP_DOWN = 34, V_SLIDE = 35, V_SLIDE_LAND = 36, V_SLEEP = 38,
    V_PRE_LIFT = 42, V_LIFT = 43, V_RESTRAINT_PL = 44, V_RESTRAINT_EN = 45, V_THROW = 46, V_PUT = 49,
    V_FISHING = 52, V_TERROR = 53, V_PICKUP = 55, V_PUTAWAY = 56, V_DRAWN = 57, V_SHEATHED = 58, V_USE_BOW = 59,
    V_GUARD_BEAM = 63, V_LOCK_WAIT = 65, V_LOCK_MOVE = 66, V_CHARGE = 67, V_CLAMBER = 68, V_DASH_UP = 69,
    V_CLIMB = 70, V_CLIMB_LADDER = 71, V_TALK = 75, V_LISTEN = 76, V_CROUCH_GUARD = 81, V_SWIM = 84,
    V_BREAK_FROZEN = 86, V_DIVE = 93, V_QUICK_DIVE = 94, V_ROLLING = 99, V_PARRY = 103, V_OPEN_DOOR = 105,
    V_BASIC_ATK = 112, V_LARGE_ATK = 113, V_JUMP_ATK = 114, V_RIDE_JUMP_ATK = 115, V_RUSH_ATK = 116,
    V_SPIN_ATK = 117, V_DODGE_ATK = 118, V_CHARGE_ATK = 119, V_DASH_ATK = 120, V_THRUST_ATK = 124,
    V_RESTRAINT_SW = 127, V_SMALL_HIT = 134, V_MED_HIT = 135, V_HUGE_HIT = 136, V_SMASH_HIT = 137,
    V_STEALTH_HIT = 138, V_CRIT_HIT = 140, V_GUARD = 142, V_GUARD_RIPOSTE = 143, V_GUARD_BREAK = 144,
    V_GUARD_PERFECT = 145, V_REPELLED = 146, V_COMBUST = 147, V_FROZEN = 148, V_PARALYZE = 149, V_GUST = 150,
    V_WET = 151, V_LIGHT_CHEM = 152, V_BIG_FALL = 154, V_FALL_DMG = 155, V_ABYSS_FALL = 156, V_DROWN = 157,
    V_INT_STRUGGLE = 158, V_EATEN = 160, V_THROWN = 162, V_THROWN_GND = 163, V_TURN_JUMP = 164, V_DOWN = 165,
    V_FROZEN_BREAK = 166, V_WATER_JUMP = 168, V_DASH = 169, V_PUSH_PULL = 175, V_ATTACH_CHEM = 176,
    V_CONSEC_ATK = 180, V_DRAWN_BOW = 181, V_STRUGGLE = 183, V_FORCE_DISMOUNT = 184, V_QUICK_TURN = 188,
    V_FALL_RIDABLE = 194, V_FROZEN_ICE = 196, V_NAYRU_GBREAK = 198, V_FEEL_COLD = 199, V_INT_SLIP = 204,
    V_CRASH_OBJ = 219, V_FALL_ATK = 221, V_SHOCK = 222, V_DOWN_DMG = 224, V_CRAWL = 234, V_PLAY_MUSIC = 235,
    V_SLEEP_PARA = 239, V_BOOMERANG = 240, V_INT_HOOKSHOT = 241, V_HAMMER = 242, V_DIN_FIRE = 243,
    V_BOOTS_CHG = 244, V_WARP_ITEM = 245, V_BOOM_CATCH = 246, V_NAYRU_LOVE = 247, V_NAYRU_GUARD = 248,
    V_UNSTICK = 249, V_LIGHT_ARROW = 251, V_REL_RESTRAINT = 255, V_GUARD_FAIL = 256, V_EMPTY_BOTTLE = 258,
    V_OCA_NOTICE = 265, V_STORM_IN = 266, V_STORM_OUT = 267, V_CONT_JUMP1 = 270, V_CONT_JUMP2 = 271,
    V_CHG_LURE = 272, V_STRONG_GUST = 279, V_WEAK_GUST = 280, V_STAGGER = 281
};

static inline void copy_str(char *dst, const char *src, size_t cap) {
    if (!cap) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static inline float clampf(float x, float lo, float hi) {
    return (x != x) ? lo : (x < lo ? lo : (x > hi ? hi : x));
}

static inline int ci_has(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    const size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t j = 0;
        for (; j < nl && p[j]; j++) {
            unsigned char a = (unsigned char)p[j], b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32u);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32u);
            if (a != b) break;
        }
        if (j == nl) return 1;
    }
    return 0;
}

static inline float pot_rng01(uint32_t *st) {
    uint32_t x = *st;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *st = x ? x : 0x6C078965u;
    return (float)(x & 0xFFFFu) / 65535.0f;
}

uint32_t pot_murmur3(const char *s) {
    const size_t n = strlen(s);
    uint32_t h = 0, k;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        k = (uint32_t)(unsigned char)s[i] | ((uint32_t)(unsigned char)s[i + 1] << 8) |
            ((uint32_t)(unsigned char)s[i + 2] << 16) | ((uint32_t)(unsigned char)s[i + 3] << 24);
        k *= 0xCC9E2D51u; k = (k << 15) | (k >> 17); k *= 0x1B873593u;
        h ^= k; h = (h << 13) | (h >> 19); h = h * 5u + 0xE6546B64u;
    }
    k = 0;
    switch (n & 3u) {
    case 3: k ^= (uint32_t)(unsigned char)s[i + 2] << 16; /* fall through */
    case 2: k ^= (uint32_t)(unsigned char)s[i + 1] << 8;  /* fall through */
    case 1: k ^= (uint32_t)(unsigned char)s[i];
            k *= 0xCC9E2D51u; k = (k << 15) | (k >> 17); k *= 0x1B873593u; h ^= k;
    }
    h ^= (uint32_t)n;
    h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return h;
}

/* Cached MurmurHash3 field keys (computed once in pot_init) */
static struct {
    int ready;
    uint32_t pause, pause_req, pre_pause, child, loading, map;
    uint32_t life, max_life, rupee, mp, mp_max;
    uint32_t arrows, seeds, bombs, chus, nuts, sticks, wallet_m, wallet_l;
    uint32_t shield, boot, armor, weapon, death;
    uint32_t death_fire, death_lava, death_drown, death_lightning;
} H;

static void init_hashes(void) {
    if (H.ready) return;
    H.pause = pot_murmur3("Sequence_IsPause");
    H.pause_req = pot_murmur3("Sequence_GamePauseRequestCount");
    H.pre_pause = pot_murmur3("Sequence_IsPreGamePause");
    H.child = pot_murmur3("Sequence_IsChildhood");
    H.loading = pot_murmur3("Sequence_IsLoadingBanc");
    H.map = pot_murmur3("Sequence_CurrentBanc");
    H.life = pot_murmur3("PlayerStatus.Life");
    H.max_life = pot_murmur3("PlayerStatus.MaxLife");
    H.rupee = pot_murmur3("PlayerStatus.CurrentRupee");
    H.mp = pot_murmur3("PlayerStatus.MP");
    H.mp_max = pot_murmur3("PlayerStatus.MPMax");
    H.arrows = pot_murmur3("PouchData.Item_Arrow_Normal.StockNum");
    H.seeds = pot_murmur3("PouchData.Item_DekuSeed.StockNum");
    H.bombs = pot_murmur3("PouchData.Item_Bomb.StockNum");
    H.chus = pot_murmur3("PouchData.Item_Bombchu.StockNum");
    H.nuts = pot_murmur3("PouchData.Item_DekuNut.StockNum");
    H.sticks = pot_murmur3("PouchData.Item_DekuStick.StockNum");
    H.wallet_m = pot_murmur3("PouchData.Item_Wallet_Medium.StockNum");
    H.wallet_l = pot_murmur3("PouchData.Item_Wallet_Large.StockNum");
    H.shield = pot_murmur3("PlayerStatus.EquipShield");
    H.boot = pot_murmur3("PlayerStatus.EquipBoot");
    H.armor = pot_murmur3("PlayerStatus.EquipArmor");
    H.weapon = pot_murmur3("PlayerStatus.EquipWeapon");
    H.death = pot_murmur3("PlayerDeadReason");
    H.death_fire = pot_murmur3("LifeDepleted_Fire");
    H.death_lava = pot_murmur3("LifeDepleted_Lava");
    H.death_drown = pot_murmur3("LifeDepleted_Drown");
    H.death_lightning = pot_murmur3("LifeDepleted_Lightning");
    H.ready = 1;
}

/* ---- Safe guest memory helpers ---- */
static inline uint64_t rd_u64(PotPeekFn peek, uint64_t va) {
    uint64_t v = 0;
    return (va >= 0x100000ULL && (va & 7ULL) == 0 && peek(va, &v, 8)) ? v : 0;
}
static inline uint32_t rd_u32(PotPeekFn peek, uint64_t va) {
    uint32_t v = 0;
    return (va >= 0x100000ULL && peek(va, &v, 4)) ? v : 0;
}
static inline int32_t rd_i32(PotPeekFn peek, uint64_t va, int32_t def) {
    int32_t v = def;
    return (va >= 0x100000ULL && peek(va, &v, 4)) ? v : def;
}
static inline float rd_f32(PotPeekFn peek, uint64_t va, float def) {
    float v = def;
    if (va < 0x100000ULL || !peek(va, &v, 4) || !(v == v) || fabsf(v) > 1e7f) return def;
    return v;
}
static void rd_cstr(PotPeekFn peek, uint64_t va, char *dst, size_t cap) {
    dst[0] = 0;
    if (va < 0x100000ULL || cap < 2) return;
    uint8_t buf[64];
    const size_t n = cap - 1 < sizeof buf ? cap - 1 : sizeof buf;
    if (!peek(va, buf, n)) return;
    size_t i = 0;
    while (i < n && buf[i] >= 0x20 && buf[i] < 0x7F) dst[i] = (char)buf[i], i++;
    if (i < n && buf[i] != 0) dst[0] = 0;
    else dst[i] = 0;
}

/* ---- GameDataMgr direct hash-table reader ---- */
static int gd_ensure_raw(PotPeekFn peek, uint64_t main_base, PotGameData *gd, int64_t now_ms) {
    const uint64_t holder = rd_u64(peek, main_base + OFF_GAMEDATA);
    const uint64_t mgr = holder ? rd_u64(peek, holder) : 0;
    if (!mgr) return 0;
    if (mgr == gd->mgr && gd->size[POT_GD_INT] && now_ms - gd->built_ms < 10000) return 1;
    memset(gd, 0, sizeof *gd);
    gd->mgr = mgr;
    gd->built_ms = now_ms;
    for (int k = 0; k < POT_GD_KINDS; k++) {
        const uint64_t box = mgr + GD_LAYOUT[k].at;
        const uint32_t count = rd_u32(peek, box + 8);
        const uint64_t entries = rd_u64(peek, box + 16);
        const uint64_t table = rd_u64(peek, box + 24);
        const uint32_t size = rd_u32(peek, box + 36);
        if (count > 0 && count <= 0x20000u && size > 0 && size <= 0x200000u && entries && table) {
            gd->count[k] = count;
            gd->entries[k] = entries;
            gd->table[k] = table;
            gd->size[k] = size;
        }
    }
    return gd->size[POT_GD_INT] != 0;
}

static uint64_t gd_addr_raw(PotPeekFn peek, const PotGameData *gd, int kind, uint32_t hash) {
    const uint32_t size = gd->size[kind], count = gd->count[kind];
    const uint64_t table = gd->table[kind], entries = gd->entries[kind];
    if (!size || !count || !table || !entries || !hash) return 0;
    const uint32_t max_probe = size < 512u ? size : 512u;
    for (uint32_t p = 0, slot = hash % size; p < max_probe; p++, slot = (slot + 1u == size ? 0u : slot + 1u)) {
        uint32_t pair[2];
        if (!peek(table + (uint64_t)slot * 8ULL, pair, 8) || pair[0] == 0) return 0;
        if (pair[0] == hash) {
            return pair[1] < count ? entries + (uint64_t)pair[1] * GD_LAYOUT[kind].stride + GD_LAYOUT[kind].val_off : 0;
        }
    }
    return 0;
}

static int gd_ensure(PotEngine *e, int64_t now_ms) {
    return gd_ensure_raw(e->peek, e->main_base, &e->gd, now_ms);
}

static uint64_t gd_addr(PotEngine *e, int kind, uint32_t hash) {
    return gd_addr_raw(e->peek, &e->gd, kind, hash);
}

static int gd_bool(PotEngine *e, uint32_t hash, int def) {
    const uint64_t a = gd_addr(e, POT_GD_BOOL, hash);
    uint8_t b = 0;
    return (a && e->peek(a, &b, 1)) ? (b != 0) : def;
}
static int gd_int(PotEngine *e, uint32_t hash, int def) {
    const uint64_t a = gd_addr(e, POT_GD_INT, hash);
    return a ? (int)rd_i32(e->peek, a, def) : def;
}
static uint32_t gd_enum(PotEngine *e, uint32_t hash) {
    const uint64_t a = gd_addr(e, POT_GD_ENUM, hash);
    return a ? rd_u32(e->peek, a) : 0;
}
static void gd_str(PotEngine *e, uint32_t hash, char *dst, size_t cap) {
    dst[0] = 0;
    const uint64_t a = gd_addr(e, POT_GD_STR, hash);
    if (!a) return;
    const uint64_t tp = rd_u64(e->peek, a);
    if (tp) rd_cstr(e->peek, tp, dst, cap);
}

/* ---- Scene theme & surface material classifiers ---- */
PotTheme pot_classify_map(const char *m) {
    if (!m || !*m) return POT_THEME_NONE;
    if (ci_has(m, "Dream")) return POT_THEME_DREAM;
    if (ci_has(m, "Ganon") || ci_has(m, "FinalBattle")) return POT_THEME_GANON;
    if (ci_has(m, "FireTemple") || ci_has(m, "Crater") || ci_has(m, "Dodongo") || ci_has(m, "Volvagia")) return POT_THEME_FIRE;
    if (ci_has(m, "JabuJabu")) return POT_THEME_ORGANIC;
    if (ci_has(m, "Ice")) return POT_THEME_ICE;
    if (ci_has(m, "WaterTemple") || ci_has(m, "Zora") || ci_has(m, "Lake")) return POT_THEME_WATER;
    if (ci_has(m, "Shadow") || ci_has(m, "Well") || ci_has(m, "Graveyard")) return POT_THEME_SHADOW;
    if (ci_has(m, "Spirit") || ci_has(m, "Colossus") || ci_has(m, "Wasteland") || ci_has(m, "Gerudo") || ci_has(m, "Desert")) return POT_THEME_DESERT;
    if (ci_has(m, "Forest") || ci_has(m, "LostWood") || ci_has(m, "Kokiri") || ci_has(m, "DekuTree")) return POT_THEME_FOREST;
    if (ci_has(m, "TempleOfTime") || ci_has(m, "ShrineOfTime") || ci_has(m, "DoorOfTime")) return POT_THEME_HOLY;
    return POT_THEME_NONE;
}

PotMaterial pot_material_of(const char *map, int indoor, int in_water) {
    if (in_water) return POT_MAT_WATER;
    if (!map || !*map) return POT_MAT_STONE;
    if (ci_has(map, "Ice")) return POT_MAT_ICE;
    if (ci_has(map, "Desert") || ci_has(map, "Wasteland") || ci_has(map, "Colossus") || ci_has(map, "Gerudo")) return POT_MAT_SAND;
    if (ci_has(map, "FireTemple") || ci_has(map, "Crater")) return POT_MAT_LAVA;
    if (ci_has(map, "Field") || ci_has(map, "Kokiri") || ci_has(map, "LostWood") || ci_has(map, "Ranch") || ci_has(map, "SacredForest")) return POT_MAT_GRASS;
    if (ci_has(map, "DekuTree") || ci_has(map, "House") || ci_has(map, "Shop") || ci_has(map, "Windmill")) return POT_MAT_WOOD;
    if (indoor) return POT_MAT_STONE;
    return POT_MAT_STONE;
}

static int classify_kill_family(const char *name) {
    if (ci_has(name, "Stal") || ci_has(name, "Skull")) return POT_FX_KILL_BONES;
    if (ci_has(name, "IronKnuckle") || ci_has(name, "Anubis") || ci_has(name, "Amos") || ci_has(name, "Beamos")) return POT_FX_KILL_ARMOR;
    if (ci_has(name, "Poe") || ci_has(name, "Phantom") || ci_has(name, "Bongo") || ci_has(name, "DarkLink")) return POT_FX_KILL_GHOST;
    if (ci_has(name, "Boss") || ci_has(name, "Dodongo") || ci_has(name, "Moblin") || ci_has(name, "Lizalfos") || ci_has(name, "Dinolfos")) return POT_FX_KILL_HEAVY;
    if (ci_has(name, "Freezard") || ci_has(name, "Ice")) return POT_FX_KILL_ICE;
    if (ci_has(name, "Fire") || ci_has(name, "Flare") || ci_has(name, "TorchSlug")) return POT_FX_KILL_FLAME;
    if (ci_has(name, "Bari") || ci_has(name, "Biri") || ci_has(name, "Barinade")) return POT_FX_KILL_ELECTRIC;
    if (ci_has(name, "LikeLike") || ci_has(name, "Octorok") || ci_has(name, "Dekubaba") || ci_has(name, "Tentacle") || ci_has(name, "Morpha")) return POT_FX_KILL_SQUISH;
    if (ci_has(name, "Tektite") || ci_has(name, "Gohma") || ci_has(name, "ShellBlade")) return POT_FX_KILL_CRUNCH;
    return POT_FX_KILL_POP;
}

/* ---- Bounded safe ActorMgr combat scanner (runs throttled on game thread) ---- */
static int actor_verb0(PotPeekFn peek, uint64_t actor) {
    const uint64_t parts = rd_u64(peek, actor + 0x270ULL);
    const uint64_t bsa = parts ? rd_u64(peek, parts + 0x188ULL) : 0;
    const uint64_t slot = bsa ? rd_u64(peek, bsa + 0x1C0ULL) : 0;
    if (!slot) return -1;
    uint8_t b[0x50];
    if (!peek(slot, b, sizeof b)) return -1;
    int32_t v;
    memcpy(&v, b + 0x28, 4);
    if (v == 282) memcpy(&v, b + 0x4C, 4);
    return v;
}

static void scan_enemies(PotEngine *e, uint64_t link_actor, const float lp[3]) {
    e->num_enemies = 0;
    const uint64_t mgr = rd_u64(e->peek, e->main_base + OFF_ACTORMGR);
    const uint64_t root = mgr ? rd_u64(e->peek, mgr + 0x38ULL) : 0;
    if (!root) return;

    uint64_t stack[64];
    int sp = 0;
    uint64_t node = root;
    int visits = 0;
    uint8_t entry[0x40], head[0x10];

    while ((node != 0 || sp > 0) && visits < 1200 && e->num_enemies < POT_MAX_ENEMIES) {
        while (node != 0 && sp < 64) {
            stack[sp++] = node;
            node = rd_u64(e->peek, node);
        }
        if (node != 0) break; /* tree mutated mid-traversal: bail cleanly */
        node = stack[--sp];
        for (uint64_t ent = node - 8ULL; ent >= 0x100000ULL && visits < 1200 && e->num_enemies < POT_MAX_ENEMIES; ) {
            visits++;
            if ((ent & 7ULL) != 0 || !e->peek(ent, entry, sizeof entry)) break;
            uint64_t actor, next_ent;
            memcpy(&actor, entry + 0x28, 8);
            memcpy(&next_ent, entry + 0x38, 8);
            if (actor >= 0x100000ULL && actor != link_actor && e->peek(actor + 0x20ULL, head, sizeof head)) {
                uint32_t st; uint64_t nptr;
                memcpy(&nptr, head, 8);
                memcpy(&st, head + 0xC, 4);
                if (st >= 4u && st <= 5u && nptr >= 0x100000ULL) {
                    char nm[40];
                    rd_cstr(e->peek, nptr, nm, sizeof nm);
                    if (strncmp(nm, "Enemy_", 6) == 0) {
                        float ep[3];
                        if (e->peek(actor + 0x31CULL, ep, 12) && ep[0] == ep[0]) {
                            const float dx = ep[0] - lp[0], dy = ep[1] - lp[1], dz = ep[2] - lp[2];
                            const float d2 = dx * dx + dy * dy + dz * dz;
                            if (d2 < 25.0f * 25.0f) {
                                /* Life: [[[actor+0x270]+0x2B8]+0x1C10]+8 */
                                const uint64_t p1 = rd_u64(e->peek, actor + 0x270ULL);
                                const uint64_t p2 = p1 ? rd_u64(e->peek, p1 + 0x2B8ULL) : 0;
                                const uint64_t lp_ptr = p2 ? rd_u64(e->peek, p2 + 0x1C10ULL) : 0;
                                const uint64_t mp_ptr = p2 ? rd_u64(e->peek, p2 + 0x1C18ULL) : 0;
                                const int life = lp_ptr ? (int)rd_i32(e->peek, lp_ptr + 8ULL, -1) : -1;
                                const int maxl = mp_ptr ? (int)rd_i32(e->peek, mp_ptr + 8ULL, 0) : 0;
                                if (life >= 0 && maxl > 0 && maxl < 10000) {
                                    PotEnemy *en = &e->enemies[e->num_enemies++];
                                    en->actor = actor;
                                    en->life_ptr = lp_ptr + 8ULL;
                                    en->life = life;
                                    en->max_life = maxl;
                                    en->prev_verb = actor_verb0(e->peek, actor);
                                    en->boss = ci_has(nm, "Boss");
                                    en->family = classify_kill_family(nm);
                                    en->x = ep[0]; en->y = ep[1]; en->z = ep[2];
                                    copy_str(en->name, nm, sizeof en->name);
                                }
                            }
                        }
                    }
                }
            }
            ent = next_ent;
        }
        node = rd_u64(e->peek, node + 8ULL);
    }
}

void pot_init(PotEngine *e, PotPeekFn peek, uint64_t main_base) {
    memset(e, 0, sizeof *e);
    init_hashes();
    e->peek = peek;
    e->main_base = main_base;
    e->rng = 0x517CC1B7u;
    e->flicker = 1.0f;
    e->last_life = e->last_max_life = e->last_ammo = e->last_rupee = e->last_mp = -1;
    e->last_nuts = e->last_bombs = e->last_chus = e->last_sticks = -1;
    e->last_sel = e->last_hour = e->prev_dir = -1;
    e->aim_since_ms = e->aim_end_ms = e->square_down_ms = e->dive_start_ms = -1;
    e->swing_dir = 1;
    e->grip_side = 1;
    e->hit_scale = 1.0f;
    e->raw_rumble_att = 1.0f;
}

void pot_reset_runtime(PotEngine *e) {
    PotPeekFn p = e->peek;
    uint64_t mb = e->main_base;
    pot_init(e, p, mb);
}

/* ---- Game-thread snapshot capture ---- */
int pot_tap_guest(PotEngine *e, uint64_t actor, int64_t now_ms) {
    if (!e || !e->peek || !actor) return 0;
    if (now_ms - e->last_tap_ms < 15) return 0; /* ~60 Hz cap */
    e->last_tap_ms = now_ms;

    PotSnapshot *s = &e->snap_work;
    s->valid = 1;
    s->tap_ms = now_ms;
    s->link_actor = actor;
    s->hit_events = 0;
    s->kill_fx = 0;
    s->telegraph_event = 0;
    s->enemy_blocked_event = 0;

    /* 5 BSA action verb layers */
    const uint64_t parts = rd_u64(e->peek, actor + 0x270ULL);
    const uint64_t bsa = parts ? rd_u64(e->peek, parts + 0x188ULL) : 0;
    for (int i = 0; i < 5; i++) {
        int v = -1;
        const uint64_t slot = bsa ? rd_u64(e->peek, bsa + 0x1C0ULL + 8ULL * (uint64_t)i) : 0;
        if (slot) {
            uint8_t b[0x50];
            if (e->peek(slot, b, sizeof b)) {
                int32_t raw;
                memcpy(&raw, b + 0x28, 4);
                if (raw == 282) memcpy(&raw, b + 0x4C, 4);
                v = raw;
            }
        }
        s->verbs[i] = v;
    }

    /* Current primary animation command name */
    s->anim_name[0] = 0;
    if (parts) {
        const uint64_t a1 = rd_u64(e->peek, parts + 0x40ULL);
        const uint64_t a2 = a1 ? rd_u64(e->peek, a1 + 0x18ULL) : 0;
        const uint64_t a3 = a2 ? rd_u64(e->peek, a2 + 0x18ULL) : 0;
        if (a3) {
            const int32_t cnt = rd_i32(e->peek, a3 + 0x18ULL, 0);
            const uint64_t arr = cnt > 0 ? rd_u64(e->peek, a3 + 0x20ULL) : 0;
            const uint64_t cmd = arr ? rd_u64(e->peek, arr) : 0;
            const uint64_t nm = cmd ? rd_u64(e->peek, cmd + 0x10ULL) : 0;
            if (nm) rd_cstr(e->peek, nm, s->anim_name, sizeof s->anim_name);
        }
    }

    /* Position & CctBody physics velocity */
    float pos[3] = {0, 0, 0};
    if (e->peek(actor + 0x31CULL, pos, 12) && pos[0] == pos[0]) {
        s->pos[0] = pos[0]; s->pos[1] = pos[1]; s->pos[2] = pos[2];
    }
    s->vel[0] = s->vel[1] = s->vel[2] = 0.0f;
    if (parts) {
        uint64_t p = parts;
        static const uint64_t offs[4] = {0x50ULL, 0x20ULL, 0x10ULL, 0x8ULL};
        for (int i = 0; i < 4 && p; i++) p = rd_u64(e->peek, p + offs[i]);
        if (p && rd_u64(e->peek, p) == e->main_base + OFF_VT_CCTPROP) {
            const uint64_t body = rd_u64(e->peek, p + 0x20ULL);
            if (body && rd_u64(e->peek, body) == e->main_base + OFF_VT_CCTBODY) {
                float vel[3];
                if (e->peek(body + 0xE0ULL, vel, 12) && vel[0] == vel[0] &&
                    fabsf(vel[0]) + fabsf(vel[1]) + fabsf(vel[2]) < 500.0f) {
                    s->vel[0] = vel[0]; s->vel[1] = vel[1]; s->vel[2] = vel[2];
                }
            }
        }
    }

    /* Camera FOV (stored in radians at cam+0x130, converted to degrees as in Oot.cs) & ground-plane basis (Combat.cs) */
    const uint64_t cam_h = rd_u64(e->peek, e->main_base + OFF_CAMERAPTR);
    const uint64_t cam = cam_h ? rd_u64(e->peek, cam_h + 0x68ULL) : 0;
    const float fov_rad = cam ? rd_f32(e->peek, cam + 0x130ULL, 0.0f) : 0.0f;
    s->fov_deg = (fov_rad > 0.0f && fov_rad < 3.1415927f) ? (fov_rad * 57.2957795f) : 0.0f;
    s->cam_right[0] = 1.0f; s->cam_right[1] = 0.0f; s->cam_right[2] = 0.0f;
    s->cam_fwd[0] = 0.0f; s->cam_fwd[1] = 0.0f; s->cam_fwd[2] = 1.0f;
    if (cam) {
        float eye[3], at[3];
        if (e->peek(cam + 0x38ULL, eye, 12) && e->peek(cam + 0x44ULL, at, 12) &&
            eye[0] == eye[0] && at[0] == at[0]) {
            const float fx = at[0] - eye[0], fz = at[2] - eye[2];
            const float len = sqrtf(fx * fx + fz * fz);
            if (len > 1e-3f) {
                const float ux = fx / len, uz = fz / len;
                s->cam_fwd[0] = ux; s->cam_fwd[1] = 0.0f; s->cam_fwd[2] = uz;
                s->cam_right[0] = -uz; s->cam_right[1] = 0.0f; s->cam_right[2] = ux;
            }
        }
    }

    /* EventMgr active status (**0x84C9E090 + 104, never stale) & flowchart name (for ocarina song lightbar) */
    const uint64_t ev_holder = rd_u64(e->peek, e->main_base + OFF_EVENT_SLOT);
    const uint64_t ev_mgr = ev_holder ? rd_u64(e->peek, ev_holder) : 0;
    s->event_active = (ev_mgr && rd_u64(e->peek, ev_mgr + 104ULL) != 0) ? 1 : 0;
    s->event_name[0] = 0;
    const uint64_t emgr = rd_u64(e->peek, e->main_base + OFF_EVENTMGR);
    const uint64_t ep = emgr ? rd_u64(e->peek, emgr + 0x338ULL) : 0;
    if (ep) rd_cstr(e->peek, ep, s->event_name, sizeof s->event_name);

    /* WorldState (throttled to 200 ms) */
    if (now_ms - e->last_world_ms >= 200) {
        e->last_world_ms = now_ms;
        s->using_item = s->selected_item = -1;
        s->indoor = s->under_roof = 0;
        s->world_sec = -1;
        if (parts) {
            const uint64_t player = rd_u64(e->peek, parts + 0x358ULL);
            uint8_t b[0x20];
            if (player && e->peek(player + 0x7C0ULL, b, sizeof b)) {
                int32_t sel, use;
                memcpy(&sel, b + ((b[1] & 1) ? 0x1C : 0x10), 4);
                memcpy(&use, b + 0x18, 4);
                s->selected_item = sel;
                s->using_item = use;
            }
            const uint64_t env = rd_u64(e->peek, parts + 0x460ULL);
            if (env) {
                const uint32_t fl = rd_u32(e->peek, env + 0xA8ULL);
                s->indoor = (fl >> 14) & 1u;
                s->under_roof = (fl >> 5) & 1u;
            }
        }
        const uint64_t wm = rd_u64(e->peek, e->main_base + OFF_WORLDMGR);
        const uint64_t t1 = wm ? rd_u64(e->peek, wm + 0x578ULL) : 0;
        const uint64_t t2 = t1 ? rd_u64(e->peek, t1 + 0xD48ULL) : 0;
        uint8_t tc[0x60];
        if (t2 && e->peek(t2, tc, sizeof tc)) {
            int32_t sec;
            memcpy(&sec, tc + (((tc[9] >> 1) & 1) ? 0x50 : 0x20) + 8, 4);
            s->world_sec = sec;
        }
    }

    /* GameDataMgr fields */
    if (gd_ensure(e, now_ms)) {
        s->loading = gd_bool(e, H.loading, 0);
        s->paused = gd_bool(e, H.pause, 0) || gd_bool(e, H.pre_pause, 0) || gd_int(e, H.pause_req, 0) > 0;
        s->is_child = gd_bool(e, H.child, 0);
        s->life = gd_int(e, H.life, s->life);
        s->max_life = gd_int(e, H.max_life, s->max_life);
        s->rupee = gd_int(e, H.rupee, -1);
        s->mp = gd_int(e, H.mp, -1);
        s->mp_max = gd_int(e, H.mp_max, 0);
        s->arrows = gd_int(e, H.arrows, -1);
        s->seeds = gd_int(e, H.seeds, -1);
        s->bombs = gd_int(e, H.bombs, -1);
        s->chus = gd_int(e, H.chus, -1);
        s->nuts = gd_int(e, H.nuts, -1);
        s->sticks = gd_int(e, H.sticks, -1);
        s->wallet_m = gd_int(e, H.wallet_m, 0);
        s->wallet_l = gd_int(e, H.wallet_l, 0);
        s->death_reason = gd_enum(e, H.death);

        if (now_ms - e->last_strings_ms >= 400) {
            e->last_strings_ms = now_ms;
            gd_str(e, H.map, s->map_name, sizeof s->map_name);
            gd_str(e, H.weapon, s->weapon, sizeof s->weapon);
            gd_str(e, H.shield, s->shield, sizeof s->shield);
            gd_str(e, H.armor, s->armor, sizeof s->armor);
            gd_str(e, H.boot, s->boot, sizeof s->boot);
        }
    }

    /* Bounded enemy tracking: re-discover every 450 ms; poll HP & verbs every tick (tiny O(N) reads) */
    if (!s->paused && !s->loading) {
        if (now_ms - e->last_actor_scan_ms >= 450) {
            e->last_actor_scan_ms = now_ms;
            /* Preserve previous life/verb across re-scans so we don't miss a hit right on scan boundary */
            PotEnemy prev[POT_MAX_ENEMIES];
            const int prev_n = e->num_enemies;
            memcpy(prev, e->enemies, (size_t)prev_n * sizeof(PotEnemy));
            scan_enemies(e, actor, s->pos);
            for (int i = 0; i < e->num_enemies; i++) {
                for (int j = 0; j < prev_n; j++) {
                    if (prev[j].actor == e->enemies[i].actor) {
                        e->enemies[i].life = prev[j].life;
                        e->enemies[i].prev_verb = prev[j].prev_verb;
                        break;
                    }
                }
            }
        }
        int near_n = 0, boss_near = 0;
        float min_d = 999.0f, min_pan = 0.0f, min_front = 1.0f;
        for (int i = 0; i < e->num_enemies; i++) {
            PotEnemy *en = &e->enemies[i];
            float ep[3];
            if (e->peek(en->actor + 0x31CULL, ep, 12) && ep[0] == ep[0]) {
                en->x = ep[0]; en->y = ep[1]; en->z = ep[2];
            }
            const float dx = en->x - s->pos[0], dy = en->y - s->pos[1], dz = en->z - s->pos[2];
            const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
            const float inv = dist > 0.05f ? 1.0f / dist : 0.0f;
            const float pan = clampf((dx * s->cam_right[0] + dz * s->cam_right[2]) * inv, -1.0f, 1.0f);
            const float front = clampf((dx * s->cam_fwd[0] + dz * s->cam_fwd[2]) * inv, -1.0f, 1.0f);
            if (dist < 16.0f) near_n++;
            if (en->boss && dist < 24.0f) boss_near = 1;
            if (dist < min_d) { min_d = dist; min_pan = pan; min_front = front; }

            /* Check enemy HP drop (player hit!) */
            const int now_life = (int)rd_i32(e->peek, en->life_ptr, en->life);
            if (now_life >= 0 && now_life < en->life && en->life <= en->max_life) {
                const int dmg = en->life - now_life;
                s->hit_events++;
                s->hit_dmg_frac = (float)dmg / (float)(en->max_life > 0 ? en->max_life : 1);
                s->hit_pan = pan;
                s->hit_boss = en->boss;
                if (now_life == 0) {
                    s->kill_fx = en->family;
                    s->kill_pan = pan;
                }
            }
            if (now_life >= 0 && now_life <= en->max_life) en->life = now_life;

            /* Check enemy action verb transitions (attack telegraph / guard block) */
            const int vb = actor_verb0(e->peek, en->actor);
            if (vb != en->prev_verb && vb > 0) {
                en->prev_verb = vb;
                if (dist < 8.5f && (vb == V_BASIC_ATK || vb == V_LARGE_ATK || vb == V_JUMP_ATK ||
                                    vb == V_CHARGE || vb == V_THRUST_ATK || vb == V_SPIN_ATK)) {
                    s->telegraph_event = 1;
                    s->telegraph_pan = pan;
                    s->telegraph_boss = en->boss;
                } else if (dist < 5.0f && (vb == V_GUARD || vb == V_PARRY)) {
                    s->enemy_blocked_event = 1;
                }
            }
        }
        s->nearby_enemies = near_n;
        s->boss_near = boss_near;
        s->nearest_dist = min_d;
        s->nearest_pan = min_pan;
        s->nearest_front = min_front;
    }

    return 1;
}

/* ---- Quad pulse queue helpers ---- */
static void quad_pulse(PotEngine *e, int64_t now_ms, int l_amp, int r_amp, int freq, int dur_ms, int delay_ms, int heavy) {
    if (l_amp <= 0 && r_amp <= 0) return;
    int slot = 0;
    for (int i = 0; i < POT_QUAD_MAX; i++) {
        if (now_ms >= e->quad[i].end_ms) { slot = i; break; }
        if (e->quad[i].end_ms < e->quad[slot].end_ms) slot = i;
    }
    e->quad[slot].start_ms = now_ms + delay_ms;
    e->quad[slot].end_ms = now_ms + delay_ms + dur_ms;
    e->quad[slot].l_amp = (uint8_t)(l_amp > 8 ? 8 : (l_amp < 0 ? 0 : l_amp));
    e->quad[slot].r_amp = (uint8_t)(r_amp > 8 ? 8 : (r_amp < 0 ? 0 : r_amp));
    e->quad[slot].freq = (uint8_t)(freq < 10 ? 10 : (freq > 200 ? 200 : freq));
    e->quad[slot].heavy = heavy;
}

static void quad_sample(const PotEngine *e, int64_t now_ms, uint8_t *l_amp, uint8_t *r_amp, uint8_t *freq) {
    uint8_t la = 0, ra = 0, fr = 40;
    for (int i = 0; i < POT_QUAD_MAX; i++) {
        if (now_ms >= e->quad[i].start_ms && now_ms < e->quad[i].end_ms) {
            if (e->quad[i].l_amp > la) la = e->quad[i].l_amp, fr = e->quad[i].freq;
            if (e->quad[i].r_amp > ra) ra = e->quad[i].r_amp, fr = e->quad[i].freq;
        }
    }
    *l_amp = la; *r_amp = ra; *freq = fr;
}

static void set_flash(PotEngine *e, int64_t now_ms, uint8_t r, uint8_t g, uint8_t b, int ms) {
    e->flash_r = r; e->flash_g = g; e->flash_b = b;
    e->flash_dur_ms = ms > 1 ? ms : 1;
    e->flash_until_ms = now_ms + ms;
}

static inline int v_has(const PotEngine *e, int v) { return v >= 0 && v < 284 && e->verb_now[v]; }
static inline int v_entered(const PotEngine *e, int v) { return v >= 0 && v < 284 && e->verb_now[v] && !e->verb_prev[v]; }

/* ---- Main feel-thread update (~100 Hz) ---- */
void pot_update(PotEngine *e, const PotSnapshot *snap, const PotInput *in, PotSynth *synth, int64_t now_ms,
                int haptics_on, int triggers_on, int light_mode) {
    if (!e || !in || !snap) return;
    const PotSnapshot s = *snap;
    const float dt = e->last_update_ms > 0 ? clampf((float)(now_ms - e->last_update_ms) * 0.001f, 0.002f, 0.1f) : 0.01f;
    e->last_update_ms = now_ms;

    e->trig_l2 = (RenTriggerEffect){REN_TRIG_OFF, 0, 0, 0, 0};
    e->trig_r2 = (RenTriggerEffect){REN_TRIG_OFF, 0, 0, 0, 0};
    e->trig_l2_owns = 0;
    e->trig_r2_owns = 0;
    e->free_triggers = 0;
    e->raw_rumble_att = 1.0f;

    const int stale = !s.valid || (now_ms - s.tap_ms > 350);
    if (stale || s.loading) {
        e->free_triggers = 1;
        if (synth) {
            synth->hush_target = 1.0f;
            pot_loops_clear(synth);
        }
        e->prev_buttons = in->buttons;
        return;
    }

    PotSynth *hx = haptics_on ? synth : NULL;
    if (hx) hx->is_child = s.is_child;

    /* Update BSA verb set with 150 ms anti-flicker hold */
    memcpy(e->verb_prev, e->verb_now, sizeof e->verb_now);
    memset(e->verb_now, 0, sizeof e->verb_now);
    for (int i = 0; i < 5; i++) {
        const int v = s.verbs[i];
        if (v > 0 && v < 284) e->verb_seen_ms[v] = now_ms;
    }
    for (int v = 1; v < 284; v++) {
        if (e->verb_seen_ms[v] > 0 && now_ms - e->verb_seen_ms[v] <= 150) e->verb_now[v] = 1;
    }

    /* Update scene theme */
    if (strcmp(s.map_name, e->theme_map) != 0) {
        copy_str(e->theme_map, s.map_name, sizeof e->theme_map);
        e->theme = pot_classify_map(e->theme_map);
        e->next_ambient_ms = now_ms + 3000;
    }

    const uint32_t btn = in->buttons;
    const uint32_t pbtn = e->prev_buttons;
    const uint32_t pressed = btn & ~pbtn;
    const uint32_t released = ~btn & pbtn;
    const int iron = ci_has(s.boot, "HeavyBoot");
    const int hover = ci_has(s.boot, "HoverBoot");
    const int zora = ci_has(s.armor, "Zora");
    const int goron = ci_has(s.armor, "Goron");
    const int has_sword = s.weapon[0] != 0;
    const int two_handed = ci_has(s.weapon, "Giant") || ci_has(s.weapon, "Biggoron");
    const int kokiri = ci_has(s.weapon, "Kokiri");
    const int master = ci_has(s.weapon, "Master");

    /* Only active cutscenes/events freeze triggers (never stale EventMgr flowchart strings from past events) */
    const int in_event = strncmp(s.anim_name, "Evt", 3) == 0 || s.event_active;
    const int talk = v_has(e, V_TALK) || v_has(e, V_LISTEN);
    const int music = v_has(e, V_PLAY_MUSIC) || ci_has(s.anim_name, "Ocarina");
    const int swim = v_has(e, V_SWIM);
    const int under = v_has(e, V_DIVE) || v_has(e, V_QUICK_DIVE) || v_has(e, V_WATER_DIVE) || v_has(e, V_AIR_DIVE) || v_has(e, V_GUIDE_DIVE);
    const int climb = v_has(e, V_CLIMB) || v_has(e, V_CLIMB_LADDER);
    const int cliff = v_has(e, V_CLIFF_HOLD);
    const int ride = v_has(e, V_RIDE);
    const int push = v_has(e, V_PUSH_PULL);
    const int lift = v_has(e, V_LIFT);
    const int crawl = v_has(e, V_CRAWL);
    const int slide = v_has(e, V_SLIDE) || v_has(e, V_SLIP_DOWN);
    const int fishing = v_has(e, V_FISHING);
    const int hook = v_has(e, V_HOOK_SHOOT) || v_has(e, V_USE_HOOK) || v_has(e, V_INT_HOOKSHOT);
    const int busy = talk || music || in_event || v_has(e, V_SLEEP) || fishing;
    const int hands_busy = climb || cliff || swim || under || lift || push || crawl || ride;
    const PotMaterial mat = pot_material_of(s.map_name, s.indoor, swim || under);

    /* Position-derived speed for animations without physics vel (climb, crawl, push) */
    float pos_vel = 0.0f;
    if (e->have_prev_pos) {
        const float dx = s.pos[0] - e->prev_pos[0], dy = s.pos[1] - e->prev_pos[1], dz = s.pos[2] - e->prev_pos[2];
        pos_vel = sqrtf(dx * dx + dy * dy + dz * dz) / dt;
        if (pos_vel > 35.0f) pos_vel = 0.0f; /* teleport/warp jump */
    }
    memcpy(e->prev_pos, s.pos, sizeof e->prev_pos);
    e->have_prev_pos = 1;
    const float speed_h = sqrtf(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]);
    const float speed = speed_h > pos_vel * 0.85f ? speed_h : pos_vel * 0.85f;

    /* ---- Pause menu tactile navigation ---- */
    if (s.paused != e->was_paused) {
        if (hx) pot_fx_play(hx, s.paused ? POT_FX_MENU_OPEN : POT_FX_MENU_CLOSE, 1.0f, 0.0f, mat, now_ms);
        quad_pulse(e, now_ms, 2, 2, 60, 50, 0, 0);
        e->was_paused = s.paused;
    }
    if (s.paused) {
        e->free_triggers = 1;
        if (hx) {
            hx->hush_target = 1.0f;
            pot_loops_clear(hx);
            int dir = -1;
            if (btn & PAD_UP) dir = 0; else if (btn & PAD_RIGHT) dir = 2;
            else if (btn & PAD_DOWN) dir = 4; else if (btn & PAD_LEFT) dir = 6;
            else if (in->lx * in->lx + in->ly * in->ly > 0.25f) {
                dir = fabsf(in->lx) > fabsf(in->ly) ? (in->lx > 0 ? 2 : 6) : (in->ly > 0 ? 4 : 0);
            }
            if (dir >= 0 && (dir != e->prev_dir || now_ms >= e->nav_repeat_ms)) {
                const float np = (dir == 6) ? -0.75f : (dir == 2) ? 0.75f : 0.0f;
                pot_fx_play(hx, POT_FX_MENU_TICK, 1.0f, np, mat, now_ms);
                e->nav_repeat_ms = now_ms + (dir != e->prev_dir ? 360 : 125);
            }
            e->prev_dir = dir;
            if (pressed & PAD_CIRCLE) pot_fx_play(hx, POT_FX_MENU_CONFIRM, 1.0f, 0.0f, mat, now_ms);
            if (pressed & PAD_CROSS) pot_fx_play(hx, POT_FX_MENU_BACK, 1.0f, 0.0f, mat, now_ms);
            const int l2b = in->l2 > 0.78f, r2b = in->r2 > 0.78f;
            if ((pressed & PAD_L1) || (l2b && !e->prev_l2_btn)) pot_fx_play(hx, POT_FX_PAGE_FLIP, 1.0f, -0.5f, mat, now_ms);
            if ((pressed & PAD_R1) || (r2b && !e->prev_r2_btn)) pot_fx_play(hx, POT_FX_PAGE_FLIP, 1.0f, 0.5f, mat, now_ms);
            e->prev_l2_btn = l2b; e->prev_r2_btn = r2b;
        }
        e->prev_buttons = btn;
        /* Still keep lightbar updated softly on pause */
        goto compute_lightbar;
    }
    e->prev_dir = -1;

    /* ---- Combat events from bounded ActorMgr scan ---- */
    if (s.hit_events > 0) {
        const float st = 0.65f + clampf(s.hit_dmg_frac, 0.0f, 1.0f) * 0.85f;
        if (hx) {
            pot_fx_play(hx, POT_FX_ENEMY_HIT, st, s.hit_pan * 0.85f, mat, now_ms);
            if (e->combo_n >= 3) pot_fx_play(hx, POT_FX_FINISHER, 1.0f, s.hit_pan * 0.6f, mat, now_ms);
        }
        quad_pulse(e, now_ms, s.hit_boss ? 5 : 3, s.hit_boss ? 6 : 4, s.hit_boss ? 35 : 55, s.hit_boss ? 150 : 90, 0, s.hit_boss);
        set_flash(e, now_ms, 255, 245, 220, 110);
    }
    if (s.kill_fx > 0 && hx) {
        pot_fx_play(hx, (PotFxId)s.kill_fx, 1.0f, s.kill_pan * 0.7f, mat, now_ms);
    }
    if (s.telegraph_event) {
        if (hx) pot_fx_play(hx, POT_FX_TELEGRAPH, s.telegraph_boss ? 1.2f : 0.9f, s.telegraph_pan, mat, now_ms);
        e->brace_until_ms = now_ms + 420;
        set_flash(e, now_ms, 255, 170, 40, 150);
    }
    if (s.enemy_blocked_event && now_ms - e->last_swing_ms < 500) {
        if (hx) pot_fx_play(hx, POT_FX_BLOCKED, 1.0f, 0.5f, mat, now_ms);
        quad_pulse(e, now_ms, 0, 7, 80, 90, 0, 0);
    }

    /* ---- Aiming / Slingshot / Bow ---- */
    const int ammo = s.is_child ? s.seeds : s.arrows;
    const int has_ammo = (ammo != 0); /* -1 = unread sentinel: assume loaded; only 0 = confirmed empty */
    if (s.is_child != e->last_child) { e->last_ammo = -1; e->last_child = s.is_child; }
    const int verb_bow = v_has(e, V_USE_BOW) || v_has(e, V_DRAWN_BOW);
    const int at_aim_fov = (s.fov_deg > 1.0f && fabsf(s.fov_deg - 40.0f) < 1.5f);
    if (verb_bow || at_aim_fov) {
        if (e->aim_since_ms < 0) e->aim_since_ms = now_ms;
    } else {
        e->aim_since_ms = -1;
    }
    const int aim_hold_ms = (in->r2 > 0.05f) ? 30 : 80;
    const int aiming = (verb_bow || (e->aim_since_ms >= 0 && now_ms - e->aim_since_ms >= aim_hold_ms)) && !busy && !hook;
    if (e->was_aiming && !aiming) e->aim_end_ms = now_ms;
    e->was_aiming = aiming;

    /* Dampen raw Switch 2 continuous buzz during bow/slingshot draw so Pulse of Time's calibrated creak shines */
    if (aiming) e->raw_rumble_att = s.is_child ? 0.30f : 0.40f;

    if (ammo >= 0 && e->last_ammo >= 0 && ammo < e->last_ammo && (aiming || now_ms - e->aim_end_ms < 450)) {
        if (hx) pot_fx_play(hx, s.is_child ? POT_FX_SLING_RELEASE : POT_FX_BOW_RELEASE, 1.0f, 0.25f, mat, now_ms);
        quad_pulse(e, now_ms, 2, s.is_child ? 5 : 6, s.is_child ? 85 : 60, 85, 0, 0);
    } else if (ammo >= 0 && e->last_ammo >= 0 && ammo > e->last_ammo) {
        if (hx) pot_fx_play(hx, POT_FX_AMMO_GET, 1.0f, 0.0f, mat, now_ms);
    }
    if (ammo >= 0) e->last_ammo = ammo;

    if (aiming && !has_ammo && in->r2 > 0.82f && !e->dry_clicked) {
        if (hx) pot_fx_play(hx, POT_FX_DRY_FIRE, 1.0f, 0.5f, mat, now_ms);
        e->dry_clicked = 1;
    }
    if (in->r2 < 0.45f) e->dry_clicked = 0;

    if (aiming && !e->was_aiming_nock && has_ammo && hx) pot_fx_play(hx, POT_FX_NOCK, 1.0f, 0.35f, mat, now_ms);
    e->was_aiming_nock = aiming;

    if (aiming && has_ammo && in->r2 >= 0.94f && !e->full_draw) {
        if (hx) pot_fx_play(hx, POT_FX_DETENT, 1.0f, 0.55f, mat, now_ms);
        quad_pulse(e, now_ms, 0, 3, 180, 25, 0, 0);
        e->full_draw = 1;
    }
    if (in->r2 < 0.84f) e->full_draw = 0;

    if (aiming && hx) {
        const float deg_s = (fabsf(in->gyro[0]) + fabsf(in->gyro[1])) * 57.29578f;
        if (deg_s > 4.0f) e->aim_gyro_acc += (deg_s - 4.0f) * dt;
        if (e->aim_gyro_acc >= 4.0f) {
            e->aim_gyro_acc = 0.0f;
            pot_fx_play(hx, POT_FX_AIM_TICK, 0.8f, 0.0f, mat, now_ms);
        }
    } else {
        e->aim_gyro_acc = 0.0f;
    }

    /* ---- Melee Weapon Swings, Combos & Spin Attack Charge ---- */
    const int can_swing = has_sword && !aiming && !busy && !hands_busy;
    const int verb_swing = v_entered(e, V_BASIC_ATK) || v_entered(e, V_CONSEC_ATK) ||
                           v_entered(e, V_LARGE_ATK) || v_entered(e, V_DASH_ATK) || v_entered(e, V_RUSH_ATK);
    if ((can_swing && (pressed & PAD_SQUARE)) || (verb_swing && !aiming && !busy)) {
        if (pressed & PAD_SQUARE) e->square_down_ms = now_ms;
        if (now_ms - e->last_swing_ms > 125) {
            e->combo_n = (now_ms - e->last_swing_ms < 650) ? (e->combo_n < 3 ? e->combo_n + 1 : 3) : 1;
            float cs = e->combo_n == 1 ? 0.82f : (e->combo_n == 2 ? 0.96f : 1.22f);
            if (s.nearest_dist < 3.2f) cs *= 1.15f;
            const float dir_pan = (e->swing_dir == 1) ? 0.65f : -0.65f;
            if (two_handed) {
                if (hx) pot_fx_play(hx, POT_FX_SWING_HEAVY, cs, dir_pan, mat, now_ms);
                quad_pulse(e, now_ms, 5, 5, 45, 150, 0, 1);
            } else {
                const float light = kokiri ? 0.85f : 1.0f;
                const int tf = kokiri ? 105 : 80;
                if (hx) {
                    pot_fx_play(hx, POT_FX_SWING, cs * light, dir_pan, mat, now_ms);
                    if (master) pot_fx_play(hx, POT_FX_BLADE_RING, cs, dir_pan * 0.5f, mat, now_ms);
                }
                const int a1 = (int)(3.0f * cs), a2 = (int)(4.5f * cs);
                if (e->swing_dir == 1) {
                    quad_pulse(e, now_ms, a1, 0, tf, 50, 0, 0);
                    quad_pulse(e, now_ms, 0, a2, tf, 60, 65, 0);
                } else {
                    quad_pulse(e, now_ms, 0, a1, tf, 50, 0, 0);
                    quad_pulse(e, now_ms, a2, 0, tf, 60, 65, 0);
                }
            }
            e->swing_dir = 3 - e->swing_dir;
            e->last_swing_ms = now_ms;
        }
    }
    if ((btn & PAD_SQUARE) && e->square_down_ms >= 0 && can_swing && now_ms - e->square_down_ms > 340) {
        e->charge = clampf((float)(now_ms - e->square_down_ms - 340) / 880.0f, 0.0f, 1.0f);
    }
    if ((released & PAD_SQUARE) || !can_swing || v_entered(e, V_SPIN_ATK)) {
        if ((e->charge >= 0.35f && can_swing) || v_entered(e, V_SPIN_ATK)) {
            if (hx) pot_fx_play(hx, POT_FX_SPIN_RELEASE, 1.0f, 0.0f, mat, now_ms);
            set_flash(e, now_ms, 140, 200, 255, 300);
            quad_pulse(e, now_ms, 7, 0, 55, 110, 0, 1);
            quad_pulse(e, now_ms, 0, 7, 55, 110, 115, 1);
        }
        e->charge = 0.0f;
        e->square_down_ms = -1;
    }
    if (e->charge >= 0.99f && !e->full_charge) {
        if (hx) pot_fx_play(hx, POT_FX_DETENT, 1.1f, 0.0f, mat, now_ms);
        quad_pulse(e, now_ms, 3, 3, 180, 30, 0, 0);
        set_flash(e, now_ms, 140, 200, 255, 120);
        e->full_charge = 1;
    }
    if (e->charge < 0.95f) e->full_charge = 0;

    /* ---- BSA Action Verb One-Shots (Actions.cs) ---- */
    if (hx) {
        if (v_entered(e, V_ROLLING)) {
            pot_fx_play(hx, POT_FX_ROLL, 1.0f, 0.0f, mat, now_ms);
            quad_pulse(e, now_ms, 4, 0, 40, 60, 0, 0);
            quad_pulse(e, now_ms, 0, 4, 40, 60, 140, 0);
        }
        if (v_entered(e, V_BACKFLIP)) pot_fx_play(hx, POT_FX_FLIP, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_SIDESTEP)) pot_fx_play(hx, POT_FX_FLIP, 0.8f, in->lx >= 0 ? 0.5f : -0.5f, mat, now_ms);
        if (v_entered(e, V_JUMP) || v_entered(e, V_STEP_JUMP) || v_entered(e, V_CLIFF_JUMP) || v_entered(e, V_RIDE_JUMP))
            pot_fx_play(hx, POT_FX_JUMP, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_WATER_JUMP) || v_entered(e, V_WET) || (v_entered(e, V_SWIM) && !under))
            pot_fx_play(hx, POT_FX_SPLASH, 0.9f, 0.0f, POT_MAT_WATER, now_ms);
        if (v_entered(e, V_CLAMBER)) {
            pot_fx_play(hx, POT_FX_GRIP, 1.0f, -0.6f, mat, now_ms);
            pot_fx_play(hx, POT_FX_LIFT, 0.9f, 0.0f, mat, now_ms);
        }
        if (v_entered(e, V_JUMP_ATK) || v_entered(e, V_FALL_ATK) || v_entered(e, V_RIDE_JUMP_ATK)) {
            pot_fx_play(hx, POT_FX_SLAM, 1.0f, 0.0f, mat, now_ms);
            quad_pulse(e, now_ms, 7, 7, 35, 150, 180, 1);
        }
        if (v_entered(e, V_THRUST_ATK)) {
            pot_fx_play(hx, POT_FX_THRUST, 1.0f, 0.35f, mat, now_ms);
            quad_pulse(e, now_ms, 2, 6, 70, 65, 0, 0);
        }
        if (v_entered(e, V_HAMMER)) {
            pot_fx_play(hx, POT_FX_HAMMER, 1.0f, 0.0f, mat, now_ms);
            quad_pulse(e, now_ms, 8, 8, 30, 160, 0, 1);
            e->tick_r_until_ms = now_ms + 140;
            e->jolt_until_ms = now_ms + 80;
        }
        if ((v_entered(e, V_LOCK_WAIT) || v_entered(e, V_LOCK_MOVE)) && !e->verb_prev[V_LOCK_WAIT] && !e->verb_prev[V_LOCK_MOVE])
            pot_fx_play(hx, POT_FX_LOCK_ON, 1.0f, -0.4f, mat, now_ms);
        if (v_entered(e, V_OPEN_DOOR)) {
            pot_fx_play(hx, POT_FX_DOOR_OPEN, 1.0f, 0.0f, mat, now_ms);
            quad_pulse(e, now_ms, 4, 4, 25, 450, 0, 0);
        }
        if (v_entered(e, V_BOOTS_CHG)) pot_fx_play(hx, POT_FX_BOOTS_CLUNK, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_LIFT) || v_entered(e, V_PRE_LIFT)) pot_fx_play(hx, POT_FX_LIFT, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_THROW)) pot_fx_play(hx, POT_FX_THROW, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_PUT) || v_entered(e, V_LIFT_DROP)) pot_fx_play(hx, POT_FX_PUT, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_EMPTY_BOTTLE)) pot_fx_play(hx, POT_FX_BOTTLE, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_DIN_FIRE)) { pot_fx_play(hx, POT_FX_DIN_FIRE, 1.0f, 0.0f, mat, now_ms); set_flash(e, now_ms, 255, 110, 20, 600); }
        if (v_entered(e, V_NAYRU_LOVE)) { pot_fx_play(hx, POT_FX_NAYRU, 1.0f, 0.0f, mat, now_ms); e->nayru_until_ms = now_ms + 8000; }
        if (v_entered(e, V_WARP_ITEM)) { pot_fx_play(hx, POT_FX_FARORE, 1.0f, 0.0f, mat, now_ms); set_flash(e, now_ms, 80, 255, 140, 500); }
        if (v_entered(e, V_HOOK_SHOOT) || v_entered(e, V_USE_HOOK)) pot_fx_play(hx, POT_FX_HOOKSHOT_FIRE, 1.0f, 0.4f, mat, now_ms);
        if (v_entered(e, V_BOOMERANG)) pot_fx_play(hx, POT_FX_BOOMERANG, 1.0f, 0.4f, mat, now_ms);
        if (v_entered(e, V_BOOM_CATCH)) pot_fx_play(hx, POT_FX_BOOMERANG_CATCH, 1.0f, 0.3f, mat, now_ms);
        if (v_entered(e, V_DRAWN)) { pot_fx_play(hx, POT_FX_SWORD_DRAW, 1.0f, 0.25f, mat, now_ms); quad_pulse(e, now_ms, 0, 4, 60, 65, 160, 0); }
        if (v_entered(e, V_SHEATHED) || v_entered(e, V_PUTAWAY)) { pot_fx_play(hx, POT_FX_SHEATHE, 1.0f, -0.25f, mat, now_ms); quad_pulse(e, now_ms, 0, 3, 75, 45, 100, 0); }
        if (v_entered(e, V_GUARD) || v_entered(e, V_CROUCH_GUARD) || v_entered(e, V_NAYRU_GUARD) || v_entered(e, V_GUARD_BEAM)) {
            pot_fx_play(hx, POT_FX_SHIELD_BLOCK, 1.0f, -0.6f, mat, now_ms);
            e->kick_l_until_ms = now_ms + 150;
            quad_pulse(e, now_ms, 8, 3, 35, 140, 0, 1);
            if (v_entered(e, V_GUARD_BEAM)) set_flash(e, now_ms, 255, 255, 200, 200);
        }
        if (v_entered(e, V_GUARD_PERFECT) || v_entered(e, V_GUARD_RIPOSTE)) {
            pot_fx_play(hx, POT_FX_PERFECT, 1.0f, -0.5f, mat, now_ms);
            e->kick_l_until_ms = now_ms + 120;
            set_flash(e, now_ms, 255, 255, 255, 160);
        }
        if (v_entered(e, V_GUARD_BREAK) || v_entered(e, V_NAYRU_GBREAK) || v_entered(e, V_GUARD_FAIL)) {
            pot_fx_play(hx, POT_FX_GUARD_BREAK, 1.0f, -0.5f, mat, now_ms);
            e->jolt_until_ms = now_ms + 240;
        }
        if (v_entered(e, V_REPELLED)) {
            pot_fx_play(hx, POT_FX_REPELLED, 1.0f, 0.5f, mat, now_ms);
            e->tick_r_until_ms = now_ms + 120;
            quad_pulse(e, now_ms, 0, 7, 85, 90, 0, 0);
        }
        if (v_entered(e, V_SMALL_HIT)) e->hit_scale = 0.75f;
        if (v_entered(e, V_MED_HIT) || v_entered(e, V_STEALTH_HIT)) e->hit_scale = 1.0f;
        if (v_entered(e, V_HUGE_HIT) || v_entered(e, V_SMASH_HIT) || v_entered(e, V_CRIT_HIT)) e->hit_scale = 1.35f;
        if (v_entered(e, V_BIG_FALL) || v_entered(e, V_FALL_DMG)) {
            pot_fx_play(hx, POT_FX_LAND, 1.35f, 0.0f, mat, now_ms);
            e->jolt_until_ms = now_ms + 150;
        }
        if (v_entered(e, V_STAGGER)) pot_fx_play(hx, POT_FX_STAGGER, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_STRUGGLE) || v_entered(e, V_INT_STRUGGLE)) pot_fx_play(hx, POT_FX_STRUGGLE, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_FROZEN_BREAK) || v_entered(e, V_BREAK_FROZEN)) pot_fx_play(hx, POT_FX_SHATTER, 1.0f, 0.0f, POT_MAT_ICE, now_ms);
        if (v_entered(e, V_LIGHT_ARROW)) { pot_fx_play(hx, POT_FX_CHIME, 1.0f, 0.0f, mat, now_ms); set_flash(e, now_ms, 255, 250, 200, 450); }
        if (v_entered(e, V_OCA_NOTICE)) pot_fx_play(hx, POT_FX_CHIME, 1.0f, 0.0f, mat, now_ms);
        if (v_entered(e, V_STORM_IN) || v_entered(e, V_STORM_OUT)) {
            e->rain_until_ms = now_ms + 90000;
            pot_fx_play(hx, POT_FX_BOMB_EXPLODE, 0.85f, 0.0f, mat, now_ms);
            set_flash(e, now_ms, 230, 230, 255, 220);
            quad_pulse(e, now_ms, 6, 6, 30, 360, 0, 1);
        }
        if ((talk || strncmp(s.anim_name, "EvtTalk", 7) == 0) && (pressed & PAD_CIRCLE))
            pot_fx_play(hx, POT_FX_TEXT_TICK, 0.85f, 0.0f, mat, now_ms);
    }

    /* Fall & landing physics */
    const int in_air = v_has(e, V_FALL) || v_has(e, V_JUMP) || v_has(e, V_BACKFLIP);
    if (in_air) {
        if (s.vel[1] < e->min_vy) e->min_vy = s.vel[1];
        e->was_in_air = 1;
    } else if (e->was_in_air) {
        if (e->min_vy < -4.0f && hx) {
            const float lst = clampf((-e->min_vy - 3.5f) / 10.0f, 0.35f, 1.35f) * (iron ? 1.35f : hover ? 0.55f : 1.0f);
            pot_fx_play(hx, POT_FX_LAND, lst, 0.0f, mat, now_ms);
        }
        e->min_vy = 0.0f;
        e->was_in_air = 0;
    }

    /* Running footsteps & climbing alternating grips */
    if (!in_air && !swim && !under && !ride && !climb && !busy && speed > 2.2f && hx) {
        const float cadence = iron ? 2.1f : (s.is_child ? 3.5f : 3.0f);
        e->step_phase += speed * 0.42f * cadence * dt;
        if (e->step_phase >= 1.0f) {
            e->step_phase -= 1.0f;
            e->grip_side = -e->grip_side;
            pot_fx_play(hx, iron ? POT_FX_BOOTS_CLUNK : POT_FX_FOOTSTEP,
                        clampf(speed / 7.0f, 0.45f, 1.15f), 0.35f * (float)e->grip_side, mat, now_ms);
        }
    } else {
        e->step_phase = 0.0f;
    }
    if (climb && pos_vel > 0.35f && hx) {
        e->climb_accum += pos_vel * dt;
        if (e->climb_accum >= 0.42f) {
            e->climb_accum = 0.0f;
            e->grip_side = -e->grip_side;
            pot_fx_play(hx, POT_FX_GRIP, 0.95f, 0.65f * (float)e->grip_side, mat, now_ms);
            quad_pulse(e, now_ms, e->grip_side < 0 ? 4 : 0, e->grip_side > 0 ? 4 : 0, 75, 45, 0, 0);
        }
    } else {
        e->climb_accum = 0.0f;
    }

    /* Elemental & restraint holds */
    if (v_has(e, V_COMBUST)) e->burn_until_ms = now_ms + 400;
    if (v_has(e, V_FROZEN) || v_has(e, V_FROZEN_ICE) || v_has(e, V_FEEL_COLD)) e->freeze_until_ms = now_ms + 400;
    if (v_has(e, V_SHOCK) || v_has(e, V_PARALYZE) || v_has(e, V_SLEEP_PARA)) e->shock_until_ms = now_ms + 300;
    if (v_has(e, V_EATEN)) e->squeeze_until_ms = now_ms + 300;
    if (v_has(e, V_GUST) || v_has(e, V_STRONG_GUST) || v_has(e, V_WEAK_GUST)) e->wind_until_ms = now_ms + 300;
    if (v_has(e, V_RESTRAINT_PL) || v_has(e, V_RESTRAINT_EN) || v_has(e, V_RESTRAINT_SW))
        e->grabbed_until_ms = now_ms + 300;
    if (v_has(e, V_TERROR)) e->terror_until_ms = now_ms + 300;

    int grabbed = now_ms < e->grabbed_until_ms, terror = now_ms < e->terror_until_ms;
    if (grabbed && (v_entered(e, V_REL_RESTRAINT) || v_entered(e, V_UNSTICK))) { grabbed = 0; e->grabbed_until_ms = 0; }
    if (grabbed && (pressed & (PAD_CROSS | PAD_CIRCLE | PAD_SQUARE | PAD_TRIANGLE))) {
        e->grab_presses++;
        const int left = (e->grab_presses & 1) == 0;
        if (hx) pot_fx_play(hx, POT_FX_STRUGGLE, 0.7f, left ? -0.6f : 0.6f, mat, now_ms);
        quad_pulse(e, now_ms, left ? 6 : 0, left ? 0 : 6, 60, 70, 0, 0);
    }
    e->was_grabbed = grabbed; e->was_terror = terror;

    /* Underwater dive breath */
    if (under) { if (e->dive_start_ms < 0) e->dive_start_ms = now_ms; }
    else if (e->dive_start_ms >= 0) {
        if (!zora && now_ms - e->dive_start_ms > 5500 && hx) pot_fx_play(hx, POT_FX_AIR_GASP, 1.0f, 0.0f, mat, now_ms);
        e->dive_start_ms = -1;
    }

    /* ---- Equipment changes, Life, Rupees, Magic, Pouch Items ---- */
    if (hx) {
        if (e->prev_weapon[0] && s.weapon[0] && strcmp(e->prev_weapon, s.weapon) != 0)
            pot_fx_play(hx, POT_FX_EQUIP_SWORD, 1.0f, 0.35f, mat, now_ms);
        if (e->prev_shield[0] && s.shield[0] && strcmp(e->prev_shield, s.shield) != 0)
            pot_fx_play(hx, ci_has(s.shield, "Deku") ? POT_FX_EQUIP_SHIELD_WOOD : POT_FX_EQUIP_SHIELD_METAL, 1.0f, -0.35f, mat, now_ms);
        if (e->prev_boot[0] && s.boot[0] && strcmp(e->prev_boot, s.boot) != 0)
            pot_fx_play(hx, iron ? POT_FX_EQUIP_HEAVY : hover ? POT_FX_EQUIP_HOVER : POT_FX_EQUIP_CLOTH, 1.0f, 0.0f, mat, now_ms);
        if (e->prev_armor[0] && s.armor[0] && strcmp(e->prev_armor, s.armor) != 0)
            pot_fx_play(hx, POT_FX_EQUIP_CLOTH, 1.0f, 0.0f, mat, now_ms);
        if (e->last_sel >= 0 && s.selected_item >= 0 && s.selected_item != e->last_sel)
            pot_fx_play(hx, POT_FX_ITEM_TICK, 1.0f, 0.0f, mat, now_ms);
    }
    if (s.weapon[0]) copy_str(e->prev_weapon, s.weapon, sizeof e->prev_weapon);
    if (s.shield[0]) copy_str(e->prev_shield, s.shield, sizeof e->prev_shield);
    if (s.boot[0]) copy_str(e->prev_boot, s.boot, sizeof e->prev_boot);
    if (s.armor[0]) copy_str(e->prev_armor, s.armor, sizeof e->prev_armor);
    e->last_sel = s.selected_item;

    /* Life changes */
    if (e->last_life >= 0 && s.life < e->last_life) {
        e->jolt_until_ms = now_ms + 200;
        if (s.life <= 0) {
            if (hx) pot_fx_play(hx, POT_FX_HIT, 1.35f, 0.0f, mat, now_ms);
            e->dead_at_ms = now_ms; e->dead_until_ms = now_ms + 2500;
        } else {
            const float st = (0.65f + (float)(e->last_life - s.life) / 8.0f) * e->hit_scale;
            if (hx) pot_fx_play(hx, POT_FX_HIT, st, s.nearest_dist < 6.0f ? s.nearest_pan * 0.7f : 0.0f, mat, now_ms);
            quad_pulse(e, now_ms, 5, 5, 40, 200, 0, 1);
            set_flash(e, now_ms, 255, 0, 0, 260);
            e->hit_scale = 1.0f;
        }
    } else if (e->last_life > 0 && s.life > e->last_life && now_ms - e->last_heal_ms > 600) {
        if (hx) pot_fx_play(hx, POT_FX_HEAL, 1.0f, 0.0f, mat, now_ms);
        set_flash(e, now_ms, 60, 255, 120, 350);
        e->last_heal_ms = now_ms;
    }
    if (e->last_max_life > 0 && s.max_life > e->last_max_life) {
        if (hx) pot_fx_play(hx, POT_FX_TREASURE, 1.15f, 0.0f, mat, now_ms);
        set_flash(e, now_ms, 255, 60, 120, 1400);
    }
    e->last_life = s.life; e->last_max_life = s.max_life;

    /* Low-health heartbeat (<= 1 heart) */
    const int critical = s.life > 0 && s.life <= 4;
    if (critical && now_ms >= e->next_beat_ms) {
        if (hx) pot_fx_play(hx, POT_FX_HEARTBEAT, 1.0f, -0.3f, mat, now_ms);
        e->next_beat_ms = now_ms + (s.life <= 2 ? 780 : 1050);
    }

    /* Rupees, Magic & Pouch consumables */
    if (e->last_rupee >= 0 && s.rupee > e->last_rupee) {
        const int d = s.rupee - e->last_rupee;
        if (hx) pot_fx_play(hx, POT_FX_COIN, d >= 50 ? 1.3f : d >= 20 ? 1.15f : 1.0f, 0.0f, mat, now_ms);
        set_flash(e, now_ms, 255, 175, 0, 210);
    } else if (e->last_rupee >= 0 && s.rupee >= 0 && s.rupee < e->last_rupee && hx) {
        pot_fx_play(hx, POT_FX_COIN_SPEND, 1.0f, 0.0f, mat, now_ms);
    }
    e->last_rupee = s.rupee;

    if (e->last_mp >= 0 && s.mp >= 0 && s.mp < e->last_mp) {
        if (now_ms - e->last_mp_drop_ms < 1500) e->lens_until_ms = now_ms + 1500;
        if (now_ms >= e->lens_until_ms) {
            if (hx) pot_fx_play(hx, POT_FX_MAGIC_USE, 1.0f, 0.0f, mat, now_ms);
            set_flash(e, now_ms, 170, 60, 255, 280);
        }
        e->last_mp_drop_ms = now_ms;
    } else if (e->last_mp >= 0 && s.mp >= e->last_mp + 4 && now_ms - e->last_mp_fill_ms > 600) {
        if (hx) pot_fx_play(hx, POT_FX_MAGIC_FILL, 1.0f, 0.0f, mat, now_ms);
        e->last_mp_fill_ms = now_ms;
    }
    e->last_mp = s.mp;

    if (e->last_nuts >= 0 && s.nuts >= 0 && s.nuts < e->last_nuts) {
        if (hx) pot_fx_play(hx, POT_FX_NUT_FLASH, 1.0f, 0.0f, mat, now_ms);
        set_flash(e, now_ms, 255, 255, 240, 420);
        quad_pulse(e, now_ms, 5, 5, 110, 80, 0, 0);
    }
    if (e->last_bombs >= 0 && s.bombs >= 0 && s.bombs < e->last_bombs) e->fuse_until_ms = now_ms + 4200;
    if (e->last_chus >= 0 && s.chus >= 0 && s.chus < e->last_chus) {
        if (hx) pot_fx_play(hx, POT_FX_CHU_ROLL, 1.0f, 0.0f, mat, now_ms);
        quad_pulse(e, now_ms, 3, 3, 45, 700, 0, 0);
    }
    if (e->last_sticks >= 0 && s.sticks >= 0 && s.sticks < e->last_sticks && hx)
        pot_fx_play(hx, POT_FX_STICK_SNAP, 1.0f, 0.25f, mat, now_ms);
    e->last_nuts = s.nuts; e->last_bombs = s.bombs; e->last_chus = s.chus; e->last_sticks = s.sticks;

    /* Day/night transitions */
    const int hour = s.world_sec >= 0 ? s.world_sec / 3600 : -1;
    if (e->last_hour >= 0 && hour >= 0 && hour != e->last_hour && !s.indoor) {
        if (hour == 6) { if (hx) pot_fx_play(hx, POT_FX_SUNRISE, 1.0f, 0.0f, mat, now_ms); set_flash(e, now_ms, 255, 150, 80, 2000); }
        if (hour == 18) { if (hx) pot_fx_play(hx, POT_FX_NIGHTFALL, 1.0f, 0.0f, mat, now_ms); set_flash(e, now_ms, 120, 60, 160, 2000); }
    }
    e->last_hour = hour;

    /* ---- Continuous Procedural Loops (HapticLoops.cs) ---- */
    if (hx) {
        hx->underwater = under;
        hx->hush_target = (talk || in_event || music) ? 0.85f : (critical ? 0.35f : 0.0f);

        const float bow_lvl = (aiming && has_ammo && !s.is_child && in->r2 > 0.08f) ? clampf(in->r2, 0.0f, 1.0f) : 0.0f;
        const float sling_lvl = (aiming && has_ammo && s.is_child && in->r2 > 0.08f) ? clampf(in->r2, 0.0f, 1.0f) : 0.0f;
        pot_loop_set(hx, POT_LOOP_BOW_CREAK, bow_lvl, in->r2, 0.35f);
        pot_loop_set(hx, POT_LOOP_SLING_CREAK, sling_lvl, in->r2, 0.35f);
        pot_loop_set(hx, POT_LOOP_SPIN_CHARGE, e->charge > 0.02f ? e->charge : 0.0f, e->charge, 0.0f);
        pot_loop_set(hx, POT_LOOP_HOOK_CHAIN, hook ? 0.85f : 0.0f, 0.5f, 0.35f);
        pot_loop_set(hx, POT_LOOP_FISH_LINE, fishing ? clampf(0.30f + in->r2 * 0.65f, 0.0f, 1.0f) : 0.0f, in->r2, 0.2f);
        pot_loop_set(hx, POT_LOOP_SWIM, swim ? clampf(0.35f + speed * 0.14f, 0.2f, 0.9f) : 0.0f, clampf(speed / 5.0f, 0.0f, 1.0f), 0.0f);
        pot_loop_set(hx, POT_LOOP_UNDERWATER, under ? 0.75f : 0.0f, 0.5f, 0.0f);
        pot_loop_set(hx, POT_LOOP_RAIN, (!s.indoor && !s.under_roof && now_ms < e->rain_until_ms) ? 0.75f : 0.0f, 0.6f, 0.0f);
        pot_loop_set(hx, POT_LOOP_FALL_WIND, (v_has(e, V_FALL) && s.vel[1] < -5.0f) ? clampf((-s.vel[1] - 5.0f) / 14.0f, 0.0f, 1.0f) : 0.0f, clampf(-s.vel[1] / 18.0f, 0.0f, 1.0f), 0.0f);
        pot_loop_set(hx, POT_LOOP_BURN, now_ms < e->burn_until_ms ? 0.95f : 0.0f, 0.7f, 0.0f);
        pot_loop_set(hx, POT_LOOP_SHOCK, now_ms < e->shock_until_ms ? 0.95f : 0.0f, 0.8f, 0.0f);
        pot_loop_set(hx, POT_LOOP_FROZEN, now_ms < e->freeze_until_ms ? 0.80f : 0.0f, 0.5f, 0.0f);
        pot_loop_set(hx, POT_LOOP_SQUEEZE, now_ms < e->squeeze_until_ms ? 0.90f : 0.0f, 0.6f, 0.0f);
        pot_loop_set(hx, POT_LOOP_STRAIN, (push && speed > 0.25f) ? 0.75f : 0.0f, 0.5f, 0.0f);
        pot_loop_set(hx, POT_LOOP_WIND, now_ms < e->wind_until_ms ? 0.70f : 0.0f, 0.5f, 0.0f);
        pot_loop_set(hx, POT_LOOP_SLIDE, slide ? 0.75f : 0.0f, 0.6f, 0.0f);
        pot_loop_set(hx, POT_LOOP_CRAWL, (crawl && speed > 0.2f) ? 0.70f : 0.0f, 0.5f, 0.0f);
        pot_loop_set(hx, POT_LOOP_HOOVES, (ride && speed > 1.5f) ? clampf(speed / 11.0f, 0.3f, 1.0f) : 0.0f, clampf(speed / 12.0f, 0.0f, 1.0f), -in->lx * 0.5f);
        pot_loop_set(hx, POT_LOOP_FUSE, now_ms < e->fuse_until_ms ? 0.65f : 0.0f, clampf(1.0f - (float)(e->fuse_until_ms - now_ms) / 4200.0f, 0.0f, 1.0f), 0.3f);
        pot_loop_set(hx, POT_LOOP_DANGER, (s.boss_near && s.nearest_dist < 14.0f) ? clampf(1.0f - s.nearest_dist / 14.0f, 0.15f, 0.65f) : 0.0f, s.boss_near ? 0.7f : 0.3f, s.nearest_pan * 0.5f);
        pot_loop_set(hx, POT_LOOP_WARMTH, (e->theme == POT_THEME_FIRE && !goron) ? 0.22f : 0.0f, 0.3f, 0.0f);
    }

    /* ---- Dual Adaptive Triggers (L2 + R2) + Quad Pulses ---- */
    /* (2027-01-01, HAP5) A buzz that begins past a trigger's rest cannot be felt on one that nobody pulls. All it does there is send the motor out to its place and back, a whirr in
       the controller at every swing. So it goes to a trigger only while that is pulled. HOS_PS5_TRIGGER_PULSE_UNTOUCHED=1: to both, as before */
    for (int i = 0; i < 2; i++) {
        const int depth = (int)((i ? in->r2 : in->l2) * 255.0f);
        e->pulled[i] = e->pulled[i] ? depth >= 4 : depth > 12;   /* (RenHDrum's own measure: TRI_HOLD_ON, TRI_HOLD_OFF) */
    }
    const int l_feels = e->pulled[0] || e->pulse_untouched, r_feels = e->pulled[1] || e->pulse_untouched;
    if (triggers_on) {
        if (talk || in_event || music || (s.max_life > 0 && s.life <= 0)) {
            e->free_triggers = 1;
        } else {
            const int boot_mod = iron ? 1 : (hover ? -1 : 0);

            /* --- R2: Bow / Slingshot / Hookshot / Fishing / Spin Charge / Heavy Carry --- */
            if (aiming) {
                e->trig_r2_owns = 1;
                if (!has_ammo) {
                    /* Dry-fire stiff wall */
                    e->trig_r2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, 3, 8, 0, 0};
                } else if (s.is_child) {
                    /* Slingshot: firm elastic rubber tension pushing back right from pull start (4 -> 7) */
                    e->trig_r2 = (RenTriggerEffect){REN_TRIG_SLOPE, 1, 8, 4, 7};
                } else {
                    /* Adult Bow: heavy progressive bowstring tension up to full-draw wall (5 -> 8) */
                    e->trig_r2 = (RenTriggerEffect){REN_TRIG_SLOPE, 1, 8, 5, 8};
                }
            } else if (hook) {
                e->trig_r2_owns = 1;
                if (v_has(e, V_HOOK_SHOOT)) {
                    /* Chain rattling out/back */
                    if (r_feels) e->trig_r2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 1, 5, 32, 0};
                } else {
                    /* Crisp mechanical latch trigger break */
                    e->trig_r2 = (RenTriggerEffect){REN_TRIG_WEAPON, 3, 6, 7, 0};
                }
            } else if (fishing) {
                e->trig_r2_owns = 1;
                const uint8_t str = (uint8_t)(3 + (int)(in->r2 * 4.0f));
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, 1, str > 8 ? 8 : str, 0, 0};
            } else if (e->charge > 0.08f) {
                /* Rising spin-attack charge vibration in BOTH triggers */
                e->trig_r2_owns = 1;
                e->trig_l2_owns = 1;
                const uint8_t amp = (uint8_t)(2 + (int)(e->charge * 5.0f));
                const uint8_t freq = (uint8_t)(18 + (int)(e->charge * 28.0f));
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 0, amp, freq, 0};
                e->trig_l2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 0, amp, freq, 0};
            } else if (lift || push) {
                e->trig_r2_owns = 1;
                e->trig_l2_owns = 1;
                const uint8_t s_hold = (uint8_t)(4 + boot_mod);
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, 2, s_hold, 0, 0};
                e->trig_l2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, 2, s_hold, 0, 0};
            } else if (terror || grabbed) {
                e->trig_r2_owns = 1;
                e->trig_l2_owns = 1;
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, 0, 7, 0, 0};
                e->trig_l2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, 0, 7, 0, 0};
            } else if (now_ms < e->jolt_until_ms) {
                e->trig_r2_owns = 1;
                e->trig_l2_owns = 1;
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 0, 7, 26, 0};
                e->trig_l2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 0, 7, 26, 0};
            } else if (now_ms < e->tick_r_until_ms && r_feels) {
                e->trig_r2_owns = 1;
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 1, 6, 45, 0};
            }

            /* --- L2: Shield weight (Deku / Hylian / Mirror) armed during play & Block kick --- */
            int l2_steady = 0;   /* (HAP3) the weight alone: a pulse plays over it, and it is back after */
            if (!e->trig_l2_owns) {
                if (now_ms < e->kick_l_until_ms) {
                    e->trig_l2_owns = 1;
                    e->trig_l2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 0, 8, 35, 0};
                } else if (s.shield[0] != 0) {
                    int sw = ci_has(s.shield, "Mirror") ? 7 : ci_has(s.shield, "Hylian") ? 6 : 4;
                    uint8_t pos = ci_has(s.shield, "Deku") ? 2 : 1;
                    sw += boot_mod;
                    if (now_ms < e->brace_until_ms) sw += 1, pos = 0;
                    if (sw < 1) sw = 1;
                    if (sw > 8) sw = 8;
                    e->trig_l2_owns = 1;
                    e->trig_l2 = (RenTriggerEffect){REN_TRIG_FEEDBACK, pos, (uint8_t)sw, 0, 0};
                    l2_steady = e->pulse_over_weight;
                }
            }

            /* --- Quad directional pulses overlay (weapon swings, hits, parries, hooves, climbs) --- */
            uint8_t ql = 0, qr = 0, qf = 45;
            quad_sample(e, now_ms, &ql, &qr, &qf);
            if (ql > 0 && l_feels && (!e->trig_l2_owns || l2_steady)) {
                e->trig_l2_owns = 1;
                e->trig_l2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 1, ql, qf, 0};
            }
            if (qr > 0 && r_feels && !e->trig_r2_owns) {
                e->trig_r2_owns = 1;
                e->trig_r2 = (RenTriggerEffect){REN_TRIG_VIBRATION, 1, qr, qf, 0};
            }
        }
    }

compute_lightbar:
    /* ---- Light Bar Director (mode 1 = Dynamic Pulse of Time, mode 2 = Classic Hearts) ---- */
    if (light_mode == 2) {
        /* Classic Hearts mode (same as 4.6.0) */
        if (s.max_life > 0) {
            const float part = clampf((float)s.life / (float)s.max_life, 0.0f, 1.0f);
            float r = part >= 0.5f ? 2.0f * (1.0f - part) : 1.0f;
            float g = part >= 0.5f ? 1.0f : 2.0f * part;
            float br = 1.0f;
            if (s.life <= 4) br = 0.55f + 0.45f * sinf((float)(now_ms % 1000) * 0.006283185f);
            e->out_r = (uint8_t)(r * br * 255.0f);
            e->out_g = (uint8_t)(g * br * 200.0f);
            e->out_b = (uint8_t)(part >= 0.5f ? 20.0f * br : 0.0f);
            e->out_light_valid = 1;
        }
    } else if (light_mode == 1) {
        const double t = (double)now_ms * 0.001;
        /* Base tunic color */
        float tr = 20.0f, tg = 210.0f, tb = 45.0f;
        if (goron) { tr = 235.0f; tg = 50.0f; tb = 15.0f; }
        else if (zora) { tr = 20.0f; tg = 115.0f; tb = 255.0f; }

        /* Scene mood override (Scene.cs) */
        switch (e->theme) {
        case POT_THEME_FIRE:
            e->flicker = clampf(e->flicker + (pot_rng01(&e->rng) - 0.5f) * 0.22f, 0.55f, 1.0f);
            tr = 255.0f * e->flicker; tg = 85.0f * e->flicker; tb = 8.0f * e->flicker;
            break;
        case POT_THEME_WATER: {
            const float w = 0.65f + 0.35f * sinf((float)(2.51327 * t));
            tr = 10.0f * w; tg = (80.0f + 60.0f * w) * w; tb = 255.0f * w;
            break;
        }
        case POT_THEME_ORGANIC: {
            const float p = 0.45f + 0.55f * powf(fmaxf(0.0f, sinf((float)(3.92699 * t))), 4.0f);
            tr = 210.0f * p; tg = 40.0f * p; tb = 70.0f * p;
            break;
        }
        case POT_THEME_FOREST: {
            if (now_ms > e->sparkle_until_ms && pot_rng01(&e->rng) < 0.004f) e->sparkle_until_ms = now_ms + 90;
            if (now_ms < e->sparkle_until_ms) { tr = 200.0f; tg = 255.0f; tb = 80.0f; }
            else { const float b = 0.7f + 0.3f * sinf((float)(1.5708 * t)); tr = 20.0f * b; tg = 200.0f * b; tb = 60.0f * b; }
            break;
        }
        case POT_THEME_SHADOW: {
            const float b = 0.35f + 0.15f * sinf((float)(1.068 * t)) + 0.05f * pot_rng01(&e->rng);
            tr = 95.0f * b; tg = 0.0f; tb = 165.0f * b;
            break;
        }
        case POT_THEME_DESERT: {
            const float b = 0.8f + 0.2f * sinf((float)(8.168 * t)) * sinf((float)(1.319 * t));
            tr = 235.0f * b; tg = 160.0f * b; tb = 40.0f * b;
            break;
        }
        case POT_THEME_ICE:
            if (now_ms > e->sparkle_until_ms && pot_rng01(&e->rng) < 0.007f) e->sparkle_until_ms = now_ms + 65;
            if (now_ms < e->sparkle_until_ms) { tr = 255.0f; tg = 255.0f; tb = 255.0f; }
            else { tr = 110.0f; tg = 210.0f; tb = 255.0f; }
            break;
        case POT_THEME_GANON: {
            const float p = 0.4f + 0.6f * powf(0.5f + 0.5f * sinf((float)(1.885 * t)), 3.0f);
            tr = 170.0f * p; tg = 0.0f; tb = 14.0f * p;
            break;
        }
        case POT_THEME_HOLY: tr = 255.0f; tg = 225.0f; tb = 160.0f; break;
        case POT_THEME_DREAM:
            tr = 150.0f + 80.0f * sinf((float)(0.314 * t)); tg = 50.0f; tb = 255.0f;
            break;
        default: break;
        }

        /* Ocarina event song glows (Events.cs) */
        if (s.event_name[0]) {
            if (ci_has(s.event_name, "ZeldaLullaby")) { tr = 70.0f; tg = 120.0f; tb = 255.0f; }
            else if (ci_has(s.event_name, "EponaSong")) { tr = 235.0f; tg = 135.0f; tb = 40.0f; }
            else if (ci_has(s.event_name, "SariaSong") || ci_has(s.event_name, "Minuet")) { tr = 40.0f; tg = 240.0f; tb = 90.0f; }
            else if (ci_has(s.event_name, "SunSong") || ci_has(s.event_name, "Prelude")) { tr = 255.0f; tg = 220.0f; tb = 90.0f; }
            else if (ci_has(s.event_name, "TimeSong")) { tr = 80.0f; tg = 210.0f; tb = 255.0f; }
            else if (ci_has(s.event_name, "StormSong")) { tr = 150.0f; tg = 170.0f; tb = 255.0f; }
            else if (ci_has(s.event_name, "Bolero")) { tr = 255.0f; tg = 70.0f; tb = 15.0f; }
            else if (ci_has(s.event_name, "Serenade")) { tr = 40.0f; tg = 180.0f; tb = 255.0f; }
            else if (ci_has(s.event_name, "Requiem")) { tr = 245.0f; tg = 170.0f; tb = 50.0f; }
            else if (ci_has(s.event_name, "Nocturne")) { tr = 150.0f; tg = 40.0f; tb = 230.0f; }
        }

        /* Combat proximity tint (amber near foes, crimson near boss) */
        if (s.boss_near) { tr = tr * 0.35f + 220.0f * 0.65f; tg *= 0.25f; tb = tb * 0.25f + 20.0f * 0.65f; }
        else if (s.nearby_enemies > 0 && s.nearest_dist < 10.0f) {
            const float m = clampf(1.0f - s.nearest_dist / 10.0f, 0.0f, 0.55f);
            tr = tr * (1.0f - m) + 255.0f * m; tg = tg * (1.0f - m) + 155.0f * m; tb *= (1.0f - m);
        }

        /* Elemental & Spell overrides */
        if (now_ms < e->burn_until_ms) { tr = 255.0f; tg = 90.0f; tb = 10.0f; }
        else if (now_ms < e->freeze_until_ms) { tr = 130.0f; tg = 230.0f; tb = 255.0f; }
        else if (now_ms < e->shock_until_ms) { tr = 255.0f; tg = 245.0f; tb = 120.0f; }
        else if (now_ms < e->nayru_until_ms) { tr = 100.0f; tg = 220.0f; tb = 255.0f; }

        /* Low health red beat (<= 1 heart) */
        if (s.life > 0 && s.life <= 4) {
            const float beat = 0.5f + 0.5f * sinf((float)(now_ms % 900) * 0.0069813f);
            tr = 255.0f * (0.45f + 0.55f * beat); tg *= 0.15f; tb *= 0.10f;
        }
        if (s.paused) { tr *= 0.45f; tg *= 0.45f; tb *= 0.45f; }

        /* Flash overlay (hit / parry / treasure / rupee / spell) */
        if (now_ms < e->flash_until_ms) {
            const float f = clampf((float)(e->flash_until_ms - now_ms) / (float)e->flash_dur_ms, 0.0f, 1.0f);
            tr = tr * (1.0f - f) + (float)e->flash_r * f;
            tg = tg * (1.0f - f) + (float)e->flash_g * f;
            tb = tb * (1.0f - f) + (float)e->flash_b * f;
        }

        /* Smooth 80 ms exponential glide */
        if (!e->light_inited) {
            e->light_r = tr; e->light_g = tg; e->light_b = tb; e->light_inited = 1;
        } else {
            const float k = 1.0f - expf(-dt / 0.080f);
            e->light_r += (tr - e->light_r) * k;
            e->light_g += (tg - e->light_g) * k;
            e->light_b += (tb - e->light_b) * k;
        }
        e->out_r = (uint8_t)clampf(e->light_r, 0.0f, 255.0f);
        e->out_g = (uint8_t)clampf(e->light_g, 0.0f, 255.0f);
        e->out_b = (uint8_t)clampf(e->light_b, 0.0f, 255.0f);
        e->out_light_valid = 1;
    }

    e->prev_buttons = btn;
}
