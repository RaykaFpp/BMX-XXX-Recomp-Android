#include "app/app.h"
#include "common/cheats.h"
#include "common/guest_profiler.h"
#include "common/input_kbm.h"
#include "common/input_touch.h"
#include "common/overlay.h"
#include "common/pad_script.h"

namespace {

// Every polled pad: the scripted pad first (pad_script.cpp), the keyboard and mouse on
// desktop (input_kbm.cpp), this title's inert cheat sequences (cheats.cpp), then the
// on-screen pad on Android (input_touch.cpp). All of them only add to a real controller.
void PadHook(int port, input::Pad& pad) {
    padscript::Apply(port, pad);
#if !defined(__ANDROID__)
    // Android synthesises mouse events from the first finger, which would turn every tap on
    // the on-screen pad into a left click (A) as well. The touch layer is the input there.
    kbm::Apply(port, pad);
#endif
    cheats::Pad(port, pad);
    touch::Apply(port, pad);
}

}  // namespace

// The runtime contract. Field order follows app::GameInfo in sdk/runtime/app/app.h.
// The image is BMX XXX (original Xbox, USA): title id 0x4143000E, entry 0x11C8A4,
// XDK 5028, SHA-1 666619b4b103b41c33f66d07ed4ee9245e2df934 (docs/xbe-analysis.md).
const app::GameInfo app::kGame = {
    .title = L"BMX XXX",                     // window and splash
    .short_title = L"BMX XXX",               // message boxes
    .name = L"BMX3X",                        // data folder, crash dumps, handover
    .log = "bmx",                            // logs/<prefix>.log
    .version = "v1.0.0",                     // panel footer and the first log line
    .settings = "settings.toml",
    .splash = L"splash",
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its DATA and movies folders beside it.",
    .images = {{"default.xbe", "BMX3X"}},
    .options = {},                           // BMX XXX's own cheats are not mapped yet
    .load = nullptr,
    .save = nullptr,
    .init = nullptr,
    .loaded = &guestprof::Start,             // guest sampling profiler
    .window = nullptr,
    .fonts = &overlay::LoadFonts,            // Montserrat for the attribution, before the atlas
#if defined(_WIN32)
    .message = &kbm::Message,
#else
    .message = nullptr,
#endif
#if defined(__ANDROID__)
    .event = &touch::HandleEvent,            // raw finger events feed the on-screen pad
#else
    .event = nullptr,
#endif
    .ui = &overlay::Draw,                    // ImGui: F1 settings, F2 performance
    .pad = &PadHook,
    .rumble = nullptr,
    // The whole 640x480 frame is presented: this title's overscan rows are not mapped yet.
    .picture_top = 0,
    .picture_height = 0,
    .cheat_object = 0,                       // no guest cheat object verified yet
    .cheat_ready = 0,
};
