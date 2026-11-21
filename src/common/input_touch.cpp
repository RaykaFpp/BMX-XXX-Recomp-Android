#include "common/input_touch.h"

#if defined(__ANDROID__)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "app/app.h"
#include "app/platform.h"  // app::platform::QuitGame: the Android back gesture's exit dialog
#include "common/overlay.h"
#include "core/input.h"
#include "core/log.h"

namespace touch {

namespace {

constexpr int kMaxFingers = 10;

// Normalised window coordinates: x is a fraction of the width, y a fraction of the
// height, r a fraction of the height (so a circle stays round on any aspect). scale is this
// control's own size multiplier (v1.5.6); the pad-wide multiplier is g_all_scale.
struct Zone {
    float x, y, r;
    float scale = 1.0f;
};

// Every control the pad draws. Kept in one struct so the layout editor can move any of
// them, and so a saved layout can name each one.
struct Layout {
    Zone stickL, stickR;
    Zone dpadUp, dpadDown, dpadLeft, dpadRight;
    Zone a, b, x, y;
    Zone black, white, start, back;
    Zone lt, rt;
    Zone home, stats;
};

// A default layout measured in height units: every horizontal offset is divided by the
// aspect ratio, so two buttons the same distance apart in the design stay the same number
// of pixels apart on a 16:9 tablet and a 20:9 phone. The diamond and the D-pad are therefore
// square in pixels instead of stretched sideways by the screen.
Layout DefaultLayout(float aspect) {
    if (!(aspect > 0.1f)) aspect = 16.0f / 9.0f;
    const float xo = 1.0f / aspect;  // one height unit, as a fraction of the width

    Layout l;
    // Sticks: the left thumb rests lower and the ring is a little larger, because it carries
    // the walking; the right one is the camera and needs less travel.
    l.stickL = {0.165f, 0.720f, 0.125f};
    l.stickR = {0.805f, 0.720f, 0.115f};

    // D-pad: 0.090H between centres, 0.041H radius. The old horizontal spacing was a fraction
    // of the width, which spread it across the screen; this keeps the four circles evenly
    // spaced and just clear of each other.
    const float dpadX = 0.165f, dpadY = 0.430f, dpadR = 0.041f, dpadD = 0.090f;
    l.dpadUp = {dpadX, dpadY - dpadD, dpadR};
    l.dpadDown = {dpadX, dpadY + dpadD, dpadR};
    l.dpadLeft = {dpadX - dpadD * xo, dpadY, dpadR};
    l.dpadRight = {dpadX + dpadD * xo, dpadY, dpadR};

    // Face diamond: 0.085H offsets and a 0.054H radius. The buttons are bigger than v1.2,
    // and the diamond is square in pixels rather than 2.2x wider than it is tall. The
    // rightmost A button keeps a fixed 0.10H margin from the edge, so the cluster does not
    // creep into the system-gesture strip on a narrower 16:9 or 4:3 screen.
    const float faceR = 0.054f, faceD = 0.085f, faceY = 0.450f;
    const float aX = 1.0f - (faceR + 0.10f) * xo;
    const float faceX = aX - faceD * xo;
    l.a = {aX, faceY, faceR};
    l.x = {faceX - faceD * xo, faceY, faceR};
    l.b = {faceX, faceY + faceD, faceR};
    l.y = {faceX, faceY - faceD, faceR};

    // Top row: 0.122H between centres, 0.044H radius, centred over the old cluster.
    const float topCenter = 0.7375f, topY = 0.095f, topR = 0.044f, topStep = 0.122f * xo;
    l.back = {topCenter - 1.5f * topStep, topY, topR};
    l.start = {topCenter - 0.5f * topStep, topY, topR};
    l.black = {topCenter + 0.5f * topStep, topY, topR};
    l.white = {topCenter + 1.5f * topStep, topY, topR};

    // Shoulders: the right edge, high enough that the bigger A button cannot reach them, and
    // held to the same 0.10H edge margin as the face cluster.
    const float shoulderR = 0.048f;
    const float shoulderX = 1.0f - (shoulderR + 0.10f) * xo;
    l.lt = {shoulderX, 0.175f, shoulderR};
    l.rt = {shoulderX, 0.295f, shoulderR};

    // Host controls live at the top left, away from the console cluster and the right edge's
    // system gestures. HOME used to sit at the top right beside START/BACK: a closing tap could
    // reach the game as Start, which opens the pause menu.
    l.home = {0.055f, 0.095f, 0.040f};
    l.stats = {0.055f + 0.100f * xo, 0.095f, 0.040f};
    return l;
}

// What a finger is driving. A finger is bound to its control when it goes down and stays
// bound until it lifts, so sliding a thumb off the drawn circle does not drop the input:
// sticks keep steering (clamped to the ring) and buttons stay held.
enum class Control : uint8_t {
    None,
    Home,
    Stats,
    StickL,
    StickR,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    A,
    B,
    X,
    Y,
    Black,
    White,
    Start,
    Back,
    LT,
    RT,
};

// Which editor slider a finger is dragging (v1.5.6). Separate from Control: a slider is a
// tuning widget, not a game input, and it only exists while the editor is open.
enum class Slider : uint8_t { None, All, Opacity, Slot };

struct Finger {
    SDL_FingerID id = 0;
    SDL_TouchID touch = 0;  // the device that reported it, for SDL_GetTouchFingers reconciliation
    float x = 0.0f, y = 0.0f;
    float grab_x = 0.0f, grab_y = 0.0f;  // edit mode: finger offset from the zone's centre
    bool down = false;
    Control control = Control::None;
    Slider slider = Slider::None;
};

std::mutex g_lock;
Finger g_fingers[kMaxFingers];
std::atomic<float> g_aspect{16.0f / 9.0f};

// v1.5.6, the Android back gesture. The first back is the game's own menu button (a synthetic
// START), and only a second back while that menu is open offers to quit. The arm is dropped as
// soon as the player does something that leaves the menu (a stick, B, or START itself), so the
// next back opens the menu again instead of asking to quit. There is no timer: a player who
// leaves the menu open for a minute still gets the exit prompt on the next back.
std::atomic<bool> g_back_armed{false};
std::atomic<uint64_t> g_tap_start_until_ms{0};

// Pad gate: after the settings panel closes, the finger that closed it (and anything still
// resting on the screen) must not become a game button. The gate lifts only once every finger
// is up and a short settle time has passed. It also closes while the panel is open.
std::atomic<bool> g_gate{false};
std::atomic<uint64_t> g_gate_until_ms{0};
bool g_was_settings = false;  // Apply only: the panel was up on the previous poll

// The live layout. HandleEvent, Apply and Draw all touch it under g_lock. It starts empty and
// is filled by EnsureLayout before the first hit test, so a missing file can never leave a
// zeroed zone under a thumb.
Layout g_layout;
bool g_layout_loaded = false;
bool g_custom = false;  // the live layout came from touch_layout.txt, not DefaultLayout

// Pad-wide size and opacity (v1.5.6). Kept out of Layout because they are not positions: the
// default layout still follows the aspect ratio while these stay where the player put them.
float g_all_scale = 1.0f;
float g_opacity = 1.0f;
constexpr float kAllMin = 0.60f, kAllMax = 1.60f;
constexpr float kSlotMin = 0.50f, kSlotMax = 2.00f;
constexpr float kOpacityMin = 0.25f, kOpacityMax = 1.00f;

// The size a control is really drawn and hit at.
float EffR(const Zone& z) { return z.r * z.scale * g_all_scale; }

// Custom layout editing. The edit flag is atomic because overlay.cpp reads it on the render
// thread and HandleEvent runs on the window thread; the rest is under g_lock.
std::atomic<bool> g_edit{false};
bool g_edit_had_custom = false;
bool g_edit_changed = false;
bool g_edit_reset = false;
int g_edit_sel = -1;        // the control the per-button slider sizes, -1 for none
bool g_edit_tuned = false;  // a slider moved: write the tuning even if no zone moved

// The two controls the editor adds at the top centre. They are not part of the saved layout:
// they only exist while the editor is open.
constexpr Zone kEditReset{0.470f, 0.100f, 0.048f};
constexpr Zone kEditDone{0.530f, 0.100f, 0.048f};

// The editor's tuning sliders (v1.5.6), one row each under RESET/DONE: the whole pad's size,
// its opacity, and the selected control's size. The track is narrow and sits in the middle of
// the screen, clear of the pad's own controls, so a thumb on a slider never covers a button.
constexpr float kSliderRowY[3] = {0.200f, 0.272f, 0.344f};
constexpr float kSliderX0 = 0.400f, kSliderX1 = 0.600f;
constexpr float kSliderResetX0 = 0.675f, kSliderResetX1 = 0.748f;
constexpr float kSliderPanelX0 = 0.270f, kSliderPanelX1 = 0.755f;
constexpr float kSliderHalfH = 0.030f;  // finger target, a little taller than the drawn track

// Stick engagement hysteresis: a thumb has to leave the centre by kStickEngage before the stick
// reports anything, and has to come back inside kStickRelease to stop. Without the gap a finger
// resting just outside the centre made the character creep, and a drifting pad jittered.
constexpr float kStickEngage = 0.22f, kStickRelease = 0.10f;
bool g_stick_on[2] = {};  // [0] left, [1] right

// The controller state the pad last saw. Apply resets the pad when it changes, so a finger that
// was holding a button when a pad was plugged in cannot stay held under the hidden pad.
bool g_gamepad = false;

constexpr const char* kLayoutFile = "touch_layout.txt";

std::filesystem::path LayoutPath() { return app::ExeDir() / kLayoutFile; }

struct Slot {
    const char* name;
    const char* label;
    Zone Layout::* member;
};

const Slot kSlots[] = {
    {"stick_l", "Left stick", &Layout::stickL},   {"stick_r", "Right stick", &Layout::stickR},
    {"dpad_up", "D-pad up", &Layout::dpadUp},     {"dpad_down", "D-pad down", &Layout::dpadDown},
    {"dpad_left", "D-pad left", &Layout::dpadLeft}, {"dpad_right", "D-pad right", &Layout::dpadRight},
    {"a", "A", &Layout::a},                        {"b", "B", &Layout::b},
    {"x", "X", &Layout::x},                        {"y", "Y", &Layout::y},
    {"black", "Black", &Layout::black},            {"white", "White", &Layout::white},
    {"start", "Start", &Layout::start},            {"back", "Back", &Layout::back},
    {"lt", "LT", &Layout::lt},                     {"rt", "RT", &Layout::rt},
    {"home", "HOME", &Layout::home},               {"stats", "STATS", &Layout::stats},
};
constexpr int kSlotCount = int(std::size(kSlots));

void RemoveLayoutFile() {
    std::error_code ec;
    std::filesystem::remove(LayoutPath(), ec);
}

void LoadLayoutLocked() {
    std::ifstream in(LayoutPath());
    if (!in) return;
    Layout loaded = g_layout;
    float all = g_all_scale, opacity = g_opacity;
    // One line at a time, comments and blanks skipped. The file starts with a '#' comment,
    // and the old `while (in >> name >> x >> y >> r)` read "#" as the name and then failed
    // on "The", which ended the parse with nothing found: a saved layout never came back
    // and every relaunch showed the default pad. A single malformed line now costs only
    // that line, not the rest of the file.
    //
    // v1.5.6 adds three tuning lines before the positions. They are parsed first so the old
    // four-field reader below never sees them, and a file from an earlier build simply has
    // none of them and keeps scale 1.0 / opacity 1.0.
    std::string line;
    int found = 0, bad = 0;
    while (std::getline(in, line)) {
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream fields(line);
        std::string name;
        if (!(fields >> name)) continue;
        if (name == "all_scale" || name == "opacity") {
            float v = 0.0f;
            if (!(fields >> v) || !std::isfinite(v)) { bad++; continue; }
            if (name == "all_scale") all = std::clamp(v, kAllMin, kAllMax);
            else opacity = std::clamp(v, kOpacityMin, kOpacityMax);
            continue;
        }
        if (name == "scale") {
            std::string id;
            float v = 0.0f;
            if (!(fields >> id >> v) || !std::isfinite(v)) { bad++; continue; }
            const Slot* slot = nullptr;
            for (const Slot& s : kSlots)
                if (id == s.name) {
                    slot = &s;
                    break;
                }
            if (!slot) { bad++; continue; }
            (loaded.*(slot->member)).scale = std::clamp(v, kSlotMin, kSlotMax);
            continue;
        }
        float x = 0.0f, y = 0.0f, r = 0.0f;
        if (!(fields >> x >> y >> r)) continue;
        const Slot* slot = nullptr;
        for (const Slot& s : kSlots)
            if (name == s.name) {
                slot = &s;
                break;
            }
        if (!slot) { bad++; continue; }
        // Reject a corrupt or hand-edited line rather than putting a control off screen.
        if (!(x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f && r >= 0.015f && r <= 0.35f)) { bad++; continue; }
        Zone& z = loaded.*(slot->member);
        z.x = x;
        z.y = y;
        z.r = r;
        found++;
    }
    g_all_scale = all;
    g_opacity = opacity;
    if (found > 0) {
        g_layout = loaded;
        g_custom = true;
        LOGR("touch: layout loaded from %s (%d control(s), %d line(s) ignored)", LayoutPath().string().c_str(), found, bad);
    } else {
        g_layout = loaded;  // keep the per-button sizes even without positions
        if (bad > 0) LOGR("touch: %s has no usable position line, keeping the default pad", LayoutPath().string().c_str());
    }
}

// zones: write the positions too. False saves the size/opacity tuning alone, so moving a slider
// does not freeze a default layout that still has to follow the screen's aspect ratio.
void SaveLayoutLocked(bool zones) {
    const std::filesystem::path path = LayoutPath();
    std::ofstream out(path, std::ios::trunc);
    if (!out) {
        LOGR("touch: could not write %s, the layout will not survive a relaunch", path.string().c_str());
        return;
    }
    out << "# BMX XXX touch layout: x and y are fractions of the screen, r of its height.\n";
    out << "all_scale " << g_all_scale << '\n';
    out << "opacity " << g_opacity << '\n';
    for (const Slot& s : kSlots) {
        const Zone& z = g_layout.*(s.member);
        if (z.scale != 1.0f) out << "scale " << s.name << ' ' << z.scale << '\n';
    }
    if (zones)
        for (const Slot& s : kSlots) {
            const Zone& z = g_layout.*(s.member);
            out << s.name << ' ' << z.x << ' ' << z.y << ' ' << z.r << '\n';
        }
    out.flush();
    if (!out) {
        LOGR("touch: writing %s failed", path.string().c_str());
        return;
    }
    LOGR("touch: layout saved to %s%s", path.string().c_str(), zones ? "" : " (size/opacity only)");
}

// Fill the live layout on the first use, then keep the default fresh as the aspect changes.
// A custom layout is left exactly where the player put it. Regenerating the default must keep
// the per-button sizes: they are the player's, not a property of the aspect ratio.
void EnsureLayoutLocked(float aspect) {
    if (!g_layout_loaded) {
        g_layout_loaded = true;
        g_layout = DefaultLayout(aspect);
        LoadLayoutLocked();
    }
    if (!g_custom) {
        Layout def = DefaultLayout(aspect);
        for (const Slot& s : kSlots) (def.*(s.member)).scale = (g_layout.*(s.member)).scale;
        g_layout = def;
    }
}

uint64_t NowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool Inside(const Zone& z, float x, float y, float aspect) {
    const float r = EffR(z);
    const float dx = (x - z.x) * aspect, dy = (y - z.y);
    return dx * dx + dy * dy <= r * r;
}

// Buttons first (smaller targets), then the two sticks. The menu button is handled
// separately because it also works while the settings panel owns the screen.
Control HitControl(float x, float y, float aspect) {
    struct Entry {
        Control id;
        const Zone* z;
    };
    static const Entry entries[] = {
        {Control::A, &g_layout.a},         {Control::B, &g_layout.b},
        {Control::X, &g_layout.x},         {Control::Y, &g_layout.y},
        {Control::Black, &g_layout.black}, {Control::White, &g_layout.white},
        {Control::Start, &g_layout.start}, {Control::Back, &g_layout.back},
        {Control::LT, &g_layout.lt},       {Control::RT, &g_layout.rt},
        {Control::DpadUp, &g_layout.dpadUp}, {Control::DpadDown, &g_layout.dpadDown},
        {Control::DpadLeft, &g_layout.dpadLeft}, {Control::DpadRight, &g_layout.dpadRight},
        {Control::StickL, &g_layout.stickL}, {Control::StickR, &g_layout.stickR},
    };
    for (const Entry& e : entries)
        if (Inside(*e.z, x, y, aspect)) return e.id;
    return Control::None;
}

// The editor can move the host controls too, so it checks them before the game controls.
Control HitAnyControl(float x, float y, float aspect) {
    if (Inside(g_layout.home, x, y, aspect)) return Control::Home;
    if (Inside(g_layout.stats, x, y, aspect)) return Control::Stats;
    return HitControl(x, y, aspect);
}

Zone* ZoneOf(Control c) {
    switch (c) {
        case Control::StickL: return &g_layout.stickL;
        case Control::StickR: return &g_layout.stickR;
        case Control::DpadUp: return &g_layout.dpadUp;
        case Control::DpadDown: return &g_layout.dpadDown;
        case Control::DpadLeft: return &g_layout.dpadLeft;
        case Control::DpadRight: return &g_layout.dpadRight;
        case Control::A: return &g_layout.a;
        case Control::B: return &g_layout.b;
        case Control::X: return &g_layout.x;
        case Control::Y: return &g_layout.y;
        case Control::Black: return &g_layout.black;
        case Control::White: return &g_layout.white;
        case Control::Start: return &g_layout.start;
        case Control::Back: return &g_layout.back;
        case Control::LT: return &g_layout.lt;
        case Control::RT: return &g_layout.rt;
        case Control::Home: return &g_layout.home;
        case Control::Stats: return &g_layout.stats;
        case Control::None: break;
    }
    return nullptr;
}

// The kSlots entry for a control, or -1. HOME and STATS are in the table too, so the editor can
// size every drawn circle.
int SlotOfControl(Control c) {
    const Zone* z = ZoneOf(c);
    if (!z) return -1;
    for (int i = 0; i < kSlotCount; i++)
        if (z == &(g_layout.*(kSlots[i].member))) return i;
    return -1;
}

// --- editor tuning sliders -------------------------------------------------------------------
// They are custom drawn and hit-tested from finger events (the window thread), not from ImGui
// widgets (the render thread): a real ImGui slider would be read a frame late and would fight
// the pad for the touch.
bool OnSliderRow(float y, int row) { return std::abs(y - kSliderRowY[row]) <= kSliderHalfH; }

Slider HitSlider(float x, float y) {
    if (x < kSliderX0 - 0.03f || x > kSliderX1 + 0.03f) return Slider::None;
    if (OnSliderRow(y, 0)) return Slider::All;
    if (OnSliderRow(y, 1)) return Slider::Opacity;
    if (OnSliderRow(y, 2) && g_edit_sel >= 0) return Slider::Slot;
    return Slider::None;
}

// 0, 1 or 2 for a slider's reset box, -1 for none.
int HitResetBox(float x, float y) {
    if (x < kSliderResetX0 || x > kSliderResetX1) return -1;
    for (int row = 0; row < 3; row++) {
        if (!OnSliderRow(y, row)) continue;
        if (row == 2 && g_edit_sel < 0) return -1;
        return row;
    }
    return -1;
}

float SliderValue(float x, float lo, float hi) {
    const float t = std::clamp((x - kSliderX0) / (kSliderX1 - kSliderX0), 0.0f, 1.0f);
    return lo + t * (hi - lo);
}

void SetSliderValue(Slider s, float x) {
    switch (s) {
        case Slider::All: g_all_scale = SliderValue(x, kAllMin, kAllMax); break;
        case Slider::Opacity: g_opacity = SliderValue(x, kOpacityMin, kOpacityMax); break;
        case Slider::Slot:
            if (g_edit_sel >= 0 && g_edit_sel < kSlotCount)
                (g_layout.*(kSlots[g_edit_sel].member)).scale = SliderValue(x, kSlotMin, kSlotMax);
            break;
        case Slider::None: return;
    }
    g_edit_tuned = true;
}

void ResetSlider(int row) {
    if (row == 0) g_all_scale = 1.0f;
    else if (row == 1) g_opacity = 1.0f;
    else if (row == 2 && g_edit_sel >= 0 && g_edit_sel < kSlotCount)
        (g_layout.*(kSlots[g_edit_sel].member)).scale = 1.0f;
    else
        return;
    g_edit_tuned = true;
}

Finger* Alloc(SDL_FingerID id) {
    // SDL can repeat a DOWN for an id that never got its UP (focus loss, a surface change,
    // the mouse-to-touch emulation). Reuse that slot: a second slot would never see the one
    // UP and would hold its control down for the rest of the run.
    for (Finger& f : g_fingers)
        if (f.down && f.id == id) return &f;
    for (Finger& f : g_fingers)
        if (!f.down) return &f;
    return nullptr;
}

// A finger holding a control, if any.
bool Held(Control c) {
    for (const Finger& f : g_fingers)
        if (f.down && f.control == c) return true;
    return false;
}

// Drop every game binding without forgetting that the finger is still down: the finger keeps
// its slot and must lift normally, but it no longer holds Start or a stick.
void ReleaseGameControls() {
    for (Finger& f : g_fingers)
        if (f.down && f.control != Control::Home && f.control != Control::Stats) f.control = Control::None;
}

// Caller holds g_lock. Forget every finger, not just its binding: after a lost UP the id
// may never come back, and a stale slot is what made the pad draw a held button while the
// gate blocked every game input. Opening the gate here is safe because the slots are gone.
void ResetAllLocked() {
    for (Finger& f : g_fingers) {
        f.id = 0;
        f.touch = 0;
        f.x = f.y = 0.0f;
        f.grab_x = f.grab_y = 0.0f;
        f.down = false;
        f.control = Control::None;
        f.slider = Slider::None;
    }
    g_stick_on[0] = g_stick_on[1] = false;
    g_gate.store(false, std::memory_order_relaxed);
    g_gate_until_ms.store(0, std::memory_order_relaxed);
    g_was_settings = false;
}

// Stick deflection from its centre, length clamped to the circle. Screen y grows down. The
// engagement hysteresis above keeps a resting or drifting finger from reporting movement, and
// the travel is rescaled so the first motion past the deadzone starts from zero instead of
// jumping.
bool Stick(Control c, float aspect, float& x, float& y) {
    const Zone* z = ZoneOf(c);
    if (!z) return false;
    const int idx = c == Control::StickL ? 0 : 1;
    const float r = EffR(*z);
    for (const Finger& f : g_fingers) {
        if (!f.down || f.control != c) continue;
        x = (f.x - z->x) * aspect / r;
        y = (f.y - z->y) / r;
        float len = std::sqrt(x * x + y * y);
        if (len > 1.0f) {
            x /= len;
            y /= len;
            len = 1.0f;
        }
        if (!g_stick_on[idx]) {
            if (len < kStickEngage) {
                x = y = 0.0f;
                return true;
            }
            g_stick_on[idx] = true;
        }
        if (len < kStickRelease) {
            x = y = 0.0f;
            g_stick_on[idx] = false;
            return true;
        }
        const float t = (len - kStickRelease) / (1.0f - kStickRelease);
        x *= t;
        y *= t;
        return true;
    }
    g_stick_on[idx] = false;
    return false;
}

void MergeStick(float x, float y, int16_t& out_x, int16_t& out_y) {
    const int vx = int(x * 32767.0f), vy = int(-y * 32767.0f);
    if (std::abs(vx) > std::abs(int(out_x))) out_x = int16_t(vx);
    if (std::abs(vy) > std::abs(int(out_y))) out_y = int16_t(vy);
}

void Press(uint8_t& analog) { analog = 0xFF; }

// Fade a packed IM_COL32 by the pad's opacity. IM_COL32 keeps alpha in the top byte.
ImU32 Fade(ImU32 c, float a) {
    const float alpha = float((c >> 24) & 0xFF) * std::clamp(a, 0.0f, 1.0f);
    return (c & 0x00FFFFFFu) | (ImU32(std::clamp(alpha, 0.0f, 255.0f)) << 24);
}

void Circle(ImDrawList* dl, const Zone& z, float w, float h, ImU32 fill, ImU32 line, float thickness) {
    const ImVec2 c(z.x * w, z.y * h);
    const float r = EffR(z) * h;
    dl->AddCircleFilled(c, r, fill, 32);
    dl->AddCircle(c, r, line, 32, thickness);
}

// The label follows the control's own size, so a 160% button keeps a readable name instead of a
// tiny one in a big circle. Clamped so a shrunken button's text does not turn into a smudge.
void Label(ImDrawList* dl, const Zone& z, float w, float h, const char* text, ImU32 col) {
    ImFont* font = ImGui::GetFont();
    if (!font) return;
    const float size = ImGui::GetFontSize() * std::clamp(z.scale * g_all_scale, 0.70f, 1.60f);
    const ImVec2 ts = font->CalcTextSizeA(size, 1e9f, 0.0f, text);
    dl->AddText(font, size, ImVec2(z.x * w - ts.x * 0.5f, z.y * h - ts.y * 0.5f), col, text);
}

// Caller holds g_lock. Leaving the editor is a normal game session again: hold every game
// input for a moment so the finger that pressed DONE cannot also become a game button.
void SetEditModeLocked(bool on, float aspect) {
    if (on == g_edit.load(std::memory_order_relaxed)) return;
    if (on) {
        EnsureLayoutLocked(aspect);
        g_edit_had_custom = g_custom;
        g_custom = true;  // freeze the current layout while the player drags it
        g_edit_changed = false;
        g_edit_reset = false;
        g_edit_tuned = false;
        g_edit_sel = -1;
        g_edit.store(true, std::memory_order_relaxed);
    } else {
        g_edit.store(false, std::memory_order_relaxed);
        if (g_edit_reset) {
            g_custom = false;
            RemoveLayoutFile();
        } else if (g_edit_changed) {
            g_custom = true;
            SaveLayoutLocked(true);
        } else if (g_edit_tuned) {
            // Tuning alone never freezes the positions: a default layout still follows the
            // screen's aspect, a custom one keeps the positions it already had. g_custom is
            // true for the duration of the editor (it freezes the drag), so restore what the
            // layout was before the editor opened and save only that.
            g_custom = g_edit_had_custom;
            SaveLayoutLocked(g_custom);
        } else {
            g_custom = g_edit_had_custom;
            if (!g_custom) RemoveLayoutFile();
        }
        g_edit_tuned = false;
        g_edit_sel = -1;
        g_gate.store(true, std::memory_order_relaxed);
        g_gate_until_ms.store(NowMs() + 300, std::memory_order_relaxed);
    }
    for (Finger& f : g_fingers) {
        f.id = 0;
        f.touch = 0;
        f.x = f.y = 0.0f;
        f.grab_x = f.grab_y = 0.0f;
        f.down = false;
        f.control = Control::None;
        f.slider = Slider::None;
    }
    g_stick_on[0] = g_stick_on[1] = false;
}

// Caller holds g_lock. Put every control back where DefaultLayout wants it, at its designed
// size, with the pad fully opaque.
void ResetLayoutLocked(float aspect) {
    g_layout = DefaultLayout(aspect);
    g_all_scale = 1.0f;
    g_opacity = 1.0f;
    g_custom = false;
    g_edit_changed = true;
    g_edit_reset = true;
    g_edit_tuned = false;
    g_edit_sel = -1;
    g_stick_on[0] = g_stick_on[1] = false;
    RemoveLayoutFile();
}

// Caller holds g_lock. Finger events while the layout editor is open: a press on a control
// starts dragging it and selects it for the per-button slider, a press on a slider or its reset
// box tunes the pad, and a press on RESET/DONE runs the editor action. Nothing reaches the game.
void HandleEditEvent(const SDL_Event& e, float aspect) {
    if (e.type == SDL_EVENT_FINGER_DOWN) {
        Finger* f = Alloc(e.tfinger.fingerID);
        if (!f) return;
        f->id = e.tfinger.fingerID;
        f->touch = e.tfinger.touchID;
        f->x = e.tfinger.x;
        f->y = e.tfinger.y;
        f->down = true;
        f->control = Control::None;
        f->slider = Slider::None;
        f->grab_x = f->grab_y = 0.0f;
        if (Inside(kEditDone, f->x, f->y, aspect)) {
            SetEditModeLocked(false, aspect);
            return;
        }
        if (Inside(kEditReset, f->x, f->y, aspect)) {
            ResetLayoutLocked(aspect);
            return;
        }
        // Tuning comes before the controls: the slider rows sit over the middle of the screen
        // and must never start a drag of whatever happens to be underneath them.
        const int reset_row = HitResetBox(f->x, f->y);
        if (reset_row >= 0) {
            ResetSlider(reset_row);
            if (g_edit_changed) SaveLayoutLocked(true);
            else SaveLayoutLocked(g_edit_had_custom);
            return;
        }
        const Slider slider = HitSlider(f->x, f->y);
        if (slider != Slider::None) {
            f->slider = slider;
            SetSliderValue(slider, f->x);
            return;
        }
        const Control c = HitAnyControl(f->x, f->y, aspect);
        if (c != Control::None) {
            Zone* z = ZoneOf(c);
            if (z) {
                f->control = c;
                f->grab_x = f->x - z->x;
                f->grab_y = f->y - z->y;
                g_edit_sel = SlotOfControl(c);
            }
        }
        return;
    }
    if (e.type == SDL_EVENT_FINGER_MOTION) {
        for (Finger& f : g_fingers) {
            if (!f.down || f.id != e.tfinger.fingerID) continue;
            f.x = e.tfinger.x;
            f.y = e.tfinger.y;
            if (f.slider != Slider::None) {
                SetSliderValue(f.slider, f.x);
                return;
            }
            Zone* z = ZoneOf(f.control);
            if (!z) continue;
            const float r = EffR(*z);
            const float min_x = r / aspect, max_x = 1.0f - r / aspect;
            const float min_y = r, max_y = 1.0f - r;
            z->x = std::clamp(f.x - f.grab_x, min_x, max_x);
            z->y = std::clamp(f.y - f.grab_y, min_y, max_y);
            g_custom = true;
            g_edit_changed = true;
            g_edit_reset = false;
        }
        return;
    }
    // UP: clear every slot with this id, and write the file at once. The player may leave the
    // editor with the system back gesture or by closing the app, so waiting for DONE to save
    // is one way to lose a layout or a size that was already dragged into place.
    for (Finger& f : g_fingers)
        if (f.down && f.id == e.tfinger.fingerID) {
            f.down = false;
            f.control = Control::None;
            f.slider = Slider::None;
            if (g_edit_changed && !g_edit_reset) {
                SaveLayoutLocked(true);
                g_edit_tuned = false;
            } else if (g_edit_tuned) {
                SaveLayoutLocked(g_edit_had_custom);
                g_edit_tuned = false;
            }
        }
}

// SDL is the authority on which fingers are really down. A FINGER_UP can be lost (a system
// gesture, a surface change, a second DOWN for an id whose UP never arrived); asking SDL for
// the device's live list drops a slot whose finger is gone instead of holding its button until
// the next focus change. `keep` is the finger the event is about, which SDL may not list yet.
void ReconcileLocked(SDL_TouchID touch, SDL_FingerID keep) {
    if (touch == 0 || touch == SDL_MOUSE_TOUCHID) return;
    int count = 0;
    SDL_Finger** fingers = SDL_GetTouchFingers(touch, &count);
    if (!fingers) return;
    int dropped = 0;
    for (Finger& f : g_fingers) {
        if (!f.down || f.touch != touch || f.id == keep) continue;
        bool live = false;
        for (int i = 0; i < count; i++)
            if (fingers[i] && fingers[i]->id == f.id) {
                live = true;
                break;
            }
        if (live) continue;
        f.down = false;
        f.control = Control::None;
        f.slider = Slider::None;
        dropped++;
    }
    if (dropped > 0) {
        LOGR("touch: dropped %d stale finger(s) SDL no longer reports", dropped);
        // A slider drag that lost its UP never reached the finger-up save; write the tuning
        // now so a lost finger costs a drag, not the value the player had already chosen.
        if (g_edit_tuned) {
            SaveLayoutLocked(g_edit_changed ? true : g_edit_had_custom);
            g_edit_tuned = false;
        }
    }
}

}  // namespace

void HandleEvent(void* sdl_event) {
    SDL_Event& e = *static_cast<SDL_Event*>(sdl_event);

    // A focus, activity or surface change can swallow the matching FINGER_UP. Start from a
    // clean slate rather than trusting a finger list that may have lost an event; this is
    // also what makes a background/foreground cycle safe for the on-screen pad.
    switch (e.type) {
        case SDL_EVENT_FINGER_CANCELED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_HIDDEN:
        case SDL_EVENT_WINDOW_SHOWN:
        case SDL_EVENT_WINDOW_MINIMIZED:
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_FOREGROUND:
            ResetAll();
            return;
        default:
            break;
    }

    // The Android back gesture. It is the pad's own key, not a game input: the first press is
    // the menu button (a synthetic START), a second one asks the activity to quit.
    if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_AC_BACK && !e.key.repeat) {
        SystemBack();
        return;
    }

