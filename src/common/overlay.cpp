// the in-game overlay: F2 a performance panel, F1 a settings panel, both off until asked for.
// app::GameInfo::ui calls Draw on the render thread, inside the renderer's own ImGui frame and
// under app::UiLock, so nothing here may block, allocate per frame or trust that a context, a
// window size or a pad exists.
#include "common/overlay.h"

#include "common/cheats.h"
#include "common/input_kbm.h"
#include "common/input_touch.h"
#include "common/perf_stats.h"

#include "gpu/backend.h"  // gpu::g_capture: the settings panel's Capture frame button
#include "gpu/stats.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

#include <SDL3/SDL.h>
#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>  // SDL_GetAndroidJNIEnv / SDL_GetAndroidActivity
#include <jni.h>
#endif
#include <imgui.h>

#include "app/app.h"
#if !defined(_WIN32)
#include "app/platform.h"  // app::HostAspect
#endif
#include "core/input.h"  // GamepadConnected: the on-screen pad steps aside for a controller
#include "core/log.h"

namespace overlay {

namespace {

// the guest creates its device at 640x480 once and never resizes it (xdk/d3d8.cpp), so the host
// frame target is that, widened for ultrawide, times the render scale (gpu/d3d12.cpp
// CreateTargetResource); the inner rounding happens in guest pixels, before the scale
constexpr float kGuestW = 640.0f, kGuestH = 480.0f;

constexpr int kSamples = 120;  // frame times behind the graph, two seconds at 60 fps

// the frame time ring: written every frame whether or not the panel is up, so the graph is
// already full the moment F2 opens it
struct Ring {
    float ms[kSamples] = {};
    int next = 0;   // where the next sample goes, and the oldest one once the ring is full
    int count = 0;  // samples in the ring, up to kSamples
};
Ring g_ring;

bool g_perf_open = false, g_settings_open = false;
bool g_settings_focus = false;  // the settings window takes focus the frame it opens
bool g_close_settings = false;  // a row (the touch layout editor) asked to close the panel this frame
bool g_perf_init = false;       // g_perf_open starts from settings.show_perf on the first frame
float g_ui_scale = 0.0f;        // style and font scale in use, 0 before the first frame
// The attribution's face (v1.5.6). Loaded before the atlas is built (app::GameInfo::fonts), so it
// is one more glyph set in the same texture rather than a second draw backend.
std::vector<unsigned char> g_mark_data;
ImFont* g_mark_font = nullptr;
// v1.0.0: the settings panel's own faces. Rajdhani for the logo and headings, Inter for body
// copy. They are separate from g_mark_font: the watermark keeps Montserrat and is never restyled.
std::vector<unsigned char> g_head_data, g_body_data;
ImFont* g_head_font = nullptr;
ImFont* g_body_font = nullptr;

// The settings panel's palette, matched to BMX XXX's safety-orange theme. Scoped to the settings
// window only: BaseStyle() above still drives the perf overlay, watermark and touch pad.
struct PanelPalette {
    ImVec4 bg{0.043f, 0.051f, 0.071f, 1.00f};       // #0b0d12
    ImVec4 panel{0.071f, 0.086f, 0.114f, 1.00f};    // #12161d
    ImVec4 panel2{0.106f, 0.133f, 0.176f, 1.00f};   // #1b222d
    ImVec4 nav{0.059f, 0.075f, 0.102f, 1.00f};      // #0f131a
    ImVec4 line{1.00f, 1.00f, 1.00f, 0.07f};        // rgba(255,255,255,.07)
    ImVec4 text{0.933f, 0.953f, 0.980f, 1.00f};     // #eef3fa
    ImVec4 muted{0.498f, 0.545f, 0.620f, 1.00f};    // #7f8b9e
    ImVec4 faint{0.388f, 0.443f, 0.529f, 1.00f};    // #637187
    ImVec4 accent{1.000f, 0.420f, 0.102f, 1.00f};   // #ff6b1a
    ImVec4 accent_hot{1.000f, 0.541f, 0.239f, 1.00f};  // #ff8a3d
    ImVec4 accent_dim{1.000f, 0.420f, 0.102f, 0.07f};
    ImVec4 accent_line{1.000f, 0.420f, 0.102f, 0.13f};
    ImVec4 secondary{1.000f, 0.773f, 0.239f, 1.00f};   // #ffc53d
    ImVec4 field{0.110f, 0.145f, 0.196f, 1.00f};    // #1c2532
    ImVec4 field_line{0.208f, 0.255f, 0.329f, 1.00f};  // #354154
    ImVec4 button{0.141f, 0.173f, 0.224f, 1.00f};   // #242c39
    ImVec4 on_knob{0.102f, 0.071f, 0.043f, 1.00f};  // #1a120b
};
const PanelPalette& Panel() {
    static const PanelPalette p;
    return p;
}
// g_settings_open is the render thread's; this is the copy the window and guest threads read
std::atomic<bool> g_settings_up{false};
// the same for the performance panel, so the on-screen STATS button can show its state
std::atomic<bool> g_perf_up{false};
// set by ToggleSettings / TogglePerf from any thread; the render thread consumes them on its next frame
std::atomic<bool> g_toggle_request{false};
std::atomic<bool> g_toggle_perf_request{false};

// the settings panel edits a copy and only writes it back on Apply, so a half typed resolution
// never reaches the renderer
struct Draft {
    app::DisplayMode mode = app::DisplayMode::Borderless;
    uint32_t width = 0, height = 0;
    char aspect[12] = "auto";
    bool ultrawide = true;
    bool vsync = true;
    uint32_t render_height = 0;  // 0 = Native (the output height)
    bool resolution_custom = false;
    int render_percent = 100;    // Custom only: percentage of the output height
    bool dynamic_resolution = false;
    uint64_t cheat_mask = 0;
    uint32_t aniso = 0;
    bool shadows = true;
    int texture_quality = 0;  // 0 full, 1 half, 2 quarter
    int aa = 1;               // 0 off, 1 FXAA
    int effect_resolution = 0;  // 0 Auto (guest size), 1 Full (frame scale)
    bool force_bc_off = false;  // diagnostics: decode BC even where the GPU supports it
    bool full_clear = false;    // diagnostics: no-rect Clear clears the whole target
    bool fast_locks = true;     // deliver the previous finished copy instead of stalling
    int hdr = 0;            // index into kHdrKeys, app::HdrMode's order
    int paper_white = 200;  // nits
    int peak = 0;           // nits, 0 the display's own maximum
    bool show_perf = false;
    int perf_style = 1;     // 0 Simple (one row), 1 Advanced (the full panel)
    int perf_scale = 100;   // overlay text size, percent
};
Draft g_draft;
app::Mode g_desktop{0, 0};   // read when the panel opens: the mode lookup is a syscall
char g_status[80] = "";      // what the last Apply or Save did
float g_status_left = 0.0f;  // seconds it stays up

constexpr app::Mode kResolutions[] = {
    {1280, 720},  {1280, 800},  {1600, 900},  {1680, 1050}, {1920, 1080}, {1920, 1200},
    {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 1080}, {3840, 1600},
    {3840, 2160}, {5120, 1440},
};
constexpr uint32_t kAniso[] = {0, 2, 4, 8, 16};
const char* const kAnisoNames[] = {"As the game asks", "2x", "4x", "8x", "16x"};
const char* const kAspects[] = {"auto", "4:3", "16:9", "16:10", "21:9", "32:9"};
const char* const kModeNames[] = {"Fullscreen", "Borderless", "Windowed"};
// app::HdrMode's order: the setting's string, and what the panel calls it
const char* const kHdrKeys[] = {"off", "auto", "on"};
const char* const kHdrNames[] = {"Off", "Auto", "On"};
// the renderer takes 0 (the display's own figure) or 80 to 10000 nits; the slider offers the part
// of that a player can judge by eye, from below this machine's dimmest HDR panel (417 nits) up
constexpr int kPeakMin = 100, kPeakMax = 2000, kNitStep = 50;

// The fixed render heights the Resolution picker offers, shortest first. Native (the output
// itself) and Custom (a percentage) are separate entries, so the list stays a plain array.
constexpr uint32_t kRenderHeights[] = {360, 480, 540, 720, 900, 1080};

// ---- cheats ---------------------------------------------------------------------------------
// BMX XXX's own cheat object and pad recogniser are not mapped in this image. The old guest-byte
// table in this file belonged to another title, so it is gone rather than left to write plausible
// nonsense into this one. Speed switches are host-side: they scale the real frame step the hooks
// hand to the game (src/game/hooks.cpp). The unlock/game cheats are the title's own codes: they
// write exactly the guest fields its handler at 0x8E934 writes, reapplied on every clock tick.
// One bit per switch, persisted in Settings::cheat_mask; no guest code is patched.

// the dark style this overlay wears, built once at scale 1 and rescaled from it
const ImGuiStyle& BaseStyle() {
    static const ImGuiStyle base = [] {
        ImGuiStyle s;
        ImGui::StyleColorsDark(&s);
        const ImVec4 accent{0.29f, 0.56f, 0.78f, 1.00f};  // muted steel blue, not the ImGui blue
        const ImVec4 accent_hot{0.40f, 0.68f, 0.92f, 1.00f};
        ImVec4* c = s.Colors;
        c[ImGuiCol_Text] = {0.90f, 0.92f, 0.94f, 1.00f};
        c[ImGuiCol_TextDisabled] = {0.48f, 0.52f, 0.58f, 1.00f};
        c[ImGuiCol_WindowBg] = {0.06f, 0.07f, 0.09f, 0.96f};
        c[ImGuiCol_ChildBg] = {0.09f, 0.10f, 0.13f, 0.60f};
        c[ImGuiCol_PopupBg] = {0.08f, 0.09f, 0.11f, 0.98f};
        c[ImGuiCol_Border] = {1.00f, 1.00f, 1.00f, 0.08f};
        c[ImGuiCol_BorderShadow] = {0.00f, 0.00f, 0.00f, 0.00f};
        c[ImGuiCol_FrameBg] = {0.15f, 0.17f, 0.21f, 1.00f};
        c[ImGuiCol_FrameBgHovered] = {0.20f, 0.23f, 0.28f, 1.00f};
        c[ImGuiCol_FrameBgActive] = {0.24f, 0.28f, 0.34f, 1.00f};
        c[ImGuiCol_TitleBg] = {0.06f, 0.07f, 0.09f, 1.00f};
        c[ImGuiCol_TitleBgActive] = {0.10f, 0.12f, 0.15f, 1.00f};
        c[ImGuiCol_TitleBgCollapsed] = {0.06f, 0.07f, 0.09f, 0.80f};
        c[ImGuiCol_ScrollbarBg] = {0.00f, 0.00f, 0.00f, 0.00f};
        c[ImGuiCol_ScrollbarGrab] = {0.24f, 0.28f, 0.34f, 1.00f};
        c[ImGuiCol_ScrollbarGrabHovered] = {0.31f, 0.36f, 0.43f, 1.00f};
        c[ImGuiCol_ScrollbarGrabActive] = accent;
        c[ImGuiCol_CheckMark] = accent_hot;
        c[ImGuiCol_SliderGrab] = accent;
        c[ImGuiCol_SliderGrabActive] = accent_hot;
        c[ImGuiCol_Button] = {0.17f, 0.20f, 0.25f, 1.00f};
        c[ImGuiCol_ButtonHovered] = {0.24f, 0.33f, 0.43f, 1.00f};
        c[ImGuiCol_ButtonActive] = accent;
        c[ImGuiCol_Header] = {0.29f, 0.56f, 0.78f, 0.32f};
        c[ImGuiCol_HeaderHovered] = {0.29f, 0.56f, 0.78f, 0.55f};
        c[ImGuiCol_HeaderActive] = accent;
        c[ImGuiCol_Separator] = {1.00f, 1.00f, 1.00f, 0.10f};
        c[ImGuiCol_SeparatorHovered] = {0.29f, 0.56f, 0.78f, 0.55f};
        c[ImGuiCol_SeparatorActive] = accent;
        c[ImGuiCol_ResizeGrip] = {1.00f, 1.00f, 1.00f, 0.06f};
        c[ImGuiCol_ResizeGripHovered] = {0.29f, 0.56f, 0.78f, 0.55f};
        c[ImGuiCol_ResizeGripActive] = accent;
        c[ImGuiCol_PlotLines] = accent_hot;
        c[ImGuiCol_PlotLinesHovered] = accent_hot;
        c[ImGuiCol_TextSelectedBg] = {0.29f, 0.56f, 0.78f, 0.35f};
        c[ImGuiCol_NavHighlight] = accent;
        s.WindowPadding = {18.0f, 16.0f};
        s.FramePadding = {10.0f, 6.0f};
        s.ItemSpacing = {10.0f, 8.0f};
        s.ItemInnerSpacing = {8.0f, 6.0f};
        s.CellPadding = {8.0f, 5.0f};
        s.IndentSpacing = 18.0f;
        s.ScrollbarSize = 12.0f;
        s.GrabMinSize = 12.0f;
        s.WindowBorderSize = 1.0f;
        s.ChildBorderSize = 1.0f;
        s.PopupBorderSize = 1.0f;
        s.FrameBorderSize = 0.0f;
        s.WindowRounding = 9.0f;
        s.ChildRounding = 7.0f;
        s.FrameRounding = 5.0f;
        s.PopupRounding = 7.0f;
        s.ScrollbarRounding = 9.0f;
        s.GrabRounding = 5.0f;
        s.TabRounding = 6.0f;
        s.WindowTitleAlign = {0.5f, 0.5f};
        s.SeparatorTextBorderSize = 1.0f;
        s.SeparatorTextPadding = {0.0f, 10.0f};
        s.SeparatorTextAlign = {0.0f, 0.5f};
        s.AntiAliasedLines = true;
        s.AntiAliasedFill = true;
        return s;
    }();
    return base;
}

// Readable on a 3840x2160 window instead of microscopic, and finger sized on a phone. The output
// height alone made a 2400x1080 phone use scale 1.0 (13 px text), so also honour the display's own
// density: on Android that is the phone's dp-to-pixel ratio, on a desktop the DPI scale.
void ScaleStyle(ImGuiIO& io) {
    float want = std::clamp(std::round(io.DisplaySize.y / 1080.0f * 4.0f) / 4.0f, 1.0f, 4.0f);
#if !defined(_WIN32)
    want = std::max(want, app::platform::DisplayScale());
#endif
    want = std::clamp(want, 1.0f, 4.0f);
    if (std::fabs(want - g_ui_scale) < 1e-3f) return;
    g_ui_scale = want;
    ImGui::GetStyle() = BaseStyle();
    ImGui::GetStyle().ScaleAllSizes(want);
#if defined(__ANDROID__)
    // ImGui's metrics are desktop sized: at a 3x phone density a frame is still only ~19 dp tall,
    // which a finger misses. Every row, tab and button gets a ~48 dp target instead.
    ImGuiStyle& st = ImGui::GetStyle();
    st.FramePadding.y = std::max(st.FramePadding.y, 16.0f * want);
    st.ItemSpacing.y = std::max(st.ItemSpacing.y, 12.0f * want);
    st.WindowPadding = {std::max(st.WindowPadding.x, 14.0f * want), std::max(st.WindowPadding.y, 14.0f * want)};
    st.ScrollbarSize = std::max(st.ScrollbarSize, 30.0f * want);
    st.GrabMinSize = std::max(st.GrabMinSize, 30.0f * want);
#endif
    io.FontGlobalScale = want;  // ImGui picks the font size up at the next NewFrame
}

void Sample(float dt) {
    // a stall between presents (a load, an alt-tab) would otherwise flatten the graph for seconds
    g_ring.ms[g_ring.next] = std::clamp(dt * 1000.0f, 0.0f, 200.0f);
    g_ring.next = (g_ring.next + 1) % kSamples;
    if (g_ring.count < kSamples) g_ring.count++;
}

// the name of an aspect when it is one of the usual ones, else null
const char* AspectName(float a) {
    struct Named {
        float ratio;
        const char* name;
    };
    static constexpr Named kNamed[] = {
        {4.0f / 3.0f, "4:3"},    {16.0f / 10.0f, "16:10"}, {16.0f / 9.0f, "16:9"},
        {64.0f / 27.0f, "21:9"}, {32.0f / 9.0f, "32:9"},
    };
    for (const Named& n : kNamed)
        if (std::fabs(a - n.ratio) < 0.02f) return n.name;
    return nullptr;
}

// Hor+ widening is a backend property, not a settings property. The Windows D3D12 backend widens
// its frame target by app::AspectWiden(); the Vulkan backend widens it to app::HostAspect() at
// the same height (0 = unwidened). The panel reports the widening the active backend builds.
float BackendWiden() {
#if defined(_WIN32)
    return app::AspectWiden();
#else
    float aspect = app::HostAspect();
    return aspect > 0.0f ? aspect * (kGuestH / kGuestW) : 1.0f;
#endif
}

// the host frame target for a render scale, exactly as the active backend builds it
void FrameTarget(float sx, float sy, float widen, uint32_t& w, uint32_t& h) {
    long guest_w = std::lround(kGuestW * widen);
    w = uint32_t(std::max<long>(std::lround(guest_w * sx), 1));
    h = uint32_t(std::max<long>(std::lround(kGuestH * sy), 1));
}

// Native is the output's own pixel grid per axis (app::RenderScaleXY): the guest's 640 columns
// spread across the whole output width, not a 4:3 target stretched over it. Every fixed height
// and Custom keep the same scale on both axes. The Windows D3D12 backend has one scale, so it
// stays uniform there.
void NativeScales(const app::Mode& out, float& sx, float& sy) {
    sy = std::max(float(out.height) / kGuestH, 0.1f);
#if defined(_WIN32)
    sx = sy;
#else
    sx = std::max(float(out.width) / kGuestW, sy);
#endif
}

// The overlay's own text scale. The settings panel follows the phone's density so a finger can
// hit its rows; the performance row only has to be read, and at 3x density that made it three
// times taller than it needed to be. The compact default lands around 17 px on a 1080-high
// screen and the setting scales it from there. A desktop keeps its old 1:1 size.
float PerfFontScale() {
    const float percent = std::clamp(app::Get().perf_scale, 50.0f, 200.0f) / 100.0f;
#if defined(__ANDROID__)
    return 0.45f * percent;
#else
    return percent;
#endif
}

void DrawPerf(double fps) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float fs = PerfFontScale();
    // Top left, flush with the top edge. The on-screen HOME and STATS circles are centred at
    // 0.095 of the height, so this panel sits above them instead of pushing itself down.
    const float top = st.WindowPadding.y * fs;
    ImGui::SetNextWindowPos({st.WindowPadding.x * fs, top}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({280.0f * g_ui_scale * fs, 0.0f}, ImGuiCond_Always);  // height auto fits
    ImGui::SetNextWindowBgAlpha(0.52f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {st.WindowPadding.x * fs, st.WindowPadding.y * fs});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {st.ItemSpacing.x * fs, st.ItemSpacing.y * fs});
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMouseInputs;
    if (!ImGui::Begin("##sims2_perf", nullptr, kFlags)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }
    ImGui::SetWindowFontScale(fs);

