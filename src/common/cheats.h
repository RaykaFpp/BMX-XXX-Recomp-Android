#pragma once

#include "core/input.h"

// Host-side cheats for BMX XXX. The speed switches scale the frame step the game hook hands to
// the guest (src/game/hooks.cpp). The game cheats below write the very fields the title's own
// cheat-code handler writes: the table at guest 0x215510 maps each code string to an action mask
// and an index, and the handler at 0x8E934 applies them. Nothing here guesses an address.
//
// The switches live in app::Settings::cheat_mask and are saved with the other panel settings:
//   bits 0-2  speed selection (kHalfSpeed, kDoubleSpeed, kFreeze)
//   bit  3   unlock everything (the title's "XXX RATED CHEAT", action mask 0x0F, index 0xFF)
//   bits 4-11 the action-mask-0x10 gameplay cheats, one per code index 0-7
namespace cheats {

enum Code : int {
    kNormal = -1,
    kHalfSpeed = 0,
    kDoubleSpeed = 1,
    kFreeze = 2,
};

// The six 0x10-mask cheat codes, in the order the guest table lists them.
enum GameCheat : int {
    kGhostControl = 0,   // GHOSTCONTROL
    kHeavyPetting = 1,   // HEAVYPETTING
    kParabolic = 2,      // PARABOLIC
    kFluffyBunny = 4,    // FLUFFYBUNNY
    kMakeMeAngry = 5,    // MAKEMEANGRY
    kBulletProof = 7,    // BULLETPOINT
};

// any thread: multiplier applied to the real frame step by the game hook
float SpeedMultiplier();

// any thread: whether this switch is currently selected
bool On(Code c);

// render thread: select one speed switch (kNormal clears them all), updating the saved mask at once
void Set(Code c);

// any thread: state of the persisted game cheats
bool UnlockAllOn();
bool GameCheatOn(GameCheat c);

// render thread: flip a persisted game cheat, returns the new state
bool ToggleUnlockAll();
bool ToggleGameCheat(GameCheat c);

// guest thread: re-apply the enabled game cheats each frame so level restarts cannot undo them.
// Runs on every clock tick, including menus where the guest's own UI reads these fields. Safe before
// boot (no guest memory yet) and while the panel is open. Returns true when fields were written.
bool ApplyGuest();

// app::GameInfo::pad: no guest pad sequence is synthesised, so this stays a no-op
void Pad(int port, input::Pad& pad);

}  // namespace cheats
