// the settings file beside the exe
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>    // std::lround, the effective scale the overlay reports
#include <cstdlib>  // std::getenv, used by the SIMSBO_HORPLUS gate
#include <cstring>  // std::strcmp, same
#include <fstream>
#include <sstream>

#include <toml++/toml.hpp>

#include "app/app.h"
#if !defined(_WIN32)
#include "app/platform.h"
#endif
#include "core/log.h"

namespace app {

namespace {

const char* kModes[] = {"fullscreen", "borderless", "windowed"};

// the aspects a setting can name; auto is first and takes the output's own
struct NamedAspect {
    const char* key;
    float aspect;
};
const NamedAspect kAspects[] = {{"auto", 0.0f},           {"4:3", 4.0f / 3.0f},   {"16:9", 16.0f / 9.0f},
                                {"16:10", 16.0f / 10.0f}, {"21:9", 21.0f / 9.0f}, {"32:9", 32.0f / 9.0f}};

const char* kHdrModes[] = {"off", "auto", "on"};  // HdrMode's order

std::atomic<float> g_game_dt{1.0f / 60.0f};
// real seconds between presents, published by D3DDevice_Swap before the guest consumes it
std::atomic<float> g_frame_elapsed{1.0f / 60.0f};
// dynamic resolution's current request, 0 for "follow render_percent"
std::atomic<uint32_t> g_dynamic_percent{0};

// the chosen entry's index, auto for a name this build does not know
uint32_t ChosenAspect() {
    const std::string& key = Get().aspect_ratio;
    for (uint32_t i = 1; i < std::size(kAspects); i++)
        if (key == kAspects[i].key) return i;
    return 0;
}

std::filesystem::path File() { return ExeDir() / kGame.settings; }

}  // namespace

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    try {
        t = toml::parse_file(File().string());
    } catch (...) {
        LOGI("settings: no settings.toml yet, using defaults (full-target clear %s, fast surface locks %s)",
             s.full_clear ? "on" : "off", s.fast_locks ? "on" : "off");
        return;
    }
    const int64_t version = t["version"].value_or(0);
#if defined(__ANDROID__)
    // The activity owns the one surface. A saved display mode or window size is not something
    // this build can apply, and carrying it would make Output() and the panel describe a window
    // that does not exist. Start from the fixed fullscreen shape every time.
    s.display_mode = DisplayMode::Borderless;
    s.width = s.height = 0;
#else
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
#endif
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.render_height = t["render_height"].value_or(s.render_height);
    s.resolution_custom = t["resolution_custom"].value_or(s.resolution_custom);
    if (version < 2) {
        // perf10: a file from before the resolution picker only holds a percentage. 100% was
        // the old default, not a choice, so let the new phone default (720p) apply once; any
        // other percentage was picked, so keep it as Custom.
        s.resolution_custom = s.render_percent != 100;
#if defined(__ANDROID__)
        s.render_height = s.resolution_custom ? 0 : 720;
#else
        s.render_height = 0;
#endif
    }
    s.dynamic_resolution = t["dynamic_resolution"].value_or(s.dynamic_resolution);
    if (!s.dynamic_resolution) g_dynamic_percent.store(0, std::memory_order_relaxed);
    s.vsync = t["vsync"].value_or(s.vsync);
#if defined(__ANDROID__)
    // Files written before perf4 carry vsync=true, which kept the swapchain in FIFO. That value
    // was the old default, not a choice: let the new default apply once.
    if (version < 1) s.vsync = false;
#endif
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.shadows = t["shadows"].value_or(s.shadows);
    s.texture_quality = std::min<uint32_t>(2, t["texture_quality"].value_or(s.texture_quality));
    s.aa = std::min<uint32_t>(1, t["anti_aliasing"].value_or(s.aa));
    s.effect_resolution = std::min<uint32_t>(1, t["effect_resolution"].value_or(s.effect_resolution));
    std::string aspect = t["aspect_ratio"].value_or(s.aspect_ratio);
    for (const NamedAspect& a : kAspects)
        if (aspect == a.key) s.aspect_ratio = aspect;
    s.ultrawide = t["ultrawide"].value_or(s.ultrawide);
    s.force_bc_off = t["force_bc_off"].value_or(s.force_bc_off);
    s.full_clear = t["full_clear"].value_or(s.full_clear);
    s.fast_locks = t["fast_locks"].value_or(s.fast_locks);
#if defined(__ANDROID__)
    // v1.5.1: full_clear was on by default in v1.5.0 while the black conversation backdrop
    // was being bisected. Three A/B runs showed it made no difference, so turn it back off
    // once for a file written by an older build; a deliberate On stays.
    if (version < 6) s.full_clear = false;
#endif
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    // a file from before HDR has none of these: off, and the rest as they default
    std::string hdr = t["hdr"].value_or(s.hdr);
    for (const char* m : kHdrModes)
        if (hdr == m) s.hdr = hdr;
    s.hdr_paper_white = t["hdr_paper_white"].value_or(s.hdr_paper_white);
    s.hdr_peak = t["hdr_peak"].value_or(s.hdr_peak);
    s.show_perf = t["show_perf"].value_or(s.show_perf);
    s.perf_style = std::min<uint32_t>(1, t["perf_style"].value_or(s.perf_style));
    s.perf_scale = std::clamp(float(t["perf_scale"].value_or(int64_t(std::lround(s.perf_scale)))), 50.0f, 200.0f);
#if defined(__ANDROID__)
    // v1.2: the first public build could be left on the Quality profile (Native + 8x aniso +
    // dynamic resolution), which is too heavy for the phones this port targets. Start that
    // exact profile from the safe 720p one once; a deliberate 1080p/Custom choice is kept.
    if (version < 5 && !s.resolution_custom && s.render_height == 0 && s.aniso >= 8) {
        s.render_height = 720;
        s.aniso = 0;
        s.dynamic_resolution = false;
        g_dynamic_percent.store(0, std::memory_order_relaxed);
    }
#endif
    s.cheat_mask = uint64_t(t["cheat_mask"].value_or(int64_t(s.cheat_mask)));
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
    // The two switches a defect report asks about; naming them once at startup means the log
    // alone says whether a run had the whole-target clear and the fast surface locks on.
    // A target whose guest bytes the title draws (a scaled or sampled offscreen target) always
    // blocks, whatever the setting says; the frame buffer keeps the fast path.
    LOGI("settings: full-target clear %s, fast surface locks %s (the frame buffer keeps the fast path, scaled or sampled offscreen targets always block, settings.toml version %lld)",
         s.full_clear ? "on" : "off", s.fast_locks ? "on" : "off", (long long)version);
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"version", int64_t(6)},
                  {"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"render_height", int64_t(s.render_height)},
                  {"resolution_custom", s.resolution_custom},
                  {"dynamic_resolution", s.dynamic_resolution},
                  {"vsync", s.vsync},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"shadows", s.shadows},
                  {"texture_quality", int64_t(s.texture_quality)},
                  {"anti_aliasing", int64_t(s.aa)},
                  {"effect_resolution", int64_t(s.effect_resolution)},
                  {"aspect_ratio", s.aspect_ratio},
                  {"ultrawide", s.ultrawide},
                  {"force_bc_off", s.force_bc_off},
                  {"full_clear", s.full_clear},
                  {"fast_locks", s.fast_locks},
                  {"join_ip", s.join_ip},
                  {"hdr", s.hdr},
                  {"hdr_paper_white", int64_t(s.hdr_paper_white)},
                  {"hdr_peak", int64_t(s.hdr_peak)},
                  {"show_perf", s.show_perf},
                  {"perf_style", int64_t(s.perf_style)},
                  {"perf_scale", int64_t(std::lround(s.perf_scale))},
                  {"cheat_mask", int64_t(s.cheat_mask)}};
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, *o.flag);
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

}  // namespace

