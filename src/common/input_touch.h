#pragma once

#include <cstdint>

namespace input {
struct Pad;
}

// On-screen Xbox pad for Android, drawn with ImGui and fed from raw SDL finger events.
// The game only reads a console pad, so this is a third source beside a real controller
// (core/input.cpp) and the keyboard/mouse layer (input_kbm.cpp).
//
// Threading: HandleEvent runs on the window thread (app::GameInfo::event); Apply runs on
// whatever guest thread polls the pad; Draw runs on the render thread inside the ImGui
// frame. All three share one mutex-protected snapshot of the fingers.
namespace touch {

// app::GameInfo::event: every SDL event on the window thread. Only finger events and the
// settings button matter here.
void HandleEvent(void* sdl_event);

// The Android back gesture, from the activity's onBackPressed through KEYCODE_BACK. Closes the
// layout editor or the settings panel when one is up; otherwise the first press is a synthetic
// START (the game menu) and a second one asks the activity to quit. The performance overlay is a
// HUD, not a panel, so back does not spend itself closing it.
void SystemBack();
// Hold START for this many milliseconds without a finger, for SystemBack.
void TapStart(uint32_t ms);

// app::GameInfo::pad: merges the held on-screen controls into port 0. Inert while the
// settings panel owns the screen.
void Apply(int port, input::Pad& pad);

// Forget every finger and open the pad gate. The window thread calls this when the
// activity, its surface or the focus goes away: SDL may never deliver the matching
// FINGER_UP, and a stale slot would hold a button (or keep the gate shut) for good.
void ResetAll();

// app::GameInfo::ui: draws the pad. Called from overlay::Draw before its early return.
void Draw();

// Layout editor: the settings panel opens it, then the player drags any control to where
// their thumb rests. The layout is written to touch_layout.txt beside settings.toml. While
// the editor is open the pad feeds no game input. SetEditMode(false) (the DONE control) also
// closes the editor's short input gate.
void SetEditMode(bool on);
bool EditMode();
// True when the live layout came from touch_layout.txt rather than the built-in default.
bool LayoutCustomized();
// Restore the built-in default layout, every size and the opacity, and remove touch_layout.txt.
void ResetLayout();

// ---- size and opacity (v1.5.6) ---------------------------------------------------------------
// One multiplier for every control and one per control, plus a single opacity for the pad. The
// layout editor's sliders (below RESET/DONE) drive these; they are not rows in the settings
// panel. They live in the same touch_layout.txt as the positions and are independent of them:
// tuning alone never freezes the positions, so the default pad still follows the screen's aspect.
float AllScale();                 // 0.6 - 1.6, 1 = as designed
void SetAllScale(float scale);
float Opacity();                  // 0.25 - 1.0
void SetOpacity(float opacity);
int SlotCount();                  // the controls a per-button size can be set on
const char* SlotId(int index);    // stable id written to the file ("a", "dpad_up", ...)
const char* SlotLabel(int index); // what the editor calls it ("A", "D-pad up", ...)
float SlotScale(int index);       // 0.5 - 2.0
void SetSlotScale(int index, float scale);
void ResetSlotScale(int index);   // back to 1.0
// Write the size and opacity lines (and the positions, when the layout is custom) now.
void SaveTuning();

}  // namespace touch
