// Hooks for BMX XXX default.xbe (USA, title id 0x4143000E, XDK 5028,
// SHA-1 666619b4b103b41c33f66d07ed4ee9245e2df934).
//
// Frame-rate independent simulation. The image stores 1/60 s (0x3C888889) in 0x27386C and also
// pushes that same constant directly as the delta argument at 35 guest sites. A fixed 1/60 s per
// update made the game crawl at 30 fps and run 2-4x too fast at 120/240 fps. Every consumer is now
// fed the real elapsed time between D3DDevice_Swap calls:
//   bmx_frame_dt  - after the store at 0x1E306, replaces 0x27386C
//   bmx_read_dt   - before each read of 0x27386C, refreshes it (the store path is not reached on
//                   every guest frame, so the readers must not trust a stale value)
//   bmx_push_dt   - after each direct `push 0x3C888889`, overwrites [ctx.esp]
//   bmx_local_dt  - after the stack-local store at 0x53AF9, overwrites [ctx.esp+0x14]
//   bmx_clock_dt  - after sub_000AA400's guest dt store at 0xAA405, replaces that value at 0x25F590
//                   with the real elapsed time. 0x25F590 is the time base the bike integrators
//                   actually multiply into velocity/position; the guest clamps its own dt to
//                   [16.7 ms, 33.3 ms], so at 120/240 fps it fed 2x/4x real time to the physics and
//                   the bike still sped up even though every dt above was correct. The same real
//                   dt also rewrites the 16.6667 ms constant at 0x1E8D4C used by the eight gameplay
//                   mode handlers to advance the absolute clock at 0x2427DC (timers/animation).
// The host's frame pacing is untouched; only the delta handed to the guest changes. Set BMX_NO_STEP
// to any non-zero value to keep the stock behaviour for bisecting a defect.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "app/app.h"
#include "common/cheats.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

namespace {

// The engine cannot use a zero or runaway step: a long stall would otherwise jump the world
// forward in one frame, and a zero delta can divide by zero in the guest. 0.25 s is the console's
// own ceiling; the tiny floor also makes the "Freeze" cheat read as almost still, not a trap.
constexpr float kMinDt = 1.0f / 10000.0f;
constexpr float kMaxDt = 0.25f;

bool HookOff(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] && std::strcmp(v, "0") != 0;
}

// Once-per-second diagnostics so a log from the device can prove what the guest actually received.
std::atomic<uint32_t> g_frame_calls{0};
std::atomic<uint32_t> g_read_calls{0};
std::atomic<uint32_t> g_push_calls{0};
std::atomic<uint32_t> g_local_calls{0};
std::atomic<uint32_t> g_clock_calls{0};
std::atomic<uint32_t> g_cheat_calls{0};
// The value bmx_clock_dt wrote to 0x25F590: the dt the physics integrators really consumed.
std::atomic<float> g_phys_dt{0.0f};
std::atomic<uint64_t> g_last_diag_ns{0};

void LogDiag(float raw, float clamped, float capped, float dt) {
    using clock = std::chrono::steady_clock;
    const uint64_t now = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      clock::now().time_since_epoch())
                                      .count());
    uint64_t last = g_last_diag_ns.load(std::memory_order_relaxed);
    if (now - last < 1000000000ull) return;
    if (!g_last_diag_ns.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    LOGI("dt-diag: raw=%.2fms clamp=%.2fms cap=%.2fms dt=%.2fms phys=%.2fms "
         "frame=%u read=%u push=%u local=%u clock=%u fps_cap=%u step=%u cheat=%u",
         raw * 1000.0f, clamped * 1000.0f, capped * 1000.0f, dt * 1000.0f,
         g_phys_dt.load(std::memory_order_relaxed) * 1000.0f,
         g_frame_calls.exchange(0, std::memory_order_relaxed),
         g_read_calls.exchange(0, std::memory_order_relaxed),
         g_push_calls.exchange(0, std::memory_order_relaxed),
         g_local_calls.exchange(0, std::memory_order_relaxed),
         g_clock_calls.exchange(0, std::memory_order_relaxed),
         app::kFixedFps, 0u,  // fixed 60 fps, real-time pacing
         g_cheat_calls.exchange(0, std::memory_order_relaxed));
}

// One second of simulation per second of wall clock, whatever the frame rate. Every dt consumer
// uses this same value. `raw` is published by D3DDevice_Swap from a steady clock between presents.
float FrameStepSeconds() {
    const float raw = app::FrameElapsed();
    float elapsed = raw;
    if (!(elapsed > 0.0f) || !std::isfinite(elapsed)) elapsed = 1.0f / 60.0f;
    elapsed = std::clamp(elapsed, kMinDt, kMaxDt);
    const float clamped = elapsed;

    // No frame-pacing cap any more: the presentation rate is fixed and the simulation gets the time
    // that really passed. `capped` is kept in the log so old and new logs stay comparable.
    const float capped = elapsed;

    const float dt = std::clamp(elapsed * cheats::SpeedMultiplier(), kMinDt, kMaxDt);
    LogDiag(raw, clamped, capped, dt);
    return dt;
}

