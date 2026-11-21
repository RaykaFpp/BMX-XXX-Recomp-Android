#pragma once

// A sampling profiler for the recompiled guest code. It signals every thread at ~100 Hz,
// records the host program counter in the handler, and maps it back to the nearest
// recompiled guest entry (X86FuncMappings) in a background thread. The top guest
// addresses are logged every ten seconds, which is what tells a hotspot in one or two
// game functions apart from time spread across the whole emulator.
namespace guestprof {

void Start();  // once, after the image is in memory; BMX3X_NO_PROFILE disables it

}  // namespace guestprof
