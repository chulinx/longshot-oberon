// (UP47, upstream #4434) A slope bias on the sun's shadow maps while a temporal upscaler's camera jitter is on
// (vk_draw.cpp dynamic_state; RX_VK_SUN_JITTER_BIAS=0 turns it off). Plain code with no Vulkan calls.
//
// The sun shadow pass rebuilds each pixel's position from the scene's depth and offsets along a normal rebuilt from
// neighbouring depths, with no bias of its own on the sun cascades. Under sub-pixel camera jitter, rebuilt positions shift
// by up to half a pixel per frame; at grazing angles the normal offset is too short and walls flicker between lit and
// shadowed. A slope of 2 covers it at 960 lines and scales inversely with internal height (capped at 6). Alpha-tested
// casters (fragment stage reads a texture) and draws with an explicit bias are left untouched.
#pragma once

#include <cstdint>

namespace mkwvk::sun_jitter {

constexpr float kSlope = 2.0f, kSlopeLines = 960.0f;   // (the slope at that internal height)
constexpr float kSlopeMax = 6.0f;                      // (320 lines and fewer)
constexpr uint32_t kCharacterMapMax = 768;             // (square depth-only maps up to this side are character shadow maps)

/// Whether a draw's targets are a sun cascade map: 16-bit depth alone, square, larger than character shadow maps.
inline bool sun_map(int colors, bool depth16, uint32_t width, uint32_t height) {
    return colors == 0 && depth16 && width == height && width > kCharacterMapMax;
}

/// A sun map's draw as dynamic_state sees it
struct Draw {
    bool jittered = false;   // (a temporal upscaler's jitter is on the scene's camera)
    bool own_bias = false;   // (the game's polygon offset or RX_VK_CASCADE_BIAS is already active)
    bool cut_out = false;    // (its fragment stage reads a texture)
};

inline bool wanted(const Draw& d) { return d.jittered && !d.own_bias && !d.cut_out; }

/// The slope for a scene drawn `lines` high
inline float slope(uint32_t lines) {
    const float s = kSlope * kSlopeLines / (float)(lines ? lines : 1);
    return s < kSlopeMax ? s : kSlopeMax;
}

}  // namespace mkwvk::sun_jitter
