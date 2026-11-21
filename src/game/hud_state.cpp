// What the modern HUD reads out of the game (common/hud.h, drawn in hud_draw.cpp).
//
// BMX XXX's HUD object, motive fields and clock have not been mapped, so Read and ReadChat report
// "nothing on screen" and the overlay draws nothing: hud::g_enabled (hud_draw.cpp) still owns the
// setting, and the panel still shows it. Reading an address from another title would fault the
// host or, worse, draw plausible nonsense.
//
// What goes here once the mapping exists: the HUD object pointer and the per-frame refresh of its
// cached values, the dialogue box reader, and any clip suppression that keeps the game's own HUD
// from drawing over the host one. See docs/xbe-analysis.md.
#include "common/hud.h"

namespace hud {

bool Read(State&) { return false; }

bool ReadChat(Chat&) { return false; }

}  // namespace hud
