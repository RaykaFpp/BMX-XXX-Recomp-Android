#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace input {
struct Pad;
}

// the host side: window, settings
namespace app {

// One presentation rate for this port: the frame-rate cap setting and its "Unlimited" option are
// gone. A named constant keeps pacing, dynamic resolution and the diagnostic log in step.
constexpr uint32_t kFixedFps = 60;

enum class DisplayMode : uint32_t { Fullscreen, Borderless, Windowed };

struct Settings {
    DisplayMode display_mode = DisplayMode::Borderless;
    uint32_t width = 0, height = 0;  // 0 is the desktop mode
    uint32_t render_percent = 100;   // custom render scale, of the output height
    // A fixed internal render height (720 = 720p) instead of a percentage. 0 means Native:
    // the output's own height. Android starts at 720p, which is the point where the heavy
    // scenes hold 60 fps on the phones this port targets; desktop keeps Native.
#if defined(__ANDROID__)
    uint32_t render_height = 720;
#else
    uint32_t render_height = 0;
#endif
    // True when the player picked Custom: render_percent is the scale and render_height is
    // ignored. False means the fixed height above (0 = Native).
    bool resolution_custom = false;
    // Off by default: the render scale above is exact. On: the backend lowers it toward 75%
    // of the chosen resolution while the GPU is the limit of the frame, and raises it back
    // when there is room, so a heavy scene keeps its frame rate at a slightly softer picture
    // instead of stuttering.
    bool dynamic_resolution = false;
#if defined(__ANDROID__)
    // FIFO present on a phone makes every frame wait for a vblank; MAILBOX lets a frame that is
    // ready go out immediately, which matters far more than tearing on a touch screen.
    bool vsync = false;
#else
    bool vsync = true;
#endif
    uint32_t aniso = 0;              // 0 as the game asks
    bool shadows = true;             // shadow-map compare; off keeps the lighting and drops the shadows
    uint32_t texture_quality = 0;    // 0 full mips, 1 half, 2 quarter: clamps the sampler's max LOD
    // Present-pass anti-aliasing: 0 off, 1 FXAA. A phone screen is small and the picture is
    // upscaled from the console's frame, so the title's unfiltered edges read as pixel steps.
#if defined(__ANDROID__)
    uint32_t aa = 1;
#else
    uint32_t aa = 0;
#endif
    // Shadow maps and offscreen render targets: 0 Auto keeps them at the guest's own size (the
    // console drew them there), 1 Full scales them with the frame. Auto is the large GPU saving
    // at Native, where the render scale would otherwise multiply every shadow map by 2-4x.
#if defined(__ANDROID__)
    uint32_t effect_resolution = 0;
#else
    uint32_t effect_resolution = 1;
#endif
    // Diagnostics that double as A/B switches for a visual defect report:
    // - force_bc_off decodes BC1/2/3 to BGRA8 even when the GPU advertises BC, so a phone
    //   that shows texture boxes on its native BC path can be compared against the decode.
    // - full_clear makes a D3D8 Clear with no rects clear the whole target, as the console's
    //   Clear ignores the viewport and scissor. Off (the default since v1.5.1) restores the
    //   viewport-sized clear v1.4.1 did: it costs less and A/B tests showed it does not
    //   change the black conversation backdrop either way, so it stays a switch.
    bool force_bc_off = false;
    bool full_clear = false;
    // Fast surface locks: when the title locks a surface it already drew this frame, hand it
    // the previous finished copy instead of waiting for the whole GPU frame. On is the
    // default because the stall halved the frame rate while a conversation captured its
    // backdrop; off restores a blocking read-back for every lock.
    bool fast_locks = true;
    // the shape the frame is drawn and shown at: auto is the real output aspect, else 4:3, 16:9, 16:10, 21:9 or 32:9
    std::string aspect_ratio = "auto";
    bool ultrawide = true;  // false: the frame stays 16:9 and every number below is exactly what it was
    std::string join_ip;                   // co-op: a host past the LAN the system link search also asks
    // HDR output (gpu/d3d12.cpp): off never, auto when the window's display is in HDR in Windows, on always
    std::string hdr = "off";
    uint32_t hdr_paper_white = 200;  // nits the game's white is shown at in HDR
    uint32_t hdr_peak = 0;           // nits nothing goes past in HDR, 0 the display's own maximum
    // performance overlay (overlay.cpp): the compact FPS / CPU / GPU panel
#if defined(__ANDROID__)
    bool show_perf = true;  // on by default on a phone, where the numbers are the point
    // 0 = Simple (one row: FPS, CPU, GPU, RAM), 1 = Advanced (the full panel with the graph).
    // A phone starts on the one row; a desktop keeps the detailed panel it has always had.
    uint32_t perf_style = 0;
#else
    bool show_perf = false;
    uint32_t perf_style = 1;
#endif
    // performance overlay text size, in percent of the compact default (100 = as shipped).
    // The panel used to follow the settings panel's phone-density scale, which made a single
    // row three times taller than it needed to be; this is its own, smaller scale.
    float perf_scale = 100.0f;
    // The built-in cheat flags (overlay.cpp): one bit per entry in its table. The game's own
    // settings object is rebuilt every launch, so this is what the panel re-applies.
    uint64_t cheat_mask = 0;
};

// the real time between two presents, measured at D3DDevice_Swap (d3d8.cpp). The game hook
// turns this into the frame step the guest receives, so the game keeps its speed if a frame is late.
void SetFrameElapsed(float seconds);
float FrameElapsed();

// the last frame step the game was given (hooks.cpp), for the overlay's game-speed readout
void SetGameDt(float seconds);
float GameDt();

Settings& Get();
void Load();
void Save();
void LogSettings();  // every setting, as the settings file has them
void LogSystem();    // the machine and the settings, at a run's start
void ApplyDisplay();  // any thread
struct Mode {
    uint32_t width, height;
};
Mode Desktop();
Mode Output();
float RenderScale(uint32_t guest_height);
// The frame target's scale per axis. Native (render_height 0, not Custom) matches the output's
// own pixel grid: x = output width / guest width, y = output height / guest height, so a 2400
// wide phone renders 2400 wide instead of a 1440 wide 4:3 target stretched across the screen.
// Every fixed height and Custom keep the same scale on both axes.
struct RenderScales {
    float x, y;
};
RenderScales RenderScaleXY(uint32_t guest_width, uint32_t guest_height);
// Dynamic resolution (the backend's controller): how much of the chosen resolution to use
// right now, 75 to 100 percent. 0 means "no adjustment, use the full base". EffectiveRenderPercent()
// folds the base (render_height or render_percent) and this together for the overlay.
void SetDynamicRenderPercent(uint32_t percent);
uint32_t DynamicRenderPercent();
uint32_t EffectiveRenderPercent();
// the output is 3:2 or wider: the console reports a widescreen TV and the frame is shown 16:9, else 4:3 as on a 4:3 TV
bool Widescreen();
// how much wider than 16:9 the frame is rendered, 1 to 4; exactly 1 when ultrawide is off, the output is not
// widescreen, or the chosen aspect is no wider than 16:9. widening moves the viewport offset, never its scale,
// so the extra width is extra world at the sides: Hor+ at an unchanged vertical field of view
float AspectWiden();
// the aspect the frame is presented at: the widened 16:9 on a widescreen output, else 4:3
float TargetAspect();

// HDR output: the settings read each present, so a change shows at once without app::ApplyDisplay
enum class HdrMode { Off, Auto, On };
HdrMode HdrWanted();        // the setting, parsed: anything but "auto" and "on" is off
uint32_t PaperWhiteNits();  // the setting, clamped to 80-480 nits, the range Windows offers SDR content in HDR
uint32_t PeakNits();        // the setting, 0 means the display decides, else clamped to 80-10000 nits
// set by the renderer each time the swap chain is made or the window's display changes, read by the UI
struct HdrStatus {
    bool active;                // the swap chain is FP16 scRGB
    bool display_capable;       // the window's display is in HDR in Windows: DXGI reports it in PQ
    uint32_t display_max_nits;  // that display's peak as it reports it, also when HDR is off; 0 unknown
    // never null, lowercase without a full stop: why HDR is off, or, active on a display Windows runs in SDR, why
    // the picture stays at SDR brightness; "" when active on an HDR display
    const char* why;
};
HdrStatus Hdr();
void SetHdr(const HdrStatus&);

std::filesystem::path ExeDir();
// the game in assets (game_files.cpp): its folder and this executable's xbe, from the extracted files or a disc
// image (.iso), which it mounts as D:; false after telling the player what is missing
struct GameFiles {
    std::filesystem::path dir;
    std::vector<uint8_t> xbe;
};
bool FindGame(GameFiles& game);
int Instance();  // --instance N on the command line, 0 without: a second copy on this PC for system link tests
void* Window();  // HWND
// boot splash: GameInfo::splash .bmp or .png beside the exe, up before the game window
bool OpenSplash();        // window thread, at launch; false without one, and the game window opens at once
void SplashFirstFrame();  // the game's first Swap: waits out the splash's minimum, then opens the game window
void CloseSplash();       // window thread
void OpenGameWindow(bool apply = true);  // any thread but the window thread's; returns once the window is up
// relaunched: the previous instance keeps its window up until this one has shown its first frames (handover.cpp)
bool StartHandover();   // window thread, at launch; true: the game window starts hidden
bool HandingOver();
void FinishHandover();  // any thread but the window thread's: opens the game window, lets the old instance go

// held around ImGui: the window thread's messages and the renderer's frame
std::recursive_mutex& UiLock();

// what the game repo defines once
struct Option {  // a setting in the settings file, flag or value
    const char* key;
    bool* flag;
    uint32_t* value;
};
struct GameInfo {
    const wchar_t* title;        // window and splash
    const wchar_t* short_title;  // message boxes
    const wchar_t* name;         // window classes, crash dumps, handover event
    const char* log;             // log prefix
    const char* version;         // public build label shown in the panel and the log
    const char* settings;        // settings file beside the exe
    const wchar_t* splash;       // .bmp or .png beside the exe
    const wchar_t* missing;      // message when neither the game files nor a disc image are found
    std::vector<std::pair<const char*, const char*>> images;  // xbe file name, executable name
    std::vector<Option> options;
    // the settings file's toml::table, for what options cannot hold
    void (*load)(const void* table);
    void (*save)(void* table);
    void (*init)();                // after the settings load, before the window and boot
    void (*loaded)();              // image in memory, before its entry runs
    void (*window)(void* hwnd);    // the game window is up, before boot
    // Right after ImGui::CreateContext and before the backend builds the font atlas: the one
    // place a game may add its own font (Android's watermark, v1.5.6).
    void (*fonts)();
    // window thread, each message after ImGui's; true returns result instead of the host's handling
    bool (*message)(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
    // SDL host only: every SDL_Event on the window thread, after ImGui's. The event pointer is
    // only valid for the call. Android's touch overlay reads finger events here (input_touch.cpp).
    void (*event)(void* sdl_event);
    void (*ui)(double fps);        // each frame inside the ImGui frame, UiLock held
    void (*pad)(int port, input::Pad& pad);  // a polled pad before the game gets it
    void (*rumble)(int port, uint16_t& left, uint16_t& right);
    // The rows of the console's frame that hold picture. A TV overscanned the 480-line signal, so a
    // title could draw a shorter picture inside the frame and no console ever showed the dead rows;
    // a PC window has no overscan and shows them as black bars at the top and bottom. The host
    // presents these rows alone, scaled to the output. Height 0 presents the whole frame.
    uint32_t picture_top = 0, picture_height = 0;
    // The overlay's cheat switches write bytes into one guest settings object. cheat_object is
    // that object's address and cheat_ready the offset of its hash table pointer (non-zero once
    // the object is built); 0 disables the cheat page for an image whose object is unknown.
    uint32_t cheat_object = 0, cheat_ready = 0;
};
extern const GameInfo kGame;

// sleeps out the rest of the frame for the fps cap
void Pace();

}  // namespace app
