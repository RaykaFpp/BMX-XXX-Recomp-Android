#pragma once

// the in-game overlay: F1 settings, F2 performance (overlay.cpp)
namespace overlay {

// The public build label and the attribution the player sees. Each image carries its own
// label in app::kGame.version; kVersion is only the fallback for an image that leaves it null.
inline constexpr const char* kVersion = "v1.5.6";
inline constexpr const char* kCopyright = "By RaykaFpp (KopexInd)";

// app::GameInfo::ui: the render thread, each frame inside the ImGui frame, app::UiLock held
void Draw(double fps);

// app::GameInfo::fonts: once, right after ImGui::CreateContext and before the backend builds the
// font atlas. Adds the attribution's face; a missing file falls back to the built-in font.
void LoadFonts();

// any thread: the settings panel is up, so the overlay owns the keyboard and the mouse and the
// keyboard-to-pad layer (input_kbm.cpp) must keep its hands off them
bool SettingsOpen();

// any thread: ask the render thread to open or close the settings panel on its next frame, the
// same toggle F1 performs. Android's on-screen HOME button calls this from the window thread,
// where touching ImGui state directly would race the frame.
void ToggleSettings();

// the performance panel is up (Android's STATS button shows its own state with this)
bool PerfOpen();
// any thread: toggle the performance panel, the same toggle F2 and the STATS button perform
void TogglePerf();

}  // namespace overlay