    float last = 0.0f, lo = 0.0f, hi = 0.0f, sum = 0.0f;
    if (g_ring.count > 0) {
        // the ring fills from 0, so entries below count are always the real samples
        lo = hi = g_ring.ms[0];
        for (int i = 0; i < g_ring.count; i++) {
            float v = g_ring.ms[i];
            lo = std::min(lo, v);
            hi = std::max(hi, v);
            sum += v;
        }
        last = g_ring.ms[(g_ring.next + kSamples - 1) % kSamples];
    }

    ImGui::PushStyleColor(ImGuiCol_Text, st.Colors[ImGuiCol_PlotLines]);
    ImGui::Text("%.1f fps", fps);
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, st.ItemSpacing.x * 2.0f);
    ImGui::Text("%.2f ms", last);
    ImGui::SameLine(0.0f, st.ItemSpacing.x * 2.0f);
    ImGui::TextDisabled("avg %.1f  max %.1f", g_ring.count ? sum / float(g_ring.count) : 0.0f, hi);

    char graph[48];
    std::snprintf(graph, sizeof graph, "%.1f - %.1f ms, avg %.1f", lo, hi,
                  g_ring.count ? sum / float(g_ring.count) : 0.0f);
    // values_offset is the oldest sample: the write cursor once the ring has wrapped
    ImGui::PlotLines("##frametime", g_ring.ms, g_ring.count, g_ring.count == kSamples ? g_ring.next : 0, graph,
                     0.0f, hi * 1.25f + 1.0f, {ImGui::GetContentRegionAvail().x, 38.0f * g_ui_scale * fs});