uint32_t DtBits(float dt) {
    uint32_t bits = 0;
    std::memcpy(&bits, &dt, sizeof bits);
    return bits;
}

}  // namespace

void bmx_frame_dt(X86Context& ctx, uint8_t* base) {
    (void)ctx;
    (void)base;
    if (HookOff("BMX_NO_STEP")) return;  // keep the image's fixed 1/60 s

    static std::once_flag once;
    std::call_once(once, [] { LOGI("frame: real elapsed frame step enabled (BMX_NO_STEP disables it)"); });

    g_frame_calls.fetch_add(1, std::memory_order_relaxed);
    const float dt = FrameStepSeconds();
    X86_MEM32(0x27386Cu) = DtBits(dt);
    // the performance panel's "game" row now reports what the guest really got
    app::SetGameDt(dt);
}

// Runs before every `mov reg, [0x27386C]`. The single store hook at 0x1E306 is only reached on some
// guest paths, so a reader can otherwise pick up the boot-time 1/60 constant long after the game
// switched to a different frame rate. Refreshing at the read makes every consumer correct.
void bmx_read_dt(X86Context& ctx, uint8_t* base) {
    (void)ctx;
    (void)base;
    if (HookOff("BMX_NO_STEP")) return;
    g_read_calls.fetch_add(1, std::memory_order_relaxed);
    X86_MEM32(0x27386Cu) = DtBits(FrameStepSeconds());
}

// After a direct `push 0x3C888889`: the constant is at [ctx.esp] and is consumed by the following
// call as its delta argument (0xA5F10, 0xBCC30, 0x5E260, 0xE0E50, ...).
void bmx_push_dt(X86Context& ctx, uint8_t* base) {
    (void)base;
    if (HookOff("BMX_NO_STEP")) return;
    g_push_calls.fetch_add(1, std::memory_order_relaxed);
    X86_MEM32(ctx.esp) = DtBits(FrameStepSeconds());
}

// One update path stages the same constant in a stack slot instead of pushing it immediately:
// 0x53AF9 `mov [esp+0x14], 0x3C888889`, read back at 0x53B01 and pushed at 0x53B0B.
void bmx_local_dt(X86Context& ctx, uint8_t* base) {
    (void)base;
    if (HookOff("BMX_NO_STEP")) return;
    g_local_calls.fetch_add(1, std::memory_order_relaxed);
    X86_MEM32(ctx.esp + 0x14u) = DtBits(FrameStepSeconds());
}

// The image keeps a second time base that none of the dt hooks above reached. sub_000AA400 is the
// single per-frame dispatcher upstream of all eight gameplay mode handlers; it computes its own dt
// from rdtsc, clamps it to [16.7 ms, 33.3 ms] and stores it to 0x25F590 before dispatching
// 0x13AF0 -> 0x14010 -> 0x1D230 -> mode table. That clamped value is what the bike integrators
// multiply into velocity and position (`fmul [0x25F590]` at 0x119FC6/0x11A756/...), so at 120 fps
// a real 8.33 ms frame became 16.7 ms of physics: 2x travel speed, 4x at 240 fps. This is also the
// only write to 0x25F590 in the whole image, so replacing it here is enough for every consumer.
// The eight handlers also advance the absolute millisecond clock at 0x2427DC by the fixed 16.6667
// constant at 0x1E8D4C (`fld [0x2427DC] / fadd [0x1E8D4C] / fstp [0x2427DC]`); rewrite that from
// the same real dt so timers and animation stay in step with the physics. Both operands are read
// from guest memory at run time, not folded into immediates, so no generated code needs to change.
// This is also the only per-frame hook reached in menus, so the guest cheat fields are reapplied
// here: the title's UI reads them in menus, and a level restart rebuilds them in gameplay.
void bmx_clock_dt(X86Context& ctx, uint8_t* base) {
    (void)ctx;
    (void)base;
    if (cheats::ApplyGuest())
        g_cheat_calls.fetch_add(1, std::memory_order_relaxed);
    if (HookOff("BMX_NO_STEP")) return;
    g_clock_calls.fetch_add(1, std::memory_order_relaxed);
    const float dt = FrameStepSeconds();
    X86_MEMF32(0x25F590u) = dt;             // actual per-frame physics step, seconds
    X86_MEMF32(0x1E8D4Cu) = dt * 1000.0f;   // absolute-clock increment, milliseconds
    g_phys_dt.store(dt, std::memory_order_relaxed);
}
