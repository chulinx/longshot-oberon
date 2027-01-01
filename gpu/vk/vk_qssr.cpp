// (2027-01-01, QSR1) Sony's QSSR on the console: one of the temporal upscaler's engines (vk_temporal.h), in the Upscaler row beside FSR 3.1, FSR 4 and Off. It is the network the
// PS5 Pro's games scale with, out of the player's own libScePsmlMfsr2b.prx in the title's qssr folder: nothing of it is in the title, as with Lossless.dll. host/ps5/qssr.c loads
// it, has it write its commands for a frame, and puts those into the driver's command stream where the updates recorded here stand.
//
// It takes what FSR 4 takes from the chain: the scene in linear light, the depth with the near plane at 1, the motion with the actors' own in drawn pixels towards the frame before,
// the camera's jitter. The same depth and motion go to frame generation (vk_temporal.cpp publish_temporal). No reactive mask: it has none.
//
// Inside it works at one size, and its time and memory follow that, whatever the picture drawn this frame: on a base PS5 1.75 ms of the GPU at 2560x1440 from 2304x1296, 2.2 at
// 3840x2160 from 2560x1440. That size is the Render scale's; the dynamic resolution moves below it. At 4K the game draws 75 % of the output at most with it (qssr_scale_limit).
// Until its library is loaded, or when there is no room for its memory (64 MB at 2560x1440; FSR 3.1's own is let go for it), FSR 3.1 draws (temporal_mode).
//
// RX_VK_QSSR=0: not offered; 1: over the row, for a run. RX_VK_QSSR_MOST=<35-100>: another limit for what the game draws, in percent. For tests: RX_VK_QSSR_JITTER and
// RX_VK_QSSR_MOTION (1; 0: none, -1: the other way round), RX_VK_QSSR_SHARP=<0-100>: its own sharpening, over what the Sharpness row does.
#ifdef __PROSPERO__

#include "vk_qssr.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "../../host/ps5/qssr.h"
#include "upscaler_rows.h"
#include "vk_gprof.h"
#include "vk_internal.h"
#include "vk_menu.h"
#include "vk_temporal.h"
#include "vk_texture.h"

extern "C" uint64_t hos_ps5_direct_room(void);   // (host/ps5/win32_ps5.c: the title's free direct memory)
// (the driver's own, linked into the title: a view's description for the GPU. Called by its name, so that VK_EXT_descriptor_buffer need not be enabled for it)
extern "C" VKAPI_ATTR void VKAPI_CALL radv_GetDescriptorEXT(VkDevice device, const VkDescriptorGetInfoEXT* info, size_t size, void* descriptor);

#include "vk_work.h"   // (after the others: the commands here count as work)