    const perfstats::Snapshot& ps = perfstats::Get();
    const gpu::RenderStats& rs = gpu::g_stats;

    const float col = ImGui::CalcTextSize("render ").x;
    char value[128];
    auto row = [col, &value](const char* label) {
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine(col);
        ImGui::TextUnformatted(value);
    };

    if (ps.valid) {
        if (ps.thread_count >= 2)
            std::snprintf(value, sizeof value, "%.0f%%  %s %.0f%%  %s %.0f%%", ps.cpu_percent,
                          ps.top[0].name, ps.top[0].cpu, ps.top[1].name, ps.top[1].cpu);
        else if (ps.thread_count == 1)
            std::snprintf(value, sizeof value, "%.0f%%  %s %.0f%%", ps.cpu_percent, ps.top[0].name, ps.top[0].cpu);
        else
            std::snprintf(value, sizeof value, "%.0f%%", ps.cpu_percent);
    } else {
        std::snprintf(value, sizeof value, "--");
    }
    row("cpu");

    const uint32_t gpu_us = rs.gpu_us.load(std::memory_order_relaxed);
    if (gpu_us)
        std::snprintf(value, sizeof value, "%.1f ms%s", double(gpu_us) / 1000.0,
                      ps.gpu_percent >= 0.0f ? "" : "  (timestamp)");
    else if (ps.gpu_percent >= 0.0f)
        std::snprintf(value, sizeof value, "busy %.0f%%", ps.gpu_percent);
    else
        std::snprintf(value, sizeof value, "--");
    if (gpu_us && ps.gpu_percent >= 0.0f) {
        char busy[32];
        std::snprintf(busy, sizeof busy, "  busy %.0f%%", ps.gpu_percent);
        std::strncat(value, busy, sizeof value - std::strlen(value) - 1);
    }
    row("gpu");

    if (ps.rss_kb || ps.avail_kb)
        std::snprintf(value, sizeof value, "%.2f GB used  %.1f GB free", double(ps.rss_kb) / 1048576.0,
                      double(ps.avail_kb) / 1048576.0);
    else
        std::snprintf(value, sizeof value, "--");
    row("ram");

    uint32_t rw = rs.target_w.load(std::memory_order_relaxed);
    uint32_t rh = rs.target_h.load(std::memory_order_relaxed);
    if (!rw || !rh) {
        const app::RenderScales sc = app::RenderScaleXY(uint32_t(kGuestW), uint32_t(kGuestH));
        FrameTarget(sc.x, sc.y, BackendWiden(), rw, rh);
    }
    if (app::Get().dynamic_resolution && app::DynamicRenderPercent())
        std::snprintf(value, sizeof value, "%u x %u  drs %u%%  %u draws  %u passes", rw, rh,
                      app::DynamicRenderPercent(), rs.draws.load(std::memory_order_relaxed),
                      rs.passes.load(std::memory_order_relaxed));
    else
        std::snprintf(value, sizeof value, "%u x %u  %u draws  %u passes", rw, rh,
                      rs.draws.load(std::memory_order_relaxed), rs.passes.load(std::memory_order_relaxed));
    row("render");
    std::snprintf(value, sizeof value, "draw %.1f ms  present %.1f ms", double(rs.draw_us.load()) / 1000.0,
                  double(rs.present_us.load()) / 1000.0);
    row("frame");

    const float dt_ms = app::GameDt() * 1000.0f;
    const float speed = last > 0.0f ? dt_ms / last : 1.0f;
    std::snprintf(value, sizeof value, "dt %.1f ms  %.2fx  real-time", dt_ms, speed);
    row("game");

    ImGui::Spacing();
    ImGui::TextDisabled("STATS button toggles this, F1 settings");
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// The phone's default panel: one row, four columns, no graph. It answers the only questions a
// player asks while tuning (is it 60, is the CPU pegged, is the GPU the limit, how much RAM is
// left) without covering a third of the screen. CPU is the process total divided by the online
// cores, so it reads 0-100% instead of 0-800% on an eight-core phone.
void DrawPerfSimple(double fps) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float fs = PerfFontScale();
    // Flush with the top edge: the compact row sits above the on-screen HOME and STATS circles.
    const float top = st.WindowPadding.y * fs;
    ImGui::SetNextWindowPos({st.WindowPadding.x * fs, top}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.52f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {st.WindowPadding.x * fs, st.WindowPadding.y * fs});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {st.ItemSpacing.x * fs, st.ItemSpacing.y * fs});
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMouseInputs |
                                        ImGuiWindowFlags_AlwaysAutoResize;
    if (!ImGui::Begin("##sims2_perf_simple", nullptr, kFlags)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }
    ImGui::SetWindowFontScale(fs);

    const perfstats::Snapshot& ps = perfstats::Get();
    const gpu::RenderStats& rs = gpu::g_stats;

    char fpsbuf[16], cpu[24], gpubuf[24], ram[40];
    std::snprintf(fpsbuf, sizeof fpsbuf, "%.0f", fps);
    if (ps.valid) {
        const float cores = float(ps.core_count > 0 ? ps.core_count : 1);
        std::snprintf(cpu, sizeof cpu, "%.0f%%", std::clamp(ps.cpu_percent / cores, 0.0f, 100.0f));
    } else {
        std::snprintf(cpu, sizeof cpu, "--");
    }
    const uint32_t gpu_us = rs.gpu_us.load(std::memory_order_relaxed);
    if (gpu_us)
        std::snprintf(gpubuf, sizeof gpubuf, "%.1f ms", double(gpu_us) / 1000.0);
    else if (ps.gpu_percent >= 0.0f)
        std::snprintf(gpubuf, sizeof gpubuf, "%.0f%%", ps.gpu_percent);
    else
        std::snprintf(gpubuf, sizeof gpubuf, "--");
    if (ps.rss_kb && ps.total_kb)
        std::snprintf(ram, sizeof ram, "%.1f/%.1f GB", double(ps.rss_kb) / 1048576.0,
                      double(ps.total_kb) / 1048576.0);
    else if (ps.rss_kb)
        std::snprintf(ram, sizeof ram, "%.1f GB", double(ps.rss_kb) / 1048576.0);
    else
        std::snprintf(ram, sizeof ram, "--");

    // One line, four labelled values, a dim bar between them. The label is dim and the value is
    // bright so the eye lands on the number; the bars are text, not table borders, because a
    // table would add padding at every edge and double the panel's width on a phone.
    auto cell = [](const char* label, const char* value) {
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 0.4f);
        ImGui::TextUnformatted(value);
    };
    auto sep = [&st] {
        ImGui::SameLine(0.0f, st.ItemSpacing.x * 0.9f);
        ImGui::TextDisabled("|");
        ImGui::SameLine(0.0f, st.ItemSpacing.x * 0.9f);
    };
    cell("FPS", fpsbuf);
    sep();
    cell("CPU", cpu);
    sep();
    cell("GPU", gpubuf);
    sep();
    cell("RAM", ram);

    ImGui::End();
    ImGui::PopStyleVar(2);
}

void SyncDraft() {
    const app::Settings& s = app::Get();
#if defined(__ANDROID__)
    // One fixed fullscreen surface: the draft never carries a mode or size the activity cannot
    // apply, and the actual surface size is what the preview must describe.
    g_draft.mode = app::DisplayMode::Borderless;
    g_draft.width = g_draft.height = 0;
    g_desktop = app::Output();
#else
    g_draft.mode = s.display_mode;
    g_draft.width = s.width;
    g_draft.height = s.height;
    g_desktop = app::Desktop();
#endif
    std::snprintf(g_draft.aspect, sizeof g_draft.aspect, "%s", s.aspect_ratio.c_str());
    g_draft.ultrawide = s.ultrawide;
    g_draft.vsync = s.vsync;
    g_draft.render_height = s.render_height;
    g_draft.resolution_custom = s.resolution_custom;
    g_draft.render_percent = int(s.render_percent);
    g_draft.dynamic_resolution = s.dynamic_resolution;
    g_draft.cheat_mask = s.cheat_mask;
    g_draft.aniso = s.aniso;
    g_draft.shadows = s.shadows;
    g_draft.texture_quality = int(s.texture_quality);
    g_draft.aa = int(s.aa);
    g_draft.effect_resolution = int(s.effect_resolution);
    g_draft.force_bc_off = s.force_bc_off;
    g_draft.full_clear = s.full_clear;
    g_draft.fast_locks = s.fast_locks;
    g_draft.hdr = int(app::HdrWanted());
    g_draft.paper_white = int(app::PaperWhiteNits());
    g_draft.peak = int(app::PeakNits());
    g_draft.show_perf = s.show_perf;
    g_draft.perf_style = int(s.perf_style);
    g_draft.perf_scale = int(std::lround(s.perf_scale));
    g_status[0] = '\0';
    g_status_left = 0.0f;
}