    if (e.type != SDL_EVENT_FINGER_DOWN && e.type != SDL_EVENT_FINGER_MOTION &&
        e.type != SDL_EVENT_FINGER_UP)
        return;
    std::lock_guard lock(g_lock);
    const float aspect = g_aspect.load(std::memory_order_relaxed);
    EnsureLayoutLocked(aspect);

    // A finger SDL no longer reports must not keep its button: a missed UP is the one thing
    // that used to leave a control pressed for the rest of the run.
    if (e.type == SDL_EVENT_FINGER_DOWN) ReconcileLocked(e.tfinger.touchID, e.tfinger.fingerID);
    else if (e.type == SDL_EVENT_FINGER_UP) ReconcileLocked(e.tfinger.touchID, 0);

    if (g_edit.load(std::memory_order_relaxed)) {
        HandleEditEvent(e, aspect);
        return;
    }

    if (e.type == SDL_EVENT_FINGER_DOWN) {
        Finger* f = Alloc(e.tfinger.fingerID);
        if (!f) return;
        f->id = e.tfinger.fingerID;
        f->touch = e.tfinger.touchID;
        f->x = e.tfinger.x;
        f->y = e.tfinger.y;
        f->down = true;
        f->grab_x = f->grab_y = 0.0f;
        // HOME and STATS are the host controls: they work whatever is on screen and their
        // finger never reaches the game. A press of HOME also drops every held game button,
        // so closing the panel cannot resume with Start still down.
        if (Inside(g_layout.home, f->x, f->y, aspect)) {
            ReleaseGameControls();
            f->control = Control::Home;
            g_gate.store(true, std::memory_order_relaxed);
            overlay::ToggleSettings();
        } else if (Inside(g_layout.stats, f->x, f->y, aspect)) {
            f->control = Control::Stats;
            overlay::TogglePerf();
        } else if (overlay::SettingsOpen() || g_gate.load(std::memory_order_relaxed)) {
            // The panel owns the screen, and just after it closes the gate is still shut.
            // Never bind a game control here: a finger that rests through the gate would
            // otherwise stay held when it opens (or keep the gate shut forever).
            f->control = Control::None;
        } else {
            f->control = HitControl(f->x, f->y, aspect);
        }
        return;
    }
    if (e.type == SDL_EVENT_FINGER_MOTION) {
        for (Finger& f : g_fingers)
            if (f.down && f.id == e.tfinger.fingerID) {
                f.x = e.tfinger.x;
                f.y = e.tfinger.y;
                // A finger dragged off the surface may never get its UP. Drop the binding but
                // keep the slot: the next real UP, or the SDL reconciliation, clears it.
                if (f.control != Control::Home && f.control != Control::Stats &&
                    (f.x < -0.02f || f.x > 1.02f || f.y < -0.02f || f.y > 1.02f))
                    f.control = Control::None;
            }
        return;
    }
    // UP: clear every slot with this id. Older builds could leave a duplicate, and one
    // missed UP is enough to hold a button down forever.
    for (Finger& f : g_fingers)
        if (f.down && f.id == e.tfinger.fingerID) {
            f.down = false;
            f.control = Control::None;
            f.slider = Slider::None;
        }
}