void Save() {
    std::ofstream f(File());
    f << Table() << "\n";
}

void SetFrameElapsed(float seconds) { g_frame_elapsed.store(seconds, std::memory_order_relaxed); }

float FrameElapsed() { return g_frame_elapsed.load(std::memory_order_relaxed); }

void SetGameDt(float seconds) { g_game_dt.store(seconds, std::memory_order_relaxed); }

float GameDt() { return g_game_dt.load(std::memory_order_relaxed); }

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

Mode Desktop() {
#if defined(_WIN32)
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm))
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {uint32_t(GetSystemMetrics(SM_CXSCREEN)), uint32_t(GetSystemMetrics(SM_CYSCREEN))};
#else
    // The same answer through SDL3: the bounds of the display the window is on, the
    // primary display before the window exists. platform::DesktopSize() (the same calls
    // over the current display mode) is the fallback when SDL has no display to name yet,
    // e.g. LogSystem asking before SDL_Init; it falls back to 1280x720 itself.
    SDL_Window* window = platform::SdlWindow();
    SDL_DisplayID display = window ? SDL_GetDisplayForWindow(window) : SDL_GetPrimaryDisplay();
    SDL_Rect bounds{};
    if (display && SDL_GetDisplayBounds(display, &bounds) && bounds.w > 0 && bounds.h > 0)
        return {uint32_t(bounds.w), uint32_t(bounds.h)};
    platform::Size desk = platform::DesktopSize();
    return {desk.width, desk.height};