void Status(const char* text) {
    std::snprintf(g_status, sizeof g_status, "%s", text);
    g_status_left = 4.0f;
}

void Apply() {
    app::Settings& s = app::Get();
    // the renderer re-reads the settings every present (ApplySettings) and remakes the swap chain
    // itself when the HDR mode or the display changes, so HDR must NOT come through here: an
    // ApplyDisplay recentres a windowed window and, fullscreen at a non-desktop resolution, resets
    // and re-sets the display mode (main.cpp:87-104). Only the window's own mode or size does.
#if !defined(__ANDROID__)
    bool relayout = s.display_mode != g_draft.mode || s.width != g_draft.width || s.height != g_draft.height;
    s.display_mode = g_draft.mode;
    s.width = g_draft.width;
    s.height = g_draft.height;
#endif
    // the guest threads read this setting too (app::Widescreen and friends): every choice is
    // short enough to live in the string's own storage, so writing it never moves a buffer
    s.aspect_ratio = g_draft.aspect;
    s.ultrawide = g_draft.ultrawide;
    s.vsync = g_draft.vsync;
    const uint32_t render_percent = uint32_t(std::clamp(g_draft.render_percent, 25, 200));
    const bool resolution_changed = s.render_height != g_draft.render_height ||
                                    s.resolution_custom != g_draft.resolution_custom ||
                                    s.render_percent != render_percent;
    s.render_height = g_draft.render_height;
    s.resolution_custom = g_draft.resolution_custom;
    s.render_percent = render_percent;
    s.dynamic_resolution = g_draft.dynamic_resolution;
    s.cheat_mask = g_draft.cheat_mask;  // the frame hook reads this every frame
    // Leaving dynamic resolution on the panel clears any scale it had already chosen, so the
    // slider is exact again the moment the option is switched off. A new base resolution also
    // starts at 100%: otherwise switching from Native to 1080p while DRS sat at 70% would build
    // a 1008x756 target instead of the 1080p the player just picked.
    if (!s.dynamic_resolution || resolution_changed) app::SetDynamicRenderPercent(0);
    s.aniso = g_draft.aniso;
    s.shadows = g_draft.shadows;
    s.texture_quality = uint32_t(std::clamp(g_draft.texture_quality, 0, 2));
    s.aa = uint32_t(std::clamp(g_draft.aa, 0, 1));
    s.effect_resolution = uint32_t(std::clamp(g_draft.effect_resolution, 0, 1));
    s.force_bc_off = g_draft.force_bc_off;
    s.full_clear = g_draft.full_clear;
    s.fast_locks = g_draft.fast_locks;
    // like the aspect, each choice fits the string's own storage
    s.hdr = kHdrKeys[g_draft.hdr];
    s.hdr_paper_white = uint32_t(g_draft.paper_white);
    s.hdr_peak = uint32_t(g_draft.peak);
    s.show_perf = g_draft.show_perf;
    s.perf_style = uint32_t(std::clamp(g_draft.perf_style, 0, 1));
    s.perf_scale = float(std::clamp(g_draft.perf_scale, 50, 200));
    g_perf_open = g_draft.show_perf;
#if !defined(__ANDROID__)
    if (relayout) app::ApplyDisplay();
#endif
}

#if defined(__ANDROID__)
// The settings panel runs on the render thread, which SDL has attached to the JVM. Hand the
// storage decision to the activity: it owns the UI and has to stop the process before the game's
// own files can be moved. Adding one row here leaves the watermark, perf panel, pad and Back order
// untouched.
void AskActivityForDataSettings() {
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID mid = cls ? env->GetMethodID(cls, "onDataSettingsRequested", "()V") : nullptr;
    if (mid) env->CallVoidMethod(activity, mid);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (cls) env->DeleteLocalRef(cls);
}
#endif

// ---- settings panel -------------------------------------------------------------------------
// A row is a label with an optional (?) marker and a control that fills the rest of the column.
// The marker is the panel's only explanation text: a mouse opens it on hover, and on a phone the
// tap leaves the pointer there so it stays until the next tap. Moving every Note() paragraph
// into a tooltip is what made the panel short enough to use on a landscape phone.
const char* const kAaNames[] = {"Off", "FXAA + sharpen"};
const char* const kEffectNames[] = {"Auto (guest size)", "Full (frame scale)"};
const char* const kPerfStyleNames[] = {"Simple (one row)", "Advanced (graph)"};

void Tooltip(const char* text) {
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void Row(const char* label, const char* help = nullptr) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (help) {
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) Tooltip(help);
    }
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

bool BeginRows(const char* id, float label_width) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit)) return false;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, label_width);
    ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

// v1.0.0: a pill switch, 39x21 in the mockup and scaled with the rest of the panel. Checkbox()
// cannot move its check mark to the other end of a rounded track, so this draws the switch itself
// and uses an invisible button for the hit area. Only called inside the settings window.
bool Toggle(const char* id, bool* value) {
    const PanelPalette& p = Panel();
    const float h = std::max(ImGui::GetFrameHeight(), 22.0f * std::max(g_ui_scale, 1.0f));
    const float w = h * 1.86f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool clicked = ImGui::IsItemClicked();
    if (clicked) *value = !*value;
    const bool hot = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 track = ImGui::ColorConvertFloat4ToU32(*value ? p.accent : p.field_line);
    if (hot) track = ImGui::ColorConvertFloat4ToU32(*value ? p.accent_hot : p.field_line);
    const ImU32 knob = ImGui::ColorConvertFloat4ToU32(*value ? p.on_knob : p.text);
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), track, h * 0.5f);
    const float kx = *value ? pos.x + w - h * 0.5f : pos.x + h * 0.5f;
    dl->AddCircleFilled(ImVec2(kx, pos.y + h * 0.5f), h * 0.32f, knob);
    return clicked;
}

// Vertical sync is a display setting on both platforms: a phone has the same present path, and
// FIFO versus MAILBOX changes latency and throughput just as it does on a desktop. The frame rate
// itself is fixed at app::kFixedFps. Kept in one place so the two branches cannot drift apart again.
void DrawVsync() {
    Row("Vertical sync", "On, the frame waits for the display's refresh. Off, a ready frame goes out at once: "
                         "lower latency, and on a phone usually the faster choice.");
    Toggle("##vsync", &g_draft.vsync);
}

