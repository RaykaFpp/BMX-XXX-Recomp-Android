#pragma once
// Renderer statistics the in-game performance overlay reads. The backend publishes them once a
// frame; the overlay only loads atomics, so neither side needs a lock or a backend dependency.
#include <atomic>
#include <cstdint>

namespace gpu {

struct RenderStats {
    std::atomic<uint32_t> gpu_us{0};       // GPU time of the last completed frame, 0 when unavailable
    std::atomic<uint32_t> draw_us{0};      // CPU time recording this frame's draws
    std::atomic<uint32_t> present_us{0};   // CPU time of the present (blit + UI + queue submit)
    std::atomic<uint32_t> draws{0};        // draw calls in the last frame
    std::atomic<uint32_t> passes{0};       // render passes in the last frame
    std::atomic<uint32_t> target_w{0};     // frame target, pixels
    std::atomic<uint32_t> target_h{0};
    std::atomic<uint32_t> window_w{0};     // output, pixels
    std::atomic<uint32_t> window_h{0};
    std::atomic<uint32_t> fps_x10{0};
};

inline RenderStats g_stats;

}  // namespace gpu