void ResetAll() {
    std::lock_guard lock(g_lock);
    ResetAllLocked();
}

void TapStart(uint32_t ms) {
    g_tap_start_until_ms.store(NowMs() + ms, std::memory_order_relaxed);
}

void SystemBack() {
    // A panel owns the gesture while it is up: closing it must never also open the game menu
    // underneath. The order matches the stack: the editor sits above the settings panel. The
    // performance overlay is a HUD, not a panel, so back does not spend itself closing it.
    if (EditMode()) {
        SetEditMode(false);
        return;
    }
    if (overlay::SettingsOpen()) {
        overlay::ToggleSettings();
        return;
    }
    if (!g_back_armed.load(std::memory_order_relaxed)) {
        // First back: the console's START, which opens the game menu. A 90 ms pulse is one or
        // two guest polls even at 15 fps, and it is released on its own.
        LOGI("touch: back opens the game menu");
        TapStart(90);
        g_back_armed.store(true, std::memory_order_relaxed);
        return;
    }
    // Second back, still in the menu: ask the activity for the exit prompt.
    LOGI("touch: back in the game menu asks to quit");
    app::platform::QuitGame();
}

void Apply(int port, input::Pad& pad) {
    if (port != 0) return;

    // A real controller owns the game input while it is connected, and Draw hides the pad. Do
    // not claim port 0 behind it, and reset the fingers when that changes so a button held at
    // the moment of plugging in cannot stay pressed under the hidden pad.
    if (input::GamepadConnected()) {
        std::lock_guard lock(g_lock);
        if (!g_gamepad) {
            g_gamepad = true;
            ResetAllLocked();
            LOGI("touch: controller connected, on-screen pad hidden");
        }
        return;
    }

    pad.connected = true;  // the on-screen pad is a port 0 controller

    std::lock_guard lock(g_lock);
    if (g_gamepad) {
        g_gamepad = false;
        ResetAllLocked();
        LOGI("touch: controller disconnected, on-screen pad shown");
    }
    const float aspect = g_aspect.load(std::memory_order_relaxed);
    const uint64_t now = NowMs();
    EnsureLayoutLocked(aspect);
    // The layout editor owns the screen: no game input at all, and no ReleaseGameControls
    // either, because that would unbind the finger the player is dragging.
    if (g_edit.load(std::memory_order_relaxed)) return;
    // The panel owns the screen while it is up. Keep the gate closed and make sure no game
    // button survives underneath it.
    if (overlay::SettingsOpen()) {
        g_gate.store(true, std::memory_order_relaxed);
        g_was_settings = true;
        ReleaseGameControls();
        return;
    }
    // The panel has just closed: whatever closed it is still a finger on the glass. Hold
    // every game input for a short settle time, then open even if a thumb is still resting
    // there. Gated fingers are never bound to a game control (HandleEvent), so waiting for
    // every finger to lift only turned one missed UP into permanently dead controls.
    if (g_was_settings) {
        g_was_settings = false;
        g_gate.store(true, std::memory_order_relaxed);
        g_gate_until_ms.store(now + 300, std::memory_order_relaxed);
        ReleaseGameControls();
    }
    if (g_gate.load(std::memory_order_relaxed)) {
        if (now < g_gate_until_ms.load(std::memory_order_relaxed)) return;
        g_gate.store(false, std::memory_order_relaxed);
    }

    float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
    if (Stick(Control::StickL, aspect, lx, ly)) MergeStick(lx, ly, pad.lx, pad.ly);
    if (Stick(Control::StickR, aspect, rx, ry)) MergeStick(rx, ry, pad.rx, pad.ry);

    uint16_t buttons = 0;
    if (Held(Control::DpadUp)) buttons |= 0x0001;
    if (Held(Control::DpadDown)) buttons |= 0x0002;
    if (Held(Control::DpadLeft)) buttons |= 0x0004;
    if (Held(Control::DpadRight)) buttons |= 0x0008;
    if (Held(Control::Start)) buttons |= 0x0010;
    if (Held(Control::Back)) buttons |= 0x0020;
    // The back gesture's synthetic START. It is a pulse, not a held button: once the window has
    // passed, the game sees the release on the next poll.
    const bool tap_start = now < g_tap_start_until_ms.load(std::memory_order_relaxed);
    if (tap_start) buttons |= 0x0010;
    pad.buttons = uint16_t(pad.buttons | buttons);

    uint8_t analog[8] = {};
    if (Held(Control::A)) Press(analog[0]);
    if (Held(Control::B)) Press(analog[1]);
    if (Held(Control::X)) Press(analog[2]);
    if (Held(Control::Y)) Press(analog[3]);
    if (Held(Control::Black)) Press(analog[4]);
    if (Held(Control::White)) Press(analog[5]);
    if (Held(Control::LT)) Press(analog[6]);
    if (Held(Control::RT)) Press(analog[7]);
    for (int i = 0; i < 8; i++)
        if (analog[i] > pad.analog[i]) pad.analog[i] = analog[i];

    // F2: anything that leaves the game menu disarms the quit prompt. A stick (with a deadzone,
    // so a resting real controller does not clear it), B, or START. A does not: it is the menu's
    // own "select", so the player can pick Resume and the next back still means quit. The
    // synthetic START is not counted, or arming would disarm itself on the same poll.
    if (g_back_armed.load(std::memory_order_relaxed)) {
        const int dead = 4000;
        const bool left_menu = pad.analog[1] != 0 || std::abs(int(pad.lx)) > dead ||
                               std::abs(int(pad.ly)) > dead || std::abs(int(pad.rx)) > dead ||
                               std::abs(int(pad.ry)) > dead || ((pad.buttons & 0x0010) && !tap_start);
        if (left_menu) g_back_armed.store(false, std::memory_order_relaxed);
    }
}

