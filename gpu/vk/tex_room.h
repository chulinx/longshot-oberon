// (2026-12-31, ROOM3; PS5) The console's one memory holds the game, the renderer and the textures. What a new texture may take of it while it is short, how long one out of
// sight is kept, and in which order those made small come back. Whole numbers in, whole numbers out: _tools/tests/tex_room_test.cpp plays whole
// areas through it. vk_texture.cpp has the memory and the textures.
#pragma once
#include <algorithm>
#include <cstdint>

namespace mkwvk::tex_room {

constexpr uint64_t MB = 1ull << 20;

/// reserve: kept for the game's own memory and the driver's (HOS_PS5_TEX_RESERVE_MB, 768). emergency: where the memory guard lets go of everything not in use (384). A new
/// texture that leaves the reserve whole is made whole; under it one loses detail in four steps, not all of it at once
struct Lines {
    uint64_t reserve = 768 * MB, emergency = 384 * MB;
    uint64_t step() const { return reserve > emergency ? (reserve - emergency) / 4 : 0; }
};

/// What a texture is for the player: the colour of things; what lights them (normals, roughness, masks), where a level less shows far less; the world's material arrays, the
/// ground under everything: 287 MB each at their own size, two of them, and the last to lose any
enum class Kind { Colour, Light, World };

/// The longest side a texture may have that leaves `left` free; 0: its own
inline uint32_t longest(uint64_t left, const Lines& l, Kind k) {
    constexpr uint32_t side[] = {0, 512, 256, 128, 32};
    const uint64_t s = l.step();
    if (left <= l.emergency) return side[4];
    int at = left >= l.reserve ? 0 : left >= l.reserve - s ? 1 : left >= l.reserve - 2 * s ? 2 : 3;
    if (k == Kind::Light && left < l.reserve) at = std::min(at + 1, 4);
    return k == Kind::World ? side[std::max(at - 1, 0)] * 3 / 2 : side[at];   // (1365 wide at its own size: 768 lets half of it in)
}

/// How many of its top levels a texture goes without, `skip` of them left out already: as few as the memory left after it allows. bytes(n): what it takes without n
template <class Bytes>
uint32_t leave_out(uint32_t side, uint32_t levels, uint32_t skip, uint64_t room, const Lines& l, Kind k, Bytes bytes) {
    while (skip + 1 < levels) {
        const uint64_t b = bytes(skip);
        const uint32_t most = longest(room > b ? room - b : 0, l, k);
        if (!most || (side >> skip) <= most) break;
        skip++;
    }
    return skip;
}

/// How long (ms) a texture stays that nothing has drawn, once free memory is under the line where the background eviction begins (`from`): long enough to turn round and back
/// while there is more than the reserve, shorter as that goes. In time, not in presents: 90 to 210 presents were three to seven
/// seconds at 30 a second and half of that at 60, and what was behind the player came in again at the next turn. Longer than those too:
/// with new ones made smaller in time the memory holds without letting go so soon (_tools/tests/tex_room_areas.cpp plays areas through these
/// rules and 4.6.0's: the least free 566 MB where it was 392, a third of the blur, less made again)
inline uint64_t keep_ms(uint64_t room, uint64_t from, const Lines& l) {
    constexpr uint64_t longest_ms = 12000, reserve_ms = 8000, least_ms = 4000;
    if (room >= from || from <= l.reserve) return longest_ms;
    if (room >= l.reserve) return reserve_ms + (longest_ms - reserve_ms) * (room - l.reserve) / (from - l.reserve);
    const uint64_t low = l.reserve - 3 * l.step();
    return room <= low ? least_ms : least_ms + (reserve_ms - least_ms) * (room - low) / (l.reserve - low);
}

/// One made small
struct Small {
    uint64_t seen = 0;     // the present it was last drawn at
    uint64_t bytes = 0;    // what it takes at its own size
    uint32_t lost = 0;     // levels it goes without
    bool busy = false;     // work on the GPU still reads it
    bool world = false;    // (Kind::World)
    uint32_t at = 0;       // (the caller's)
};
constexpr uint64_t kInView = 3;   // (presents)

/// Which of two comes back first: what is in view; then what lost most; of those the smaller, so that a pass sharpens as many as it can
inline bool sooner(const Small& a, const Small& b, uint64_t now) {
    const bool va = now <= a.seen + kInView, vb = now <= b.seen + kInView;
    if (va != vb) return va;
    if (a.lost != b.lost) return a.lost > b.lost;
    if (a.bytes != b.bytes) return a.bytes < b.bytes;
    return a.seen > b.seen;
}

/// What one pass brings back. Every one of them is read, decoded and packed again in the next frame: the pass is held to a few MB, and to a third of that while the
/// picture brings in new ones by itself (a turn). One larger than all of it goes alone. Each must leave `floor` free
struct Pass {
    uint64_t room = 0, floor = 0, floor_world = 0, bytes = 2 * MB;
    int count = 16, busy = 4;
    int taken = 0;
    bool take(const Small& s) {
        if (count <= 0 || (s.busy && busy <= 0) || (taken && s.bytes > bytes)) return false;
        if (room < (s.world ? floor_world : floor) + s.bytes) return false;
        room -= s.bytes, bytes -= std::min(bytes, s.bytes);
        count--, busy -= s.busy, taken++;
        return true;
    }
    bool full() const { return count <= 0 || (taken && !bytes); }
};

/// A target the GPU drew that the last area left behind (its static shadow map: 162 MB at three quarters of its size, 288 whole) goes once the next one is drawn: large, and
/// not used since the load began, but for the load's first presents
constexpr uint64_t kLeftBehind = 64 * MB;
inline bool left_behind(uint64_t bytes, uint64_t seen, uint64_t load_began) { return bytes >= kLeftBehind && seen <= load_began + 10; }

} // namespace mkwvk::tex_room
