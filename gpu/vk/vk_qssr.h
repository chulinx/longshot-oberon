// (2027-01-01, QSR1) Sony's QSSR on the console, one of the temporal upscaler's engines (vk_temporal.h; vk_qssr.cpp), out of the player's own libScePsmlMfsr2b.prx
// (host/ps5/qssr.c). Where it cannot draw, FSR 3.1 does.
#pragma once
#ifdef __PROSPERO__

#include <cstdint>

namespace mkwvk {

struct TemporalEngine;

const TemporalEngine* qssr_engine();
/// Chosen for this run: on the Upscaler row, or by RX_VK_QSSR=1 over it. RX_VK_QSSR=0: not there at all
bool qssr_chosen();
bool qssr_env_chosen();   // (RX_VK_QSSR=1)
/// What the row says of it: it can draw, its library is still to be loaded, it is off for this run, its file is not there, or the file did not do here (the log says why)
enum QssrWhy { QSSR_OK, QSSR_LOADING, QSSR_ENV_OFF, QSSR_NO_FILE, QSSR_FAILED };
QssrWhy qssr_why();
/// Its library is there and its memory too, or there is room for it. The first call has the library loaded, on a thread of its own: until then FSR 3.1 draws (temporal_mode).
/// Asked many times a frame, on several threads
bool qssr_ready(uint32_t out_w, uint32_t out_h);
/// The largest share of the output, in percent, that the game is to draw with QSSR: what it takes of the GPU follows that size, and past it it would take more than FSR 3.1.
/// 100 where nothing limits it: QSSR not chosen, its library not there, or an output it takes whole
int qssr_scale_limit();
/// The library loaded ahead of the first upscale, where QSSR is chosen (the title's start); now: in any case (the menu's row coming to it)
void qssr_probe(bool now = false);
/// The gameplay upscale's output as last seen, width << 32 | height, 0 before the first (vk_temporal.cpp)
uint64_t temporal_output_seen();

}   // namespace mkwvk

#endif