void Draw() {
    if (!ImGui::GetCurrentContext()) return;
    ImGuiIO& io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (w < 1.0f || h < 1.0f) return;
    g_aspect.store(w / h, std::memory_order_relaxed);

    std::lock_guard lock(g_lock);
    const float aspect = g_aspect.load(std::memory_order_relaxed);
    EnsureLayoutLocked(aspect);
    const bool edit = g_edit.load(std::memory_order_relaxed);
    // A connected controller hides the game half of the pad: the real pad is in the player's
    // hands. The layout editor always shows it, and HOME stays either way so the settings panel
    // is never out of reach.
    const bool hide_pad = input::GamepadConnected() && !edit;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float op = g_opacity;
    const ImU32 base = Fade(IM_COL32(18, 20, 28, 90), op);
    const ImU32 line = Fade(IM_COL32(255, 255, 255, 90), op);
    const ImU32 hot = Fade(IM_COL32(70, 170, 255, 150), op);
    const ImU32 text = Fade(IM_COL32(255, 255, 255, 190), op);
    const ImU32 host_idle = Fade(IM_COL32(18, 20, 28, 120), op);

    // The settings panel owns the screen while it is up; only the button that closes it stays.
    if (!overlay::SettingsOpen() && !hide_pad) {
        // sticks: outer ring plus a knob at the current deflection. In the editor the knob
        // stays centred: the finger is moving the whole ring, not steering.
        auto stick = [&](Control id, const Zone& z, const char* name) {
            Circle(dl, z, w, h, Held(id) ? hot : base, line, 2.0f);
            float x = 0.0f, y = 0.0f;
            const bool steering = !edit && Stick(id, aspect, x, y);
            const float r = EffR(z);
            const ImVec2 c((z.x + (steering ? x : 0.0f) * r / aspect) * w,
                           (z.y + (steering ? y : 0.0f) * r) * h);
            dl->AddCircleFilled(c, r * h * 0.42f,
                                steering || Held(id) ? hot : Fade(IM_COL32(255, 255, 255, 55), op), 24);
            if (!steering) Label(dl, z, w, h, name, text);
        };
        stick(Control::StickL, g_layout.stickL, "MOVE");
        stick(Control::StickR, g_layout.stickR, "CAM");

        struct Button {
            Control id;
            const Zone& z;
            const char* label;
        };
        const Button buttons[] = {
            {Control::DpadUp, g_layout.dpadUp, "^"}, {Control::DpadDown, g_layout.dpadDown, "v"},
            {Control::DpadLeft, g_layout.dpadLeft, "<"}, {Control::DpadRight, g_layout.dpadRight, ">"},
            {Control::A, g_layout.a, "A"}, {Control::B, g_layout.b, "B"},
            {Control::X, g_layout.x, "X"}, {Control::Y, g_layout.y, "Y"},
            {Control::Black, g_layout.black, "BLK"}, {Control::White, g_layout.white, "WHT"},
            {Control::Start, g_layout.start, "START"}, {Control::Back, g_layout.back, "BACK"},
            {Control::LT, g_layout.lt, "LT"}, {Control::RT, g_layout.rt, "RT"},
        };
        for (const Button& b : buttons) {
            const bool held = Held(b.id);
            Circle(dl, b.z, w, h, held ? hot : base, line, 1.5f);
            Label(dl, b.z, w, h, b.label, text);
        }

        if (edit) {
            // The editor's own controls, above the pad and out of the game's way. The chrome is
            // not faded by the pad's opacity: the player may have turned the pad down before
            // opening the editor, and RESET/DONE and the sliders must stay readable.
            const ImU32 chrome = IM_COL32(236, 242, 250, 235);
            const ImU32 edit_base = IM_COL32(18, 20, 28, 210);
            Circle(dl, kEditReset, w, h, edit_base, line, 1.5f);
            Label(dl, kEditReset, w, h, "RESET", chrome);
            Circle(dl, kEditDone, w, h, IM_COL32(40, 120, 210, 210), line, 1.5f);
            Label(dl, kEditDone, w, h, "DONE", chrome);

            ImFont* font = ImGui::GetFont();
            const float fs = ImGui::GetFontSize();
            if (font) {
                const char* hint = "Drag a control to move it, tap one to size it";
                const ImVec2 hs = font->CalcTextSizeA(fs * 0.85f, 1e9f, 0.0f, hint);
                dl->AddText(font, fs * 0.85f, ImVec2((w - hs.x) * 0.5f, h * 0.150f), chrome, hint);
            }

            // One row: name on the left, track in the middle, percentage and a 100% reset box on
            // the right. The same geometry is hit-tested in HandleEditEvent, in fractions of the
            // screen, so the drawing and the finger targets can never disagree.
            auto slider_row = [&](int row, const char* label, float value, float lo, float hi,
                                  bool enabled) {
                const float cy = kSliderRowY[row] * h;
                const float px0 = kSliderPanelX0 * w, px1 = kSliderPanelX1 * w;
                dl->AddRectFilled(ImVec2(px0, cy - fs * 0.78f), ImVec2(px1, cy + fs * 0.78f),
                                  IM_COL32(10, 12, 18, 205), fs * 0.55f);
                if (!font) return;
                dl->AddText(font, fs * 0.82f, ImVec2(px0 + fs * 0.45f, cy - fs * 0.42f), chrome, label);

                const float tx0 = kSliderX0 * w, tx1 = kSliderX1 * w;
                const float track = fs * 0.11f;
                dl->AddRectFilled(ImVec2(tx0, cy - track), ImVec2(tx1, cy + track),
                                  IM_COL32(255, 255, 255, 40), track);
                const float t = enabled ? std::clamp((value - lo) / (hi - lo), 0.0f, 1.0f) : 0.0f;
                const float knob = tx0 + (tx1 - tx0) * t;
                dl->AddRectFilled(ImVec2(tx0, cy - track), ImVec2(knob, cy + track),
                                  enabled ? IM_COL32(70, 170, 255, 230) : IM_COL32(120, 125, 135, 150),
                                  track);
                dl->AddCircleFilled(ImVec2(knob, cy), fs * 0.34f,
                                    enabled ? IM_COL32(235, 245, 255, 255) : IM_COL32(150, 155, 165, 190),
                                    20);

                char pct[16];
                std::snprintf(pct, sizeof pct, "%d%%", int(std::lround(value * 100.0f)));
                const ImVec2 ps = font->CalcTextSizeA(fs * 0.78f, 1e9f, 0.0f, pct);
                dl->AddText(font, fs * 0.78f,
                            ImVec2(kSliderResetX0 * w - fs * 0.35f - ps.x, cy - ps.y * 0.5f), chrome, pct);

                const ImVec2 r0(kSliderResetX0 * w, cy - fs * 0.55f);
                const ImVec2 r1(kSliderResetX1 * w, cy + fs * 0.55f);
                dl->AddRectFilled(r0, r1, IM_COL32(255, 255, 255, 22), fs * 0.30f);
                dl->AddRect(r0, r1, IM_COL32(255, 255, 255, 75), fs * 0.30f, 0, 1.0f);
                const char* reset = "100%";
                const ImVec2 rs = font->CalcTextSizeA(fs * 0.66f, 1e9f, 0.0f, reset);
                dl->AddText(font, fs * 0.66f,
                            ImVec2((r0.x + r1.x) * 0.5f - rs.x * 0.5f, cy - rs.y * 0.5f), chrome, reset);
            };

            slider_row(0, "SIZE", g_all_scale, kAllMin, kAllMax, true);
            slider_row(1, "OPACITY", g_opacity, kOpacityMin, kOpacityMax, true);
            if (g_edit_sel >= 0 && g_edit_sel < kSlotCount) {
                const Zone& z = g_layout.*(kSlots[g_edit_sel].member);
                slider_row(2, kSlots[g_edit_sel].label, z.scale, kSlotMin, kSlotMax, true);
            } else if (font) {
                const char* hint = "Tap a control to size it";
                dl->AddText(font, fs * 0.78f,
                            ImVec2(kSliderPanelX0 * w + fs * 0.45f, kSliderRowY[2] * h - fs * 0.40f),
                            chrome, hint);
            }
        }
    }

    // the host controls: HOME opens/closes the settings panel (the desktop F1), STATS the
    // performance panel (F2). Both stay reachable while the settings panel is up.
    Circle(dl, g_layout.home, w, h,
           Held(Control::Home) || overlay::SettingsOpen() ? hot : host_idle, line, 1.5f);
    Label(dl, g_layout.home, w, h, "HOME", text);
    if (!hide_pad) {
        Circle(dl, g_layout.stats, w, h,
               Held(Control::Stats) || overlay::PerfOpen() ? hot : host_idle, line, 1.5f);
        Label(dl, g_layout.stats, w, h, "STATS", text);
    }
}