void DrawDisplay() {
    char text[64];
#if defined(__ANDROID__)
    // A phone has one surface, owned by the activity: the game always fills it. Offering a
    // display mode or a window size here only produced settings that could not be honoured.
    const app::Mode out = app::Output();
    Row("Display", "Android always draws fullscreen at the surface size; the window follows the device and "
                   "its rotation, so there is no mode or resolution to pick.");
    std::snprintf(text, sizeof text, "Fullscreen, %u x %u", out.width, out.height);
    ImGui::TextUnformatted(text);

    Row("Aspect ratio", "Auto follows the shape of the output itself. A fixed shape letterboxes or pillarboxes "
                        "the picture to that shape.");
    if (ImGui::BeginCombo("##aspect", g_draft.aspect)) {
        for (const char* a : kAspects)
            if (ImGui::Selectable(a, std::strcmp(a, g_draft.aspect) == 0))
                std::snprintf(g_draft.aspect, sizeof g_draft.aspect, "%s", a);
        ImGui::EndCombo();
    }

    Row("Ultrawide", "Widens the view on a display wider than 16:9, and does nothing on one that is not.");
    Toggle("##ultrawide", &g_draft.ultrawide);

    DrawVsync();

    Row("Performance overlay", "The compact FPS / CPU / GPU panel. The STATS button and F2 toggle it too.");
    Toggle("##showperf", &g_draft.show_perf);

    Row("Overlay style", "Simple is one row: FPS, CPU, GPU and RAM. Advanced adds the frame-time graph, the "
                         "busiest threads and the render target size.");
    ImGui::Combo("##perfstyle", &g_draft.perf_style, kPerfStyleNames, int(std::size(kPerfStyleNames)));

    Row("Overlay size", "Scales the performance panel without touching the settings panel. The phone default "
                        "is already compact; raise it for a bigger screen, lower it to cover less of the game.");
    ImGui::SliderInt("##perfscale", &g_draft.perf_scale, 50, 200, "%d%%");

    Row("Capture frame", "Saves this frame's targets and the presented picture under captures/ beside the game "
                         "data, then the next run's log says where. Use it at the moment a visual defect is on "
                         "screen; it does not change the picture.");
    if (ImGui::Button("Capture frame")) {
        gpu::g_capture.store(true, std::memory_order_release);
        Status("Capture armed: saved on the next presented frame.");
    }

    Row("Touch layout", "Edit closes this panel and lets you drag any on-screen control to where your thumbs "
                        "rest; the editor's sliders also set the pad's size, one control's size and its "
                        "opacity. RESET in the editor restores the default. The layout is saved beside "
                        "settings.toml, so it survives an update.");
    if (ImGui::Button("Edit layout")) {
        touch::SetEditMode(true);
        g_close_settings = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset")) {
        touch::ResetLayout();
        Status("Touch layout reset to the default.");
    }
    if (touch::LayoutCustomized()) {
        ImGui::SameLine();
        ImGui::TextDisabled("Custom");
    }

    Row("Game data / storage", "Move the game between internal storage and an SD card. SD can be a little "
                               "slower; whatever you pick here can be undone from the same button.");
    if (ImGui::Button("Pindahkan data")) {
        AskActivityForDataSettings();
    }

    // v1.5.6: size and opacity live in the layout editor (sliders below DONE), next to the
    // controls they change, instead of taking three rows of this panel. A connected controller
    // hides the pad, so say so instead of offering a switch that would only fight the pad.
    if (input::GamepadConnected())
        ImGui::TextDisabled("A controller is connected: the on-screen pad is hidden. HOME stays.");
#else
    Row("Display mode", "Windowed sizes the window and fullscreen switches the display mode; borderless always "
                        "fills the monitor and takes the render size alone.");
    int mode = int(g_draft.mode);
    if (ImGui::Combo("##mode", &mode, kModeNames, int(std::size(kModeNames)))) g_draft.mode = app::DisplayMode(mode);

    Row("Resolution", "Windowed sizes the window and fullscreen switches the display mode; borderless always "
                      "fills the monitor and takes this as the render size alone.");
    if (g_draft.width && g_draft.height) std::snprintf(text, sizeof text, "%u x %u", g_draft.width, g_draft.height);
    else std::snprintf(text, sizeof text, "Desktop (%u x %u)", g_desktop.width, g_desktop.height);
    if (ImGui::BeginCombo("##resolution", text)) {
        std::snprintf(text, sizeof text, "Desktop (%u x %u)", g_desktop.width, g_desktop.height);
        if (ImGui::Selectable(text, !g_draft.width || !g_draft.height)) g_draft.width = g_draft.height = 0;
        for (const app::Mode& m : kResolutions) {
            std::snprintf(text, sizeof text, "%u x %u", m.width, m.height);
            if (ImGui::Selectable(text, g_draft.width == m.width && g_draft.height == m.height)) {
                g_draft.width = m.width;
                g_draft.height = m.height;
            }
        }
        ImGui::EndCombo();
    }

    // explicit output size: any mode the list does not name, 3840 x 2160 included. 0 follows the
    // desktop; the draft only reaches the renderer on Apply, so a half typed value never resizes it
    Row("Width", "Output width in pixels, with the height below: 3840 x 2160 for 4K. 0 keeps the desktop size.");
    int width = int(g_draft.width);
    if (ImGui::InputInt("##width", &width, 0, 0, ImGuiInputTextFlags_CharsDecimal))
        g_draft.width = uint32_t(std::max(width, 0));
    Row("Height", "Output height in pixels. 0 keeps the desktop size.");
    int height = int(g_draft.height);
    if (ImGui::InputInt("##height", &height, 0, 0, ImGuiInputTextFlags_CharsDecimal))
        g_draft.height = uint32_t(std::max(height, 0));

    Row("Aspect ratio", "Auto follows the shape of the output itself. A fixed shape letterboxes or pillarboxes "
                        "the picture to that shape.");
    if (ImGui::BeginCombo("##aspect", g_draft.aspect)) {
        for (const char* a : kAspects)
            if (ImGui::Selectable(a, std::strcmp(a, g_draft.aspect) == 0))
                std::snprintf(g_draft.aspect, sizeof g_draft.aspect, "%s", a);
        ImGui::EndCombo();
    }

    Row("Ultrawide", "Widens the view on a display wider than 16:9, and does nothing on one that is not.");
    Toggle("##ultrawide", &g_draft.ultrawide);

    DrawVsync();

    Row("HDR", "Auto uses HDR when the display the window is on has HDR turned on in Windows; On asks for it "
               "whatever the display reports; Off keeps the picture exactly as it always was.");
    ImGui::Combo("##hdr", &g_draft.hdr, kHdrNames, int(std::size(kHdrNames)));
    // what the swap chain made of the setting, not the draft: it changes on Apply, or when the
    // window moves to another display
    const app::HdrStatus hdr = app::Hdr();
    char status[160];
    // `why` is set whenever it has something to say, including while HDR is active: "on" forced
    // onto a display Windows runs in SDR is active but not really HDR, and the player needs to be
    // told that rather than left reading a peak number that means nothing
    if (hdr.active && hdr.why && *hdr.why)
        std::snprintf(status, sizeof status, "HDR is on: %s.", hdr.why);
    else if (hdr.active && hdr.display_max_nits)
        std::snprintf(status, sizeof status, "HDR is on: this display peaks at %u nits.", hdr.display_max_nits);
    else if (hdr.active)
        std::snprintf(status, sizeof status, "HDR is on: this display does not report its peak.");
    else if (hdr.why && *hdr.why)
        std::snprintf(status, sizeof status, "HDR is off: %s.", hdr.why);
    else
        std::snprintf(status, sizeof status, "HDR is off.");
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(status);
    ImGui::PopTextWrapPos();

    // the two brightness numbers only mean anything to an HDR swap chain
    ImGui::BeginDisabled(!hdr.active);
    Row("Paper white", "How bright the game's white is drawn. Raise it if the picture looks dim next to the desktop.");
    if (ImGui::SliderInt("##paperwhite", &g_draft.paper_white, 80, 480, "%d nits", ImGuiSliderFlags_AlwaysClamp))
        g_draft.paper_white = (g_draft.paper_white + 5) / 10 * 10;

    Row("Peak brightness", "The brightest the picture may get. Leave it at the display's maximum unless highlights "
                           "look clipped or harsh on this screen.");
    if (g_draft.peak) std::snprintf(text, sizeof text, "%%d nits");
    else if (hdr.display_max_nits) std::snprintf(text, sizeof text, "Display maximum (%u nits)", hdr.display_max_nits);
    else std::snprintf(text, sizeof text, "Display maximum");
    if (ImGui::SliderInt("##peak", &g_draft.peak, 0, kPeakMax, text, ImGuiSliderFlags_AlwaysClamp)) {
        if (g_draft.peak < kPeakMin) g_draft.peak = g_draft.peak < kPeakMin / 2 ? 0 : kPeakMin;
        else g_draft.peak = (g_draft.peak + kNitStep / 2) / kNitStep * kNitStep;
    }
    ImGui::EndDisabled();
#endif
}