namespace mkwvk {
namespace {

int env_number(const char* name, int unset) {
    const char* e = getenv(name);
    return e && *e ? atoi(e) : unset;
}
int env_qssr() {
    static const int v = env_number("RX_VK_QSSR", -1);
    return v;
}

constexpr uint32_t up8(uint32_t v) { return (v + 7) & ~7u; }
constexpr uint64_t kMostInside = 2880ull * 1624;   // (4K at 75 %: about FSR 3.1's own time there)

/// What is made for a size: QSSR's context and the buffer all its memory is in
struct Made {
    HosQssr* x = nullptr;
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    uint64_t address = 0, bytes = 0;
    uint32_t ow = 0, oh = 0, iw = 0, ih = 0;   // (the output, and the size it works at inside)
    ~Made() {
        hos_qssr_drop(x);
        if (buffer) destroy_buffer(buffer, memory);
    }
};
struct State {
    std::shared_ptr<Made> now;              // (the chain's lock)
    std::atomic<uint64_t> size{0};          // (its output, width << 32 | height; 0: none)
    std::atomic<uint64_t> wait_until{0};    // (no room for its memory: not asked again before this frame)
    std::atomic<bool> broken{false};        // (its frames failed: FSR 3.1 for the rest of the run)
    uint64_t large_since = 0;
    uint64_t drawn = 0, told = 0;
    uint32_t missed = 0, lost = 0, failures = 0;
};
State& st() {
    static State& s = *new State;   // (never destroyed: as the chain's own state)
    return s;
}

/// The size it works at inside for an output: what the Render scale lets the game draw there, and no less than what it draws now
void inside(uint32_t ow, uint32_t oh, uint32_t rw, uint32_t rh, uint32_t& iw, uint32_t& ih) {
    const uint32_t pct = (uint32_t)std::min(std::clamp(opts.res_scale, 35, 100), qssr_scale_limit());
    iw = std::min(up8(std::max(rw, ow * pct / 100)), ow), ih = std::min(up8(std::max(rh, oh * pct / 100)), oh);
}

/// Whether its memory for this output fits now (as for FSR 4's images, vk_fsr4_ps5.cpp: the line is the memory guard's); when not, FSR 3.1 draws for the next 600 frames
bool room_for(uint32_t ow, uint32_t oh) {
    uint32_t iw = 0, ih = 0;
    inside(ow, oh, 0, 0, iw, ih);
    const uint64_t need = 24ull * iw * ih + (4ull << 20), room = hos_ps5_direct_room();   // (a little over what it asks for)
    if (room >= need + (512ull << 20)) return true;
    st().wait_until.store(texture_frame_no() + 600, std::memory_order_relaxed);
    static std::atomic<int> told{0};
    if (told++ < 20) logf("vk: Sony QSSR: %llu MB free, no room for its %llu MB now: FSR 3.1 draws, asked again in 600 frames",
                          (unsigned long long)(room >> 20), (unsigned long long)(need >> 20));
    return false;
}

void let_go() {
    State& s = st();
    s.size.store(0, std::memory_order_relaxed), s.large_since = 0;
    if (s.now) temporal_later([old = std::move(s.now)] {});   // (freed once the GPU is done with it)
    s.now.reset();
}

bool start() { return true; }

int prepare(VkCommandBuffer, uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh, bool, uint32_t* in_w, uint32_t* in_h, const char** why) {
    State& s = st();
    *in_w = rw, *in_h = rh;   // (the inputs as large as the picture drawn: it takes any size up to its own inside)
    if (!qssr_ready(ow, oh)) return *why = "its library is not ready", 0;
    if (rw * 5 < ow || rh * 5 < oh) return *why = "a picture under a fifth of the output", 0;
    uint32_t iw = 0, ih = 0;
    inside(ow, oh, rw, rh, iw, ih);
    if (rw > iw || rh > ih) return *why = "a picture larger than it takes", 0;
    if (const Made* m = s.now.get(); m && m->ow == ow && m->oh == oh && rw <= m->iw && rh <= m->ih) {
        // (larger than it need be, the Render scale turned down: made again once that has stood for a while, not at every step of the slider)
        const bool large = (uint64_t)m->iw * m->ih * 100 > (uint64_t)iw * ih * 106;
        if (!large) s.large_since = 0;
        else if (!s.large_since) s.large_since = texture_frame_no();
        if (!large || texture_frame_no() - s.large_since < 90) return 1;
    }
    let_go();
    const auto m = std::make_shared<Made>();
    m->ow = ow, m->oh = oh, m->iw = iw, m->ih = ih;
    m->bytes = hos_qssr_need(ow, oh, iw, ih);
    if (m->bytes && create_device_buffer(m->bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, m->buffer,
                                         m->memory, true)) {
        VkBufferDeviceAddressInfo da{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        da.buffer = m->buffer;
        m->address = vkGetBufferDeviceAddress(dev.device, &da);
        if (m->address) m->x = hos_qssr_make(ow, oh, iw, ih, (void*)(uintptr_t)m->address, m->bytes);   // (on this console the GPU's address is the CPU's)
    } else {
        m->buffer = VK_NULL_HANDLE;
    }
    if (!m->x) {   // (never recorded: nothing in flight uses it)
        s.wait_until.store(texture_frame_no() + 600, std::memory_order_relaxed);
        logf("vk: Sony QSSR: %ux%u from %ux%u was not made (%llu MB, %s): FSR 3.1 draws, asked again in 600 frames", ow, oh, iw, ih, (unsigned long long)(m->bytes >> 20),
             !m->bytes ? "a size it does not take" : m->buffer ? "it refused" : "no memory");
        return *why = "its memory was not made", 0;
    }
    logf("vk: Sony QSSR: made for %ux%u from up to %ux%u, %llu MB", ow, oh, iw, ih, (unsigned long long)(m->bytes >> 20));
    s.now = m;
    s.size.store((uint64_t)ow << 32 | oh, std::memory_order_relaxed);
    return 2;
}

void describe(VkImageView view, VkDescriptorType type, uint32_t to[16]) {
    VkDescriptorImageInfo image{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorGetInfoEXT info{VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT};
    info.type = type;
    if (type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) info.data.pStorageImage = &image;
    else info.data.pSampledImage = &image;
    radv_GetDescriptorEXT(dev.device, &info, 64, to);
}

/// Three frames that failed, or one in eight whose commands never reached the GPU: not on this console, not now
bool give_up(const char* what) {
    State& s = st();
    if (!s.broken.exchange(true)) logf("vk: Sony QSSR: %s (%u failed, %u lost, %llu drawn): FSR 3.1 draws for the rest of this run", what, s.failures, s.lost, (unsigned long long)s.drawn);
    return false;
}

bool evaluate(VkCommandBuffer cmd, const TemporalFrame& f) {
    State& s = st();
    const Made* const m = s.now.get();
    if (!m || !f.color.view || !f.depth.view || !f.motion.view || !f.output.view) return false;
    static const float jitter = (float)std::clamp(env_number("RX_VK_QSSR_JITTER", 1), -1, 1), motion = (float)std::clamp(env_number("RX_VK_QSSR_MOTION", 1), -1, 1);
    static const float sharp = (float)std::clamp(env_number("RX_VK_QSSR_SHARP", 0), 0, 100) / 100.0f;
    HosQssrFrame k{};
    describe(f.output.view, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, k.out);
    describe(f.color.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, k.color);
    describe(f.motion.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, k.motion);
    describe(f.depth.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, k.depth);
    k.width = f.render_w, k.height = f.render_h;
    k.jitter[0] = f.jitter[0] * jitter, k.jitter[1] = f.jitter[1] * jitter;
    k.motion_scale[0] = k.motion_scale[1] = motion;
    k.near_z = f.near_z, k.far_z = f.far_z, k.exposure = 1.0f, k.sharpness = sharp;
    k.reversed = f.depth_reversed, k.encoding = 0;   // (0: linear light)
    const uint32_t missed = hos_qssr_missed() - s.missed;
    k.reset = f.reset || missed;   // (a frame lost: its history is not that of the frame before)
    if (missed) {
        s.missed += missed, s.lost += missed;
        logf("vk: Sony QSSR: %u frames' commands never reached the GPU (%u so far)", missed, s.lost);
        if (s.lost >= 8 && (uint64_t)s.lost * 8 > s.drawn) return give_up("its commands do not reach the GPU");
    }
    const GprofSpan span(cmd, "qssr");
    const int updates = hos_qssr_record(m->x, &k);
    if (!updates) {
        if (++s.failures >= 3) give_up("its frames fail");
        return false;
    }
    uint32_t data[HOS_QSSR_UPDATE / 4];
    for (int i = 0; i < updates; i++) {   // (its commands' place: qssr.c)
        hos_qssr_mark(data, i);
        vkCmdUpdateBuffer(cmd, m->buffer, hos_qssr_scratch(m->x) - m->address, sizeof data, data);
    }
    if (!s.drawn++) {
        logf("vk: Sony QSSR on the chain: %ux%u (inside %ux%u) -> %ux%u, jitter %+.3f %+.3f px of %u phases, near %.3f far %.1f%s", f.render_w, f.render_h, m->iw, m->ih, f.output.width,
             f.output.height, f.jitter[0], f.jitter[1], f.jitter_phases, f.near_z, f.far_z, f.depth_reversed ? "" : ", depth not reversed");
        logf("vk: Sony QSSR: its pictures: out %08x %08x %08x %08x %08x %08x %08x %08x, motion %08x %08x %08x %08x %08x %08x %08x %08x", k.out[0], k.out[1], k.out[2], k.out[3], k.out[4],
             k.out[5], k.out[6], k.out[7], k.motion[0], k.motion[1], k.motion[2], k.motion[3], k.motion[4], k.motion[5], k.motion[6], k.motion[7]);
    }
    if (s.drawn == 120 || s.drawn >= s.told + 1800) {   // (at the start, then every half minute at 60)
        HosQssrCounts c;
        hos_qssr_counts(&c);
        s.told = s.drawn;
        logf("vk: Sony QSSR: %.2f ms of the GPU a frame (the longest %.2f), %.2f of the CPU; %u frames, %u reached the GPU, %u lost; drawn now from %ux%u", c.gpu_ms, c.gpu_worst, c.cpu_ms,
             c.recorded, c.placed, c.missed, f.render_w, f.render_h);
    }
    return true;
}

uint64_t memory() { return st().now ? st().now->bytes : 0; }

// (hdr: it is given linear light and gives it back. retry: a frame that fails is that frame's alone. Not direct_output: the pass that writes the picture out comes right after its
// commands with a program of its own, which is what has the driver set its registers anew; and the chain's own sharpening is in it)
const TemporalEngine kEngine{.name = "Sony QSSR", .short_name = "QSSR", .start = start, .prepare = prepare, .evaluate = evaluate, .release = let_go,
                             .memory = memory, .hdr = [] { return true; }, .fsr_depth = true, .retry = true, .direct_output = false};
}   // namespace

const TemporalEngine* qssr_engine() { return &kEngine; }
bool qssr_env_chosen() { return env_qssr() > 0; }
bool qssr_chosen() { return env_qssr() != 0 && (env_qssr() > 0 || opts.dlss == upscaler_rows::QSSR); }

QssrWhy qssr_why() {
    if (!env_qssr()) return QSSR_ENV_OFF;
    if (st().broken.load(std::memory_order_relaxed)) return QSSR_FAILED;
    switch (hos_qssr_state()) {
    case HOS_QSSR_READY: return QSSR_OK;
    case HOS_QSSR_IDLE: case HOS_QSSR_LOADING: return QSSR_LOADING;
    case HOS_QSSR_NO_FILE: return QSSR_NO_FILE;
    default: return QSSR_FAILED;
    }
}

int qssr_scale_limit() {
    if (!qssr_chosen() || hos_qssr_state() != HOS_QSSR_READY || st().broken.load(std::memory_order_relaxed)) return 100;
    const uint64_t out = temporal_output_seen();
    if (!out) return 100;
    static const int env = env_number("RX_VK_QSSR_MOST", 0);
    if (env > 0) return std::clamp(env / 5 * 5, 35, 100);
    static std::atomic<uint64_t> kept{0};   // (the output it was worked out for, and the answer: asked many times a frame. An output is under 65536 a side)
    const uint64_t key = (out >> 32) << 24 | (out & 0xffff) << 8, was = kept.load(std::memory_order_relaxed);
    if ((was & ~0xffull) == key) return (int)(was & 0xff);
    const uint64_t w = out >> 32, h = out & 0xffffffffu;
    int pct = 100;
    while (pct > 35 && (uint64_t)up8((uint32_t)(w * pct / 100)) * up8((uint32_t)(h * pct / 100)) > kMostInside) pct -= 5;
    kept.store(key | (uint64_t)pct, std::memory_order_relaxed);
    return pct;
}

bool qssr_ready(uint32_t out_w, uint32_t out_h) {
    State& s = st();
    if (!dev.device || s.broken.load(std::memory_order_relaxed)) return false;
    if (hos_qssr_state() != HOS_QSSR_READY) {
        if (hos_qssr_state() == HOS_QSSR_IDLE) hos_qssr_load();
        return false;
    }
    if (!out_w || !out_h || ((out_w | out_h) & 7)) return false;   // (none seen yet; or not one of the sizes it takes)
    if (s.size.load(std::memory_order_relaxed) == ((uint64_t)out_w << 32 | out_h)) return true;
    // (the picture still drawn larger than it is to be with QSSR, the first frames at 4K: FSR 3.1 draws those)
    const int limit = qssr_scale_limit();
    if (limit < 100 && temporal_render_share() > limit * 100 + 200) return false;
    return texture_frame_no() >= s.wait_until.load(std::memory_order_relaxed) && room_for(out_w, out_h);
}

void qssr_probe(bool now) {
    if (now || qssr_chosen()) hos_qssr_load();
}

}   // namespace mkwvk

#endif