void SetEditMode(bool on) {
    std::lock_guard lock(g_lock);
    EnsureLayoutLocked(g_aspect.load(std::memory_order_relaxed));
    SetEditModeLocked(on, g_aspect.load(std::memory_order_relaxed));
}

bool EditMode() { return g_edit.load(std::memory_order_relaxed); }

bool LayoutCustomized() {
    std::lock_guard lock(g_lock);
    EnsureLayoutLocked(g_aspect.load(std::memory_order_relaxed));
    return g_custom;
}

void ResetLayout() {
    std::lock_guard lock(g_lock);
    const float aspect = g_aspect.load(std::memory_order_relaxed);
    EnsureLayoutLocked(aspect);
    ResetLayoutLocked(aspect);
}

float AllScale() {
    std::lock_guard lock(g_lock);
    return g_all_scale;
}

void SetAllScale(float scale) {
    std::lock_guard lock(g_lock);
    g_all_scale = std::clamp(scale, kAllMin, kAllMax);
}

float Opacity() {
    std::lock_guard lock(g_lock);
    return g_opacity;
}

void SetOpacity(float opacity) {
    std::lock_guard lock(g_lock);
    g_opacity = std::clamp(opacity, kOpacityMin, kOpacityMax);
}

int SlotCount() { return kSlotCount; }