void DrawGraphics() {
    // the output the panel is previewing: on Android the real surface, on desktop the draft's
    // window size (or the desktop mode when it follows the desktop)
#if defined(__ANDROID__)
    const app::Mode out = app::Output();  // includes a rotation since the panel opened
#else
    const app::Mode out =
        g_draft.width && g_draft.height ? app::Mode{g_draft.width, g_draft.height} : g_desktop;
#endif
    // The presets are only a shorthand for the controls below: picking one writes the same draft
    // fields a finger would. "Custom" is not a choice, it is what the fields say when they match
    // none of them, so editing any control leaves the preset on its own. Recommended is the safe
    // phone profile (720p, full textures, no dynamic resolution); Quality is Native plus FXAA
    // and dynamic resolution: the sharp picture, with a floor for a scene it cannot hold at 1:1.
    struct Preset {
        const char* name;
        uint32_t height;  // 0 = Native
        int texture;
        bool shadows;
        uint32_t aniso;
        int aa;
        bool drs;
    };
    static const Preset kPresets[] = {
        {"Recommended", 720, 0, true, 0, 1, false},
        {"Performance", 480, 2, false, 0, 0, false},
        {"Balanced", 720, 1, true, 4, 1, false},
        {"Quality", 0, 0, true, 4, 1, true},
    };
    static const char* const kPresetNames[] = {"Custom", "Recommended", "Performance", "Balanced", "Quality"};
    int preset = 0;
    for (int i = 0; i < int(std::size(kPresets)); i++)
        if (!g_draft.resolution_custom && g_draft.render_height == kPresets[i].height &&
            g_draft.texture_quality == kPresets[i].texture && g_draft.shadows == kPresets[i].shadows &&
            g_draft.aniso == kPresets[i].aniso && g_draft.aa == kPresets[i].aa &&
            g_draft.dynamic_resolution == kPresets[i].drs)
            preset = i + 1;
    Row("Preset", "Recommended is the safe phone profile: 720p, full textures, FXAA and no dynamic resolution. "
                  "Performance draws at 480p with quarter textures and no shadows; Balanced is 720p with half "
                  "textures; Quality is the console's full detail at Native, with FXAA and dynamic resolution. "
                  "Every preset is the same game, drawn more cheaply.");
    if (ImGui::Combo("##preset", &preset, kPresetNames, int(std::size(kPresetNames))) && preset > 0) {
        const Preset& p = kPresets[preset - 1];
        g_draft.render_height = p.height;
        g_draft.resolution_custom = false;
        g_draft.texture_quality = p.texture;
        g_draft.shadows = p.shadows;
        g_draft.aniso = p.aniso;
        g_draft.aa = p.aa;
        g_draft.dynamic_resolution = p.drs;
    }

    // Resolution: Native, the fixed heights, then Custom. Native's label carries the target it
    // really builds (the output's own grid), so the difference from the 1080p entry is visible
    // instead of both reading "1080". A height not in the list (a hand-edited file) gets its own
    // row instead of silently changing.
    char labels[10][28];
    const char* items[10];
    int count = 0;
    int native_i = count;
    {
        float nsx = 1.0f, nsy = 1.0f;
        NativeScales(out, nsx, nsy);
        uint32_t nw = 0, nh = 0;
        FrameTarget(nsx, nsy, BackendWiden(), nw, nh);
        std::snprintf(labels[count], sizeof labels[count], "Native (%u x %u)", nw, nh);
    }
    // `items[count++] = labels[count - 1]` read the RHS after the increment in C++17: item 0
    // pointed at labels[-1] and every later item at the previous label, so the visible "Native"
    // row really selected 360p. Assign the index first, then advance.
    items[count] = labels[count];
    ++count;
    int height_i[std::size(kRenderHeights)];
    for (size_t i = 0; i < std::size(kRenderHeights); i++) {
        height_i[i] = count;
        std::snprintf(labels[count], sizeof labels[count], "%up", kRenderHeights[i]);
        items[count] = labels[count];
        ++count;
    }
    const int custom_i = count;
    items[count++] = "Custom";
    int unknown_i = -1;
    if (!g_draft.resolution_custom && g_draft.render_height) {
        bool known = false;
        for (uint32_t h : kRenderHeights) known = known || h == g_draft.render_height;
        if (!known) {
            unknown_i = count;
            std::snprintf(labels[count], sizeof labels[count], "%up", g_draft.render_height);
            items[count] = labels[count];
            ++count;
        }
    }
    int current = custom_i;
    if (!g_draft.resolution_custom) {
        if (!g_draft.render_height) current = native_i;
        else
            for (size_t i = 0; i < std::size(kRenderHeights); i++)
                if (kRenderHeights[i] == g_draft.render_height) current = height_i[i];
        if (unknown_i >= 0 && current == custom_i) current = unknown_i;
    }
    Row("Resolution", "Native renders the output's own pixel grid: a 2400-wide phone draws 2400 columns, so the "
                      "picture is 1:1 instead of a 4:3 frame stretched across the screen. The numbered entries "
                      "render that height and upscale; they are cheaper, not sharper.");
    if (ImGui::BeginCombo("##resolution_render", items[current])) {
        for (int i = 0; i < count; i++) {
            if (!ImGui::Selectable(items[i], i == current)) continue;
            if (i == native_i) {
                g_draft.render_height = 0;
                g_draft.resolution_custom = false;
            } else if (i == custom_i) {
                g_draft.resolution_custom = true;
            } else if (i == unknown_i) {
                g_draft.resolution_custom = false;
            } else {
                for (size_t j = 0; j < std::size(kRenderHeights); j++)
                    if (i == height_i[j]) g_draft.render_height = kRenderHeights[j];
                g_draft.resolution_custom = false;
            }
        }
        ImGui::EndCombo();
    }
    if (g_draft.resolution_custom) {
        Row("Custom scale", "The frame target height as a percentage of the output height, from 25% to 200%.");
        ImGui::SliderInt("##renderscale", &g_draft.render_percent, 25, 200, "%d %% of the output height");
    }

    // the same arithmetic the renderer does: Native per axis, every other choice one scale
    float sx = 1.0f, sy = 1.0f;
    if (!g_draft.resolution_custom && g_draft.render_height == 0) {
        NativeScales(out, sx, sy);
    } else {
        const float base = g_draft.resolution_custom
                               ? out.height * (g_draft.render_percent / 100.0f)
                               : float(g_draft.render_height ? std::min(g_draft.render_height, out.height) : out.height);
        sy = std::max(base / kGuestH, 0.1f);
        sx = sy;
    }
    uint32_t rw = 0, rh = 0;
    FrameTarget(sx, sy, BackendWiden(), rw, rh);
    char text[160];
    if (g_draft.dynamic_resolution) {
        uint32_t lw = 0, lh = 0;
        FrameTarget(sx * 0.6f, sy * 0.6f, BackendWiden(), lw, lh);
        std::snprintf(text, sizeof text, "%u x %u frame target; dynamic resolution may drop to %u x %u.", rw, rh, lw, lh);
    } else {
        std::snprintf(text, sizeof text, "%u x %u frame target, from the guest's 640 x 480.", rw, rh);
    }
    Row("Frame target");
    ImGui::TextUnformatted(text);

    Row("Dynamic resolution", "Off: the resolution above is exact. On: the renderer may drop to 60% of it while "
                              "the GPU is the frame's limit, then climb back when there is room. The picture gets "
                              "softer, never blurrier than 60% of what you picked.");
    Toggle("##dynres", &g_draft.dynamic_resolution);

    Row("Anti-aliasing", "FXAA smooths the stair-stepped edges of the console's frame in the present pass, then a "
                         "light sharpen restores contrast. Active at 1:1 and above; below that the upscale already "
                         "smooths, so it stays off to keep the picture crisp.");
    ImGui::Combo("##aa", &g_draft.aa, kAaNames, int(std::size(kAaNames)));

    Row("Effect resolution", "Shadow maps and offscreen passes. Auto keeps the console's own size, which is the "
                             "large GPU saving at Native. Full scales them with the frame: sharper shadows, much "
                             "heavier.");
    ImGui::Combo("##effectres", &g_draft.effect_resolution, kEffectNames, int(std::size(kEffectNames)));

    Row("Texture quality", "Caps how far down the mip chain the GPU may sample. Lower keeps distant textures from "
                           "costing full resolution; geometry and the world itself do not change.");
    static const char* const kTexNames[] = {"Full", "Half", "Quarter"};
    ImGui::Combo("##texquality", &g_draft.texture_quality, kTexNames, int(std::size(kTexNames)));

    Row("Anisotropic filtering", "Forced only where the game already filters across mip levels.");
    int aniso = 0;
    for (int i = 0; i < int(std::size(kAniso)); i++)
        if (kAniso[i] == g_draft.aniso) aniso = i;
    if (ImGui::Combo("##aniso", &aniso, kAnisoNames, int(std::size(kAnisoNames)))) g_draft.aniso = kAniso[aniso];

    Row("Shadows", "Off removes the shadow map's darkening and skips its depth-only pass entirely; the scene keeps "
                   "its lighting. The largest single saving on a phone GPU.");
    Toggle("##shadows", &g_draft.shadows);

    // A/B switch for a visual defect report: a player can flip it, press Apply and say whether the
    // texture boxes changed, without a new build. It stays because the BC path depends on the GPU.
    Row("BC textures", "Checked decodes DXT1/3/5 textures to BGRA8 even when the GPU supports BC. "
                       "Unchecked uses the GPU's own BC path. Slower when checked; use it to compare a "
                       "texture-box defect against the decode path.");
    Toggle("##forcebcoff", &g_draft.force_bc_off);

    // A7: the driver-fault ladder is sticky by design (it is how a crash inside a Mali compiler
    // is remembered across a restart), so there has to be a way back once the driver is fixed or
    // the ladder stepped a key down for the wrong reason.
    Row("Clear graphics workarounds", "Forgets every effect the game built a safer way or skipped after a "
                                      "graphics driver fault, and rebuilds the shader pipeline cache. Use it after a "
                                      "driver update, or if an effect stays missing after the game warned about it.");
    if (ImGui::Button("Clear workarounds")) {
        gpu::ClearPsoWorkarounds();
        Status("Graphics workarounds cleared. Pipelines are rebuilt as they are needed.");
    }
}

void DrawCheats() {
    // DrawCheats is outside the two-column settings table, so it must not call Row(): that helper
    // starts with TableNextRow() and asserts when there is no table. Every row here is drawn inline.
    static const cheats::Code kSpeeds[] = {cheats::kNormal, cheats::kHalfSpeed, cheats::kDoubleSpeed,
                                           cheats::kFreeze};
    static const char* const kSpeedNames[] = {"Normal", "Slow (0.5x)", "Fast (2x)", "Freeze"};
    int speed = 0;
    for (int i = 0; i < int(std::size(kSpeeds)); i++)
        if (cheats::On(kSpeeds[i])) speed = i;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Game speed");
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
        Tooltip("Scales the time the game sees, not the frame rate: Slow and Fast run the same game at "
                "half or double speed, Freeze holds it almost still. The F2 panel's game row shows the "
                "real multiplier. This is a host cheat - no game memory is patched.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::Combo("##gamespeed", &speed, kSpeedNames, int(std::size(kSpeedNames)))) {
        cheats::Set(kSpeeds[speed]);
        g_draft.cheat_mask = app::Get().cheat_mask;
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Game cheats");
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
        Tooltip("These are the title's own cheats, not host tricks. They write exactly the fields the "
                "game writes when its cheat codes are entered, and are re-applied after a level restart. "
                "Save keeps them for the next launch.");

    bool unlock = cheats::UnlockAllOn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Unlock everything");
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    if (Toggle("##unlockall", &unlock)) {
        cheats::ToggleUnlockAll();
        g_draft.cheat_mask = app::Get().cheat_mask;
    }
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
        Tooltip("The in-game XXX RATED CHEAT: unlocks every rider, level and feature at once.");

    struct Named {
        cheats::GameCheat code;
        const char* label;
        const char* tip;
    };
    static const Named kGameCheats[] = {
        {cheats::kGhostControl, "Ghost control", "Ride through objects."},
        {cheats::kHeavyPetting, "Heavy petting", "The game's HEAVYPETTING code."},
        {cheats::kParabolic, "Parabolic", "The game's PARABOLIC code."},
        {cheats::kFluffyBunny, "Fluffy bunny", "The game's FLUFFYBUNNY code."},
        {cheats::kMakeMeAngry, "Make me angry", "The game's MAKEMEANGRY code."},
        {cheats::kBulletProof, "Bulletproof", "The game's BULLETPOINT code."},
    };
    for (size_t i = 0; i < std::size(kGameCheats); i++) {
        const Named& e = kGameCheats[i];
        bool on = cheats::GameCheatOn(e.code);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(e.label);
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        char tid[24];
        std::snprintf(tid, sizeof tid, "##gamecheat%zu", i);
        if (Toggle(tid, &on)) {
            cheats::ToggleGameCheat(e.code);
            g_draft.cheat_mask = app::Get().cheat_mask;
        }
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) Tooltip(e.tip);
    }
    ImGui::TextDisabled("Takes effect at once. Save writes the selection to settings.toml.");
}