#endif
}

Mode Output() {
#if defined(__ANDROID__)
    // The surface is the output. ClientSize() is the drawable the renderer actually presents
    // to, so the settings panel and the render scale follow rotation and the real screen.
    platform::Size drawable = platform::ClientSize();
    if (drawable.width && drawable.height) return {drawable.width, drawable.height};
    return Desktop();
#else
    const Settings& s = Get();
    if (s.width && s.height) return {s.width, s.height};
    return Desktop();
#endif
}

namespace {

// the frame's shape: what the console is told, how much wider than 16:9 it is drawn, what it is shown at
struct Shape {
    bool wide;
    float widen;
    float target;
};

// asked per frame, per viewport change and per fold push: the desktop mode lookup only runs when an input changes
//
// The key carries the window's real drawable as well as the settings mode. Keyed on the
// settings alone, a live apply from the F1 panel or a dragged window changed the drawable
// without changing the key, so the shape - and with it the present aspect and the widening -
// stayed at its startup value until the game was restarted.
Shape Shaped() {
    static std::atomic<uint64_t> mode_key{~0ull};
    static std::atomic<uint64_t> draw_key{~0ull};
    static std::atomic<uint32_t> pick_key{~0u};
    static std::atomic<bool> wide{true};
    static std::atomic<float> widen{1.0f};
    static std::atomic<float> target{16.0f / 9.0f};
    const Settings& s = Get();
    uint64_t mode = uint64_t(s.width) << 32 | s.height;
#if defined(_WIN32)
    // Windows has no platform::ClientSize(); its shape follows the settings mode as before.
    uint64_t draw = mode;
#else
    platform::Size drawable = platform::ClientSize();
    uint64_t draw = uint64_t(drawable.width) << 32 | drawable.height;
#endif
    uint32_t pick = ChosenAspect() << 1 | uint32_t(s.ultrawide);
    bool changed = mode_key.exchange(mode) != mode;
    changed |= draw_key.exchange(draw) != draw;
    changed |= pick_key.exchange(pick) != pick;
    if (changed) {
        Mode m = Output();
        bool w = m.width * 2 >= m.height * 3;  // 3:2 or wider
        uint32_t chosen = pick >> 1;
        float aspect = chosen ? kAspects[chosen].aspect
                              : (m.height ? float(m.width) / float(m.height) : 16.0f / 9.0f);
        // a 16:9 output divides out to exactly 1: every number downstream stays what it was
        float f = w && s.ultrawide ? std::clamp(aspect / (16.0f / 9.0f), 1.0f, 4.0f) : 1.0f;
        wide = w;
        widen = f;
        target = w ? f * (16.0f / 9.0f) : 4.0f / 3.0f;
    }
    return {wide, widen, target};
}

}  // namespace

bool Widescreen() { return Shaped().wide; }

float AspectWiden() { return Shaped().widen; }

float TargetAspect() { return Shaped().target; }