const char* SlotId(int index) {
    return index >= 0 && index < kSlotCount ? kSlots[index].name : "";
}

const char* SlotLabel(int index) {
    return index >= 0 && index < kSlotCount ? kSlots[index].label : "";
}

float SlotScale(int index) {
    if (index < 0 || index >= kSlotCount) return 1.0f;
    std::lock_guard lock(g_lock);
    EnsureLayoutLocked(g_aspect.load(std::memory_order_relaxed));
    return (g_layout.*(kSlots[index].member)).scale;
}

void SetSlotScale(int index, float scale) {
    if (index < 0 || index >= kSlotCount) return;
    std::lock_guard lock(g_lock);
    EnsureLayoutLocked(g_aspect.load(std::memory_order_relaxed));
    (g_layout.*(kSlots[index].member)).scale = std::clamp(scale, kSlotMin, kSlotMax);
}

void ResetSlotScale(int index) {
    if (index < 0 || index >= kSlotCount) return;
    std::lock_guard lock(g_lock);
    EnsureLayoutLocked(g_aspect.load(std::memory_order_relaxed));
    (g_layout.*(kSlots[index].member)).scale = 1.0f;
}

void SaveTuning() {
    std::lock_guard lock(g_lock);
    EnsureLayoutLocked(g_aspect.load(std::memory_order_relaxed));
    SaveLayoutLocked(g_custom);
}

}  // namespace touch

#else

#include "common/input_touch.h"

namespace touch {
void HandleEvent(void*) {}
void Apply(int, input::Pad&) {}
void Draw() {}
void SetEditMode(bool) {}
bool EditMode() { return false; }
bool LayoutCustomized() { return false; }
void ResetLayout() {}
void SystemBack() {}
void TapStart(uint32_t) {}
float AllScale() { return 1.0f; }
void SetAllScale(float) {}
float Opacity() { return 1.0f; }
void SetOpacity(float) {}
int SlotCount() { return 0; }
const char* SlotId(int) { return ""; }
const char* SlotLabel(int) { return ""; }
float SlotScale(int) { return 1.0f; }
void SetSlotScale(int, float) {}
void ResetSlotScale(int) {}
void SaveTuning() {}
}  // namespace touch

#endif