// the scroll page the footer buttons move, set before the child is begun
float g_scroll_page = 0.0f;
float g_scroll_delta = 0.0f;

// v1.0.0: the settings panel follows the supplied HTML mockup - a dark card with a left nav
// rail, a large Rajdhani heading and safety-orange accents. Everything is pushed/popped inside this window:
// the global BaseStyle() still drives the perf overlay, watermark, touch pad and Back order.
void DrawSettings() {
    const ImGuiIO& io = ImGui::GetIO();
    const PanelPalette& p = Panel();
    const float s = std::max(g_ui_scale, 1.0f);

    // The phone panel takes the screen; the desktop panel is a centred card of the mockup's size.
#if defined(__ANDROID__)
    const float margin = 8.0f * s;
    ImGui::SetNextWindowPos({margin, margin}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({io.DisplaySize.x - margin * 2.0f, io.DisplaySize.y - margin * 2.0f},
                             ImGuiCond_Always);
#else
    ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f}, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({1050.0f * s, 650.0f * s}, ImGuiCond_Appearing);
#endif
    if (g_settings_focus) ImGui::SetNextWindowFocus();
    g_settings_focus = false;
    ImGui::SetNextWindowBgAlpha(1.0f);

    // 28 scoped colours. The panel used to mutate the shared style's alpha in place; Push means
    // the next window can never inherit a settings-only colour or rounding value.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.panel);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.nav);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, p.field);
    ImGui::PushStyleColor(ImGuiCol_Border, p.line);
    ImGui::PushStyleColor(ImGuiCol_Text, p.text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, p.muted);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, p.field);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, p.field_line);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, p.field_line);
    ImGui::PushStyleColor(ImGuiCol_CheckMark, p.accent);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, p.accent);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, p.accent);
    ImGui::PushStyleColor(ImGuiCol_Button, p.button);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p.field_line);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, p.field_line);
    ImGui::PushStyleColor(ImGuiCol_Header, p.accent_dim);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, p.accent_dim);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, p.accent_line);
    ImGui::PushStyleColor(ImGuiCol_Separator, p.line);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.45f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, p.accent);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, p.accent_hot);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, p.nav);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, p.nav);
    ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, p.line);
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, p.line);
    ImGui::PushStyleColor(ImGuiCol_TableRowBg, p.panel);
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, p.panel);
    // 10 scoped style vars
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 9.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f * s, 12.0f * s));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f * s, 7.0f * s));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * s, 7.0f * s));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(8.0f * s, 5.0f * s));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 18.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 28.0f * s);
    ImGui::PushFont(g_body_font ? g_body_font : ImGui::GetFont());

    static int tab = 0;  // 0 Display, 1 Graphics, 2 Cheats
    struct TabInfo {
        const char* name;
        const char* title;
        const char* subtitle;
        const char* eyebrow;
    };
    static const TabInfo kTabs[] = {
        {"Display", "DISPLAY", "Screen layout and behaviour.", "SYSTEM CONFIGURATION / 01"},
        {"Graphics", "GRAPHICS", "Customize your visual experience.", "SYSTEM CONFIGURATION / 02"},
        {"Cheats", "CHEATS", "Game speed and the title's own cheats.", "SYSTEM CONFIGURATION / 03"},
    };
    const TabInfo& cur = kTabs[tab];
    // The mockup collapses its rail into horizontal tabs below 700 CSS px.
    const bool compact = (io.DisplaySize.x / s) < 700.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float footer = ImGui::GetFrameHeight() + ImGui::GetTextLineHeightWithSpacing() +
                         spacing * 2.0f;
    const ImVec2 area(0.0f, -footer);

    bool open = true;
    if (!ImGui::Begin("Settings###sims2_settings", &open,
                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        ImGui::PopFont();
        ImGui::PopStyleVar(10);
        ImGui::PopStyleColor(28);
        if (!open || g_close_settings) {
            g_settings_open = false;
            g_close_settings = false;
        }
        return;
    }

    auto nav_button = [&](int i) {
        const bool active = tab == i;
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Text, p.accent);
            ImGui::PushStyleColor(ImGuiCol_Button, p.accent_dim);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p.accent_dim);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * s);
        const float w = compact ? (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f : -1.0f;
        const bool pressed = ImGui::Button(kTabs[i].name, ImVec2(w, ImGui::GetFrameHeight() * 1.1f));
        ImGui::PopStyleVar();
        if (active) {
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddRect(a, b, ImGui::ColorConvertFloat4ToU32(p.accent_line), 8.0f * s);
            ImGui::PopStyleColor(3);
        }
        if (pressed) tab = i;
    };

    if (compact) {
        for (int i = 0; i < 3; i++) {
            if (i) ImGui::SameLine();
            nav_button(i);
        }
        ImGui::Separator();
    } else {
        ImGui::BeginChild("##panel_nav", ImVec2(150.0f * s, area.y), ImGuiChildFlags_Borders);
        // Logo: the game name with an accent dot. No attribution here - the in-game watermark
        // already owns the credit (the panel's footer repeats it on the version line).
        ImGui::PushFont(g_head_font ? g_head_font : ImGui::GetFont());
        ImGui::SetWindowFontScale(1.0f);
        ImGui::TextUnformatted("BMX XXX");
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::TextColored(p.accent, ".");
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopFont();
        ImGui::TextColored(p.faint, "CONFIGURATION");
        for (int i = 0; i < 3; i++) nav_button(i);
        ImGui::EndChild();
        ImGui::SameLine();
    }

    ImGui::BeginChild("##panel_content", area, ImGuiChildFlags_None);
    ImGui::PushStyleColor(ImGuiCol_Text, p.accent);
    ImGui::TextUnformatted(cur.eyebrow);
    ImGui::PopStyleColor();
    ImGui::PushFont(g_head_font ? g_head_font : ImGui::GetFont());
    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextUnformatted(cur.title);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopFont();
    ImGui::TextColored(p.muted, "%s", cur.subtitle);

    g_scroll_page = std::max(ImGui::GetContentRegionAvail().y - footer, 1.0f);
    ImGui::BeginChild("##settings_scroll", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_AlwaysVerticalScrollbar);

    // Drag the background or use the wheel - not only the scrollbar. An explicit rect test is used
    // instead of IsWindowHovered() so a nested child or a masked hover flag cannot disable the
    // gesture; a drag on a live control is still left alone so sliders and handles keep working.
    if (g_scroll_delta != 0.0f) {
        ImGui::SetScrollY(ImGui::GetScrollY() + g_scroll_delta);
        g_scroll_delta = 0.0f;
    }
    const ImVec2 scroll_pos = ImGui::GetWindowPos();
    const ImVec2 scroll_size = ImGui::GetWindowSize();
    // Exclude the scrollbar strip itself: ImGui already drags that natively, and doing it here
    // too would scroll twice. Everything else in the child is fair game for a background drag.
    const float sb_w = ImGui::GetStyle().ScrollbarSize;
    const bool over_scroll = io.MousePos.x >= scroll_pos.x &&
                             io.MousePos.x <= scroll_pos.x + scroll_size.x - sb_w &&
                             io.MousePos.y >= scroll_pos.y &&
                             io.MousePos.y <= scroll_pos.y + scroll_size.y;
    if (over_scroll && !ImGui::IsAnyItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);

    const float label_width = ImGui::CalcTextSize("Anisotropic filtering").x + ImGui::CalcTextSize(" (?)").x +
                              ImGui::GetStyle().ItemSpacing.x;
    if (tab == 2) {
        ImGui::SeparatorText("GAME CHEATS");
        DrawCheats();
    } else {
        ImGui::SeparatorText(tab == 0 ? "DISPLAY QUALITY" : "RENDER QUALITY");
        if (BeginRows(tab == 0 ? "##display_rows" : "##graphics_rows", label_width)) {
            if (tab == 0) DrawDisplay();
            else DrawGraphics();
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    ImGui::EndChild();

    ImGui::Separator();
    const float button_w = ImGui::CalcTextSize("APPLY").x + 24.0f * s;

    // One compact footer line: status on the left, version | credit pinned to the right.
    if (g_status_left > 0.0f) {
        g_status_left -= io.DeltaTime;
        ImGui::TextDisabled("%s", g_status);
    } else {
        ImGui::TextDisabled("F1 closes. Drag the background to scroll.");
    }
    const float ver_w = ImGui::CalcTextSize(app::kGame.version).x +
                        ImGui::CalcTextSize("  |  ").x + ImGui::CalcTextSize(kCopyright).x;
    ImGui::SameLine();
    const float line_x = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(line_x + std::max(0.0f, ImGui::GetContentRegionAvail().x - ver_w));
    // The version and credit stay in the footer; the watermark is hidden while this panel is up.
    ImGui::TextDisabled("%s  |  %s", app::kGame.version, kCopyright);

    // RESET restores the unapplied draft; APPLY commits and saves to settings.toml in one press.
    if (ImGui::Button("RESET", ImVec2(button_w, ImGui::GetFrameHeight()))) {
        SyncDraft();
        Status("Changes reset.");
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, p.on_knob);
    ImGui::PushStyleColor(ImGuiCol_Button, p.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p.accent_hot);
    if (ImGui::Button("APPLY", ImVec2(button_w, ImGui::GetFrameHeight()))) {
        Apply();
        app::Save();
        Status("Applied and written to settings.toml.");
    }
    ImGui::PopStyleColor(3);
    ImGui::End();

    ImGui::PopFont();
    ImGui::PopStyleVar(10);
    ImGui::PopStyleColor(28);
    if (!open || g_close_settings) {
        g_settings_open = false;
        g_close_settings = false;
    }
}

// The attribution the player sees: a small credit in the top-right corner, always visible. It has
// no background and no timer, so it stays out of the game's way while still naming the author.
// Drawn on the foreground list so the game's own UI and the pad can never cover it; the settings
// panel is the exception (it is full screen and repeats the credit in its footer), so the mark
// steps aside while that panel is up.
void DrawLaunchMark() {
    if (overlay::SettingsOpen()) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImFont* font = g_mark_font ? g_mark_font : ImGui::GetFont();
    if (!font) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    // ~36 px on a 1080p screen, and never smaller than a readable 22 px on a 720p one.
    const float px = std::clamp(io.DisplaySize.y / 1080.0f * 36.0f, 22.0f, 72.0f);
    const char* pre = "By ";
    const char* name = "RaykaFpp";
    const char* tag = " (KopexInd)";
    const float w_pre = font->CalcTextSizeA(px, FLT_MAX, 0.0f, pre).x;
    const float w_name = font->CalcTextSizeA(px, FLT_MAX, 0.0f, name).x;
    const float w_tag = font->CalcTextSizeA(px, FLT_MAX, 0.0f, tag).x;
    const float pad = px * 0.55f;
    const float x = std::max(pad, io.DisplaySize.x - (w_pre + w_name + w_tag) - pad);
    const float y = pad * 0.70f;

    // A soft drop shadow keeps the white legible over bright sky and snow without a plate.
    const ImVec2 off(px * 0.045f, px * 0.045f);
    const ImU32 shadow = IM_COL32(0, 0, 0, 145);
    auto seg = [&](float sx, const char* text, ImU32 col) {
        dl->AddText(font, px, ImVec2(x + sx + off.x, y + off.y), shadow, text);
        dl->AddText(font, px, ImVec2(x + sx, y), col, text);
    };
    seg(0.0f, pre, IM_COL32(214, 222, 235, 175));
    seg(w_pre, name, IM_COL32(255, 255, 255, 240));
    seg(w_pre + w_name, tag, IM_COL32(122, 188, 255, 225));

    // One deliberate graphic touch: a short accent rule before the credit, tied to the pad's blue
    // highlight. It reads as a signature, not a box around the corner.
    const float line_h = px * 0.62f;
    const float line_x = x - px * 0.42f;
    const float line_y = y + (px - line_h) * 0.5f;
    dl->AddRectFilled(ImVec2(line_x + off.x, line_y + off.y),
                      ImVec2(line_x + off.x + 2.0f, line_y + off.y + line_h), shadow);
    dl->AddRectFilled(ImVec2(line_x, line_y), ImVec2(line_x + 2.0f, line_y + line_h),
                      IM_COL32(92, 166, 255, 205));
}

}  // namespace

void LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    // ImGui 1.91 only adds its built-in 13 px face inside ImFontAtlas::Build() when the atlas
    // has no font yet. Without this line the first custom face became Fonts[0] and every UI
    // label was sized from its 30 px FontSize (about 2.3x too big). The built-in face must be
    // added first so it stays Fonts[0]; every custom face is used through its own pointer.
    io.Fonts->AddFontDefault();

    // v1.0.0: the settings panel's Rajdhani (headings) and Inter (body). Both are SIL OFL and
    // bundled in the APK assets; SDL_IOFromFile falls back to the asset manager on Android, so
    // the same path works from a desktop folder. Missing files only fall back to the built-in
    // face - the panel still works, the watermark below is unaffected either way.
    auto load_panel_font = [&](const char* path, std::vector<unsigned char>& store, float px) -> ImFont* {
        size_t size = 0;
        void* data = SDL_LoadFile(path, &size);
        if (!data || size == 0) {
            if (data) SDL_free(data);
            LOGR("overlay: %s not found, the settings panel uses the built-in font", path);
            return nullptr;
        }
        store.assign(static_cast<unsigned char*>(data), static_cast<unsigned char*>(data) + size);
        SDL_free(data);
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;  // the vectors above outlive the atlas
        cfg.RasterizerDensity = 2.0f;
        ImFont* f = io.Fonts->AddFontFromMemoryTTF(store.data(), int(store.size()), px, &cfg);
        if (!f) {
            store.clear();
            LOGR("overlay: %s was rejected, the settings panel uses the built-in font", path);
        }
        return f;
    };
    g_head_font = load_panel_font("fonts/Rajdhani-Bold.ttf", g_head_data, 22.0f);
    g_body_font = load_panel_font("fonts/Inter-SemiBold.ttf", g_body_data, 15.0f);

    // Montserrat SemiBold, SIL OFL, bundled in the APK assets: the watermark's face. Only the
    // characters the credit can contain: 95 glyphs baked at 4x instead of a full Latin set, which
    // keeps the atlas around 2 MB rather than 8.
    size_t size = 0;
    void* data = SDL_LoadFile("fonts/Montserrat-SemiBold.ttf", &size);
    if (!data || size == 0) {
        if (data) SDL_free(data);
        LOGR("overlay: fonts/Montserrat-SemiBold.ttf not found, the mark uses the built-in font");
        return;
    }
    g_mark_data.assign(static_cast<unsigned char*>(data), static_cast<unsigned char*>(data) + size);
    SDL_free(data);
    static const ImWchar ranges[] = {0x20, 0x7E, 0};
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.RasterizerDensity = 4.0f;
    cfg.OversampleH = 1;  // already baked at 4x; more would only cost memory
    cfg.OversampleV = 1;
    g_mark_font = io.Fonts->AddFontFromMemoryTTF(g_mark_data.data(), int(g_mark_data.size()), 30.0f,
                                                &cfg, ranges);
    if (!g_mark_font) {
        g_mark_data.clear();
        LOGR("overlay: the bundled font was rejected, the mark uses the built-in font");
        return;
    }
    LOGR("overlay: attribution font loaded (Montserrat SemiBold, %zu bytes)", g_mark_data.size());
}

void Draw(double fps) {
    // the renderer calls this inside its frame, but a hook that cannot be reached by a broken
    // context is worth the two compares: this runs on the render thread
    if (!ImGui::GetCurrentContext()) return;
    ImGuiIO& io = ImGui::GetIO();

    // the pad belongs to the game alone. main.cpp turns gamepad navigation on for ImGui at
    // startup, and the Win32 backend feeds XInput into it whatever the flag says, so clear the
    // flag every frame: no overlay window can ever act on a button the player pressed
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;

    // minimized, or before the backend has a size: nothing to draw into
    if (io.DisplaySize.x < 1.0f || io.DisplaySize.y < 1.0f) return;
    ScaleStyle(io);
    Sample(io.DeltaTime);

    // the overlay starts in whatever state settings.toml was left in
    if (!g_perf_init) {
        g_perf_init = true;
        g_perf_open = app::Get().show_perf;
    }

    // the window thread feeds every key message to ImGui under the same lock (main.cpp WndProc),
    // so these land while the game has focus. F3 is the frame capture's
    if (ImGui::IsKeyPressed(ImGuiKey_F1, false) ||
        g_toggle_request.exchange(false, std::memory_order_acq_rel)) {
        g_settings_open = !g_settings_open;
        if (g_settings_open) {
            SyncDraft();
            g_settings_focus = true;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F2, false) ||
        g_toggle_perf_request.exchange(false, std::memory_order_acq_rel)) {
        g_perf_open = !g_perf_open;
        // persist the choice, so the STATS button and F2 mean the same thing across launches
        app::Get().show_perf = g_perf_open;
        app::Save();
    }
    // the keyboard-to-pad layer stands down while the panel has the keyboard (input_kbm.cpp)
    g_settings_up.store(g_settings_open, std::memory_order_relaxed);
    g_perf_up.store(g_perf_open, std::memory_order_relaxed);

    // the mouse is only ImGui's while the settings panel is up; closed, the overlay neither
    // captures a click nor touches the cursor, and io.WantCaptureMouse stays false
    if (g_settings_open) io.ConfigFlags &= ~(ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange);
    else io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;

    // the wheel reaches the keyboard-and-mouse pad as a camera zoom pulse (input_kbm.cpp); while
    // the settings panel is up it is the panel's, not the game's
#if !defined(_WIN32)
    // Linux only: on Windows the wheel reaches the pad as WM_MOUSEWHEEL in kbm::Message,
    // and kbm::NoteWheel does not exist there
    if (!g_settings_open && io.MouseWheel != 0.0f) kbm::NoteWheel(int(std::lround(io.MouseWheel)));
#endif

    // the on-screen pad draws even while the panels are closed (Android); it is part of the
    // game's own UI, not the overlay
    touch::Draw();

    DrawLaunchMark();

    if (!g_perf_open && !g_settings_open) return;  // closed: the overlay draws nothing else
    if (g_perf_open) {
        if (app::Get().perf_style == 0) DrawPerfSimple(fps);
        else DrawPerf(fps);
    }
    if (g_settings_open) DrawSettings();
}

bool SettingsOpen() { return g_settings_up.load(std::memory_order_relaxed); }

bool PerfOpen() { return g_perf_up.load(std::memory_order_relaxed); }

void ToggleSettings() { g_toggle_request.store(true, std::memory_order_release); }

void TogglePerf() { g_toggle_perf_request.store(true, std::memory_order_release); }

}  // namespace overlay
