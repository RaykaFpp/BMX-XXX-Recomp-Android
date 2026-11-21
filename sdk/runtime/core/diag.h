#pragma once
#include <array>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

// diagnostics switched on by environment variables, read once
namespace diag {

// The last GPU/driver call this thread made, as text. A fault inside vkCreateGraphicsPipelines
// or vkCreateImage faults in the driver, where the host backtrace names no call at all; the
// crash handler prints this line so the log says which call was in flight. thread_local, so the
// handler (which runs on the faulting thread) reads that thread's own step.
inline char* StepBuffer() {
    static thread_local char buf[192] = {};
    return buf;
}
inline void Step(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
inline void Step(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(StepBuffer(), 192, fmt, ap);
    va_end(ap);
}
inline const char* LastStep() { return StepBuffer(); }
// A literal mark for the hot path (one draw): no formatting, so it costs a handful of loads.
inline void Mark(const char* s) {
    char* b = StepBuffer();
    size_t i = 0;
    for (; s[i] && i < 191; i++) b[i] = s[i];
    b[i] = 0;
}

// The draw mark: a phone issues hundreds of draws a frame, so this must not go through vsnprintf.
// Copies the literal and writes the count and base by hand.
inline void DrawStep(bool indexed, uint32_t count, int32_t base) {
    char* b = StepBuffer();
    char* p = b;
    char* const end = b + 190;
    const char* s = indexed ? "draw indexed " : "draw ";
    while (*s && p < end) *p++ = *s++;
    char tmp[12];
    int n = 0;
    uint32_t v = count;
    do { tmp[n++] = char('0' + v % 10); v /= 10; } while (v && n < 12);
    while (n && p < end) *p++ = tmp[--n];
    if (indexed) {
        s = " base ";
        while (*s && p < end) *p++ = *s++;
        uint32_t u = base < 0 ? 0u : uint32_t(base);
        n = 0;
        do { tmp[n++] = char('0' + u % 10); u /= 10; } while (u && n < 12);
        while (n && p < end) *p++ = tmp[--n];
    }
    *p = 0;
}

// XBE_PERF set: perf log lines once a second and the read-backs named
inline bool Perf() {
    static const bool on = std::getenv("XBE_PERF") != nullptr;
    return on;
}

// XBE_CAPTURE_DIR: where F3 saves a frame, empty: F3 does not capture
inline const std::filesystem::path& CaptureDir() {
    static const std::filesystem::path dir = [] {
#ifdef _WIN32
        const wchar_t* v = _wgetenv(L"XBE_CAPTURE_DIR");
#else
        const char* v = std::getenv("XBE_CAPTURE_DIR");
#endif
        return v ? std::filesystem::path(v) : std::filesystem::path();
    }();
    return dir;
}

// XBE_CAPTURE_PROBE "x,y": a point of the presented picture as fractions of its width and height. An F3 capture reads
// that pixel back after every clear and draw into the frame and lists the ones that changed it or whose triangles
// reach it; false when unset or not two fractions
inline bool CaptureProbe(float& x, float& y) {
    static const std::array<float, 2> at = [] {
        std::array<float, 2> none{-1, -1};
        const char* v = std::getenv("XBE_CAPTURE_PROBE");
        if (!v) return none;
        char* end = nullptr;
        float px = std::strtof(v, &end);
        if (end == v || *end != ',') return none;
        const char* ys = end + 1;
        float py = std::strtof(ys, &end);
        if (end == ys || !(px >= 0 && px <= 1 && py >= 0 && py <= 1)) return none;
        return std::array<float, 2>{px, py};
    }();
    x = at[0];
    y = at[1];
    return x >= 0;
}

}  // namespace diag