float HostAspect() {
    // Host Hor+ widening (the Vulkan frame target, the XDK centre shift and the
    // guest projection override) engages only past 16:9: at 16:9 the title is
    // already projecting its own anamorphic widescreen into the same buffer, so
    // presenting that buffer at 16:9 is the faithful picture and widening the
    // target would only re-derive it. Wider aspects have no title mode, so the
    // host widens for real: target, projection and present all at this aspect.
    //
    // OFF unless SIMSBO_HORPLUS is set. The widening is written but has never
    // been proven in a loaded lot, and a partial one has twice shipped a broken
    // picture (the HUD off-centre, the world squeezed back into a 4:3 box). It
    // stays opt-in until a household screenshot shows: no bars, the HUD the same
    // size as with it off, and more world at the sides at an unchanged height.
    // Without it a wider-than-16:9 display gets the title's own 16:9 picture
    // pillarboxed, which is correct, just not yet generous.
    static const bool enabled = [] {
        const char* v = std::getenv("SIMSBO_HORPLUS");
        return v && v[0] && std::strcmp(v, "0") != 0;
    }();
    if (!enabled || !Get().ultrawide) return 0.0f;
    float target = TargetAspect();
    return target > 16.0f / 9.0f + 1e-4f ? target : 0.0f;
}

// The frame target's height before dynamic resolution: the fixed height (clamped to the
// output), the custom percentage, or the output itself for Native.
static float BaseRenderHeight() {
    const Settings& s = Get();
    const Mode out = Output();
    if (s.resolution_custom) return out.height * (s.render_percent / 100.0f);
    if (s.render_height) return out.height ? float(std::min(s.render_height, out.height)) : float(s.render_height);
    return float(out.height);
}

float RenderScale(uint32_t guest_height) {
    float h = BaseRenderHeight();
    if (Get().dynamic_resolution) {
        const uint32_t d = g_dynamic_percent.load(std::memory_order_relaxed);
        if (d) h *= d / 100.0f;
    }
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

RenderScales RenderScaleXY(uint32_t guest_width, uint32_t guest_height) {
    const Settings& s = Get();
    float sy = guest_height ? std::max(BaseRenderHeight() / guest_height, 0.1f) : 1.0f;
    float sx = sy;
    // Native is the display's own pixel grid: the guest's 640 columns across the whole output
    // width, not a 4:3 target stretched across it. That is what separates Native from the
    // fixed 1080p entry, and why Native is the sharp one.
    if (!s.resolution_custom && s.render_height == 0 && guest_width) {
        const Mode out = Output();
        if (out.width) sx = std::max(float(out.width) / float(guest_width), sy);
    }
    // Dynamic resolution scales both axes by the same amount, so a Native frame stays the
    // output's shape and only gets smaller; scaling y alone would make it anamorphic.
    if (s.dynamic_resolution) {
        const uint32_t d = g_dynamic_percent.load(std::memory_order_relaxed);
        if (d) { const float k = d / 100.0f; sx *= k; sy *= k; }
    }
    return {sx, sy};
}

void SetDynamicRenderPercent(uint32_t percent) { g_dynamic_percent.store(percent, std::memory_order_relaxed); }

uint32_t DynamicRenderPercent() { return g_dynamic_percent.load(std::memory_order_relaxed); }

uint32_t EffectiveRenderPercent() {
    const Mode out = Output();
    float h = BaseRenderHeight();
    if (Get().dynamic_resolution) {
        const uint32_t d = g_dynamic_percent.load(std::memory_order_relaxed);
        if (d) h *= d / 100.0f;
    }
    return out.height ? uint32_t(std::lround(100.0f * h / out.height)) : Get().render_percent;
}

HdrMode HdrWanted() {
    const std::string& m = Get().hdr;
    for (uint32_t i = 1; i < std::size(kHdrModes); i++)
        if (m == kHdrModes[i]) return HdrMode(i);
    return HdrMode::Off;
}

// Windows shows SDR content in HDR at 80 to 480 nits; below 80 the game would be dimmer than scRGB's own white
uint32_t PaperWhiteNits() { return std::clamp(Get().hdr_paper_white, 80u, 480u); }

// 10000 nits is where PQ, the signal an HDR display is sent, ends
uint32_t PeakNits() {
    uint32_t p = Get().hdr_peak;
    return p ? std::clamp(p, 80u, 10000u) : 0;
}

namespace {

std::mutex g_hdr_lock;  // the renderer sets the status, the UI reads it
HdrStatus g_hdr{false, false, 0, "the display was not looked at yet"};

}  // namespace

HdrStatus Hdr() {
    std::lock_guard lock(g_hdr_lock);
    return g_hdr;
}

void SetHdr(const HdrStatus& s) {
    std::lock_guard lock(g_hdr_lock);
    g_hdr = s;
}

}  // namespace app
