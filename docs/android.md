# Android port

The Android target runs the same recompiled game and the same Vulkan renderer as the
Linux build. The host layer is `sdk/runtime/app/main_sdl.cpp` with SDL3 linked
statically into `libmain.so`; the APK is only the Java activity, the SDL Java
classes, resources and that library. Nothing from your disc is packaged.

## Status

| Item | State |
| --- | --- |
| Android CMake target (`arm64-v8a`, API 28, NDK r27+) | builds `libmain.so` |
| Java activity, manifest, Gradle project | assembles a debug APK |
| Native link (all runtime, SDL3, glslang, ImGui objects) | checked with synthetic guest code |
| Touch gamepad, lifecycle, surface recreation | implemented |
| On-device run | **not verified in this repository's CI** — needs your disc and a phone/tablet |

The port cannot be end-to-end tested here: this tree contains no game code and no
assets, and the build intentionally refuses to run without your own legally acquired
USA Xbox disc. The compile, link and APK packaging steps are reproducible; the first
real boot has to happen on a device with the game files below.

## Requirements

- An Android device with **arm64-v8a** and **Vulkan 1.0** (Android 9 / API 28 or newer).
  The manifest marks Vulkan as required; there is no GLES or software fallback.
- A 64-bit ARM build machine or a normal x86-64 one, with:
  - Android SDK: platform 35, build-tools 35.0.0, platform-tools
  - Android NDK **r27 or newer** (`ANDROID_NDK_HOME`)
  - CMake 3.25+, Ninja, JDK 17, Python 3 (SPIRV-Tools generates its tables at build time)
- Your own **USA Xbox release of The Sims 2**. The build is pinned to
  `default.xbe` SHA-1 `16f9e41ce26c315a758f25d43ba1fa9d3809d1ad` (see the table in the
  top-level README). Other regions/revisions need their own recompiler analysis.

## Game files

The APK never contains game data. At run time the game lives in one outer folder
named **`Sims2`** at the root of shared storage, so a normal file manager can see and
manage it:

```
/storage/emulated/0/Sims2
```

The extracted tree can be laid out either way:

```
# assets folder (same shape as the desktop build)
Sims2/assets/default.xbe
Sims2/assets/DATA/...
Sims2/assets/movies/...

# or flat: default.xbe, DATA/ and movies/ directly in Sims2
Sims2/default.xbe
Sims2/DATA/...
Sims2/movies/...
```

A whole-disc image (ISO / XISO) in `Sims2/assets/` works too. On Android 11+ the app
asks for **All files access** so it can write this folder; Android 9/10 use the legacy
read/write permission. The first launch after the grant moves anything left in the old
app-specific folder (`Android/data/com.sims2.recomp/files`) into `Sims2`, then
restarts itself.

An SD card works as well: put the game in `<SD card>/Sims2` (for example
`/storage/1A2B-3C4D/Sims2`). If that folder already contains the game, it is used
automatically. To force a particular path, write it into the one-line `root.txt` in
the app-specific folder; the next launch uses it.

```
# primary storage
adb push assets /sdcard/Sims2/

# or flat
adb push assets/default.xbe assets/DATA assets/movies /sdcard/Sims2/

# or an SD card (path from `adb shell ls /storage`)
adb push assets /storage/1A2B-3C4D/Sims2/
```

`/sdcard` is a symlink for `/storage/emulated/0` on every current device. If `adb`
is not available, copy the same folders with any file manager that has all-files
access.

The build machine also needs the XBE for recompilation. Put it (or the image) in the
repository's `assets/` folder exactly as for the desktop builds; `android/build.sh`
stops with an explanatory message if it is missing.

## Build

```sh
export ANDROID_NDK_HOME=$HOME/Android/Sdk/ndk/27.2.12479018
export ANDROID_HOME=$HOME/Android/Sdk
./android/build.sh                 # libmain.so + debug APK
./android/build.sh --release       # libmain.so + signed release APK
./android/build.sh --abi x86_64    # optional emulator build
./android/build.sh --no-gradle     # native library only
./android/build.sh --install       # adb install -r after building
```

The script:

1. builds the host recompiler (`xbe_recomp`, `xbe_symbols`) for the build machine,
2. configures CMake with the NDK toolchain and builds `libmain.so`,
3. copies it to `android/app/src/main/jniLibs/<abi>/` and runs Gradle.

The APK lands at `android/app/build/outputs/apk/debug/app-debug.apk`, or
`android/app/build/outputs/apk/release/app-release.apk` with `--release`. The native
build is deliberately outside Gradle: the same CMake project serves Linux, Windows
and Android, and a failed recompile reports its own error.

Release signing reads `android/keystore.properties` (git-ignored), which points at a
keystore outside version control. Without that file the release build is unsigned;
never commit the keystore or its passwords.

The first configure fetches and builds SDL3, glslang, SPIRV-Tools and SPIRV-Headers
from source; SPIRV-Tools alone is a few hundred files, so the first native build is
noticeably slower than later ones. glslang's HLSL output has to pass through
spirv-opt before Vulkan accepts it, which is why the optimizer is built in rather
than disabled.

If the SDK's Android changes are not already in your `sdk/` checkout (it is a
submodule), apply them first:

```sh
./android/apply-sdk-patches.sh          # apply
./android/apply-sdk-patches.sh --check  # dry run on a clean checkout
```

The patch covers the portable CPU paths, the SDL host, Vulkan surface lifecycle,
BC texture fallback, memfd, and the Android CMake target. The Android-only game code
(`src/common/input_touch.*`, `android/`) is in this repository.

## The Sims 2: Bustin' Out

Bustin' Out is a second image on the same runtime, built as its own application so it
can be installed beside The Sims 2 instead of replacing it:

| | The Sims 2 | Bustin' Out |
| --- | --- | --- |
| Package | `com.sims2.recomp` | `com.sims2.bustinout` |
| Data folder | `Sims2` | `Sims2BustinOut` |
| XBE in `assets/` | `default.xbe` | `Bustin-default.xbe` |
| Native library | `libmain.so` | `libmain-bustinout.so` |
| Build script | `android/build.sh` | `android/build-bustinout.sh` |
| APK | `android/app/build/outputs/apk/release/app-release.apk` | `android/bustinout/build/outputs/apk/release/bustinout-release.apk` |

The build script stops with an explanatory message when `assets/Bustin-default.xbe` is
missing, and packages nothing from `assets/`; at run time the game expects the XBE and
its `DATA/` and `movies/` folders in `Sims2BustinOut`, with the same layout rules as
`Sims2` above (flat, or inside an `assets/` folder, primary storage or SD card). The
two applications share the SDL Java glue in `android/shared/java` and the same release
keystore, so they can be signed and updated independently.

```sh
./android/build-bustinout.sh --release
adb push assets/Bustin-default.xbe assets/DATA assets/movies /sdcard/Sims2BustinOut/
```

Bustin' Out uses the same settings panel, touch pad and performance overlay. Its cheat
page is hidden: the per-image settings object that the Sims 2 switches write into has
not been located in this image, so the overlay does not guess at one.

## Controls

The game only reads an Xbox pad, so the app draws an on-screen one and feeds it to
port 0. Fingers are captured by the control they land on, so sliding a thumb off a
drawn circle does not drop the input.

| On-screen control | Pad | In game |
| --- | --- | --- |
| left stick | left stick | walk, menu navigation |
| right stick | right stick | camera rotate/zoom |
| D-pad | D-pad | menus and dialogs |
| A / B / X / Y | A / B / X / Y | accept, cancel, actions |
| BLK / WHT | black / white | |
| LT / RT | left / right trigger | |
| START / BACK | Start / Back | pause menu, back |
| HOME | — | opens/closes the settings panel (the desktop F1) |
| STATS | — | toggles the performance panel (the desktop F2) |

A physical Bluetooth or USB controller still works and is merged with the touch pad.
The keyboard/mouse pad layer is disabled on Android because SDL synthesizes mouse
events from the first finger, which would fire A on every tap.

The default layout is measured in height units, so the D-pad and the A/B/X/Y diamond
keep even pixel spacing on a 16:9 tablet and a 20:9 phone instead of stretching
sideways with the screen. **Display → Touch layout → Edit layout** closes the panel
and lets the player drag any control, HOME and STATS included, to where their thumbs
rest. **RESET** in the editor restores the default; **DONE** saves the positions to
`touch_layout.txt` beside `settings.toml`. Deleting that file is the same as Reset,
and it survives an APK update.

## Settings panel

The on-screen HOME button (F1 on desktop) opens a full-screen panel. On a phone it is
laid out in two columns — Display on the left, Graphics on the right — with the
cheats full width underneath, so most of it fits without scrolling. Each row has a
small **(?)** marker: tap or hover it for a one-line explanation. The settings scroll
in their own child area while Apply / Save / Close and the `^` / `v` page buttons stay
fixed in the footer. A finger drag on the background also scrolls. Apply takes effect
immediately; Save also writes `settings.toml`.

- **Display** — aspect ratio, ultrawide, V-Sync, frame-rate cap, frame pacing, the
  performance overlay and its style, and the touch layout editor. On Android the
  surface is always fullscreen at the device size, so there is no display mode or
  window size to choose. A fixed aspect a few percent wider than the panel (21:9 on
  a 20:9 phone) fills the panel instead of leaving a thin black strip at the top and
  bottom; a genuinely different shape still letterboxes or pillarboxes.
- **Performance overlay** — **Simple** is the default on a phone: one row with
  `FPS | CPU | GPU | RAM`, CPU normalized to 0–100% across the online cores, RAM as
  used/total. **Advanced** adds the frame-time graph, the busiest threads, the render
  target and draw/pass counts. **Overlay size** (50–150%) scales the panel on its own,
  without touching the settings text; the phone default is already the compact size,
  so it no longer inherits the settings panel's 3× density. The STATS button and F2
  toggle the panel; only the settings row changes the style.
- **Graphics** — a preset (Recommended = 720p + full textures, Performance = 480p,
  Balanced = 720p + half textures, Quality = Native + FXAA + dynamic resolution), a
  Resolution picker, Dynamic Resolution, Anti-aliasing, Effect resolution, texture
  quality, anisotropic filtering and shadows. Android starts on **Recommended**
  (720p); the heavy scenes hold 60 fps there on the phones this port targets.
- **Resolution — Native** is the output's own pixel grid, not a 4:3 frame stretched
  over a wide screen. On a 2400×1080 phone the frame target is 2400×1080, so the
  picture is 1:1 horizontally instead of being enlarged ~2.5×. The numbered entries
  (360p–1080p) render that height and upscale: cheaper, not sharper. Custom is a
  percentage of the output height.
- **Anti-aliasing** — `FXAA + sharpen` smooths the console frame's stair-stepped
  edges in the present pass, then a light unsharp restores contrast. It runs at 1:1
  and above; when the frame is being upscaled the upscale already smooths, so it
  stays off to keep the picture crisp.
- **Effect resolution** — `Auto` (default) keeps shadow maps and offscreen passes at
  the console's own size, which is the large GPU saving at Native. `Full` scales them
  with the frame: sharper shadows, much heavier.
- **Dynamic Resolution** is off by default. When on, the renderer may lower the
  chosen resolution to 60% while the GPU is the frame's limit, then climb back when
  there is room. It steps down 10% at a time (four target rebuilds from 100% to the
  floor), never goes below 60% of the picked resolution, and scales both axes
  together so a Native frame keeps the screen's shape. Changing the base resolution
  starts it again at 100%.
- **Shadows off** skips the shadow map's depth-only pass entirely (D16 targets with no
  colour target), not just its darkening.
- **Cheats** — the game's own cheat switches, split into *Built-in game cheats* and
  *Debug / extra*. Toggling writes the guest's settings byte at once; the selection
  is stored as a mask in `settings.toml` and re-applied after the game rebuilds its
  settings object on the next launch.

## Lifecycle and rendering

- The activity is fixed to `sensorLandscape`, fullscreen, with the display cutout
  allowed. The manifest handles orientation and screen-size changes itself, so the
  activity is not recreated on rotation.
- `WILL_ENTER_BACKGROUND` marks the Vulkan surface lost; the render thread retires
  the swapchain and surface. `DID_ENTER_FOREGROUND` (or a resize after a new
  `ANativeWindow` exists) creates a new surface and swapchain. Frames that arrive
  while there is no surface are counted and skipped instead of presenting into a
  dead surface.
- The Vulkan instance requests **1.0**, and HLSL is compiled to **SPIR-V 1.0**, so
  mobile drivers that only expose Vulkan 1.0 are accepted.
- When the GPU does not advertise `textureCompressionBC`, DXT1/3/5 textures are
  decoded to BGRA8 on the CPU; devices that support BC keep the native upload path.
- The library is linked with 16 KB page alignment for Android 15 devices, and guest
  memory commit/decommit rounds to the host page size so 16 KB-page kernels work.
- HDR, the splash window and process relaunch are disabled on Android (one activity
  surface, no exec of a replacement process). The game itself never calls relaunch.

## Files and logs

The game writes `settings.toml`, `logs/`, `hdd/`, `shadercache/` and captures inside
the same outer folder as the game data, so everything is in one place:

```
/storage/emulated/0/Sims2/settings.toml
/storage/emulated/0/Sims2/touch_layout.txt
/storage/emulated/0/Sims2/logs/
/storage/emulated/0/Sims2/hdd/
```

`root.txt` in `Android/data/com.sims2.recomp/files` records the chosen folder; the
app-specific directory remains the fallback when storage access has not been granted.
To read a log:

```sh
adb shell ls /sdcard/Sims2/logs
adb logcat -s SDL:V Sims2:V
```

The startup log names the build (`v1.6.0 (perf25) | By RaykaFpp (KopexInd)`), and the
same version and attribution appear in the settings footer. A small
`By RaykaFpp (KopexInd)` label sits in the top-right corner permanently, without a
background.

`adb logcat` carries SDL and Android platform errors; the game's own log has the
runtime messages.

## What changed in v1.6.0

A Mali device (Helio G95, Android 11) still force-closed at about five seconds on
v1.5.5, after the splash and the intro had started to render. The log could not say
where: the fault address was `0x0`, the host fault read as a guest body, and no frame
of the backtrace named a call. This build is the diagnostic step of the update; the
picture is unchanged.

- **The crash report names the module.** `signal 11 at <pc>` now also prints the
  library the PC is in and its offset (`libGLES_mali.so+0x123456`), read from
  `/proc/self/maps`, so the same offset resolves against the driver with `addr2line`.
  Every backtrace frame carries its module too.
- **The last GPU call.** The render thread records the driver call it is in -
  `pso <hash> rtfmt ... vs ... ps ...`, `image 16x16 fmt 44 mips 2 ...`,
  `tex upload`, `begin pass`, `draw indexed <count>`, `submit`, `present` - and the
  handler prints it as `gpu step:`. A fault inside the Mali driver has no frame of
  ours on the stack, so this line is the only way to place it.
- **Pipelines are timed.** Each created pipeline logs its key and build time the
  first 24 times, and any later pipeline that takes over 50 ms, which shows a driver
  compiling a shader for the first time.
- **A failed pass no longer reaches the driver.** A null render pass or framebuffer
  used to be passed to `vkCmdBeginRenderPass`, and the swapchain pass had no check at
  all; both now drop that pass (and its draws) and log once instead, so one target a
  driver cannot build cannot take the run down.
- The startup log prints the crash handler's own module and load base
  (`host: crash handler in libmain.so+0x..., base 0x...`).
- Version `v1.6.0 (perf25)`, `versionCode 15`.

### diag2: the driver fault is caught, not fatal

The module names in the first diagnostic build pinned the crash: `vkCreateGraphicsPipelines`
in `libGLES_mali.so`, at the first 3D pipeline (`vs 1561B10E5820BE84`,
`ps 3058C43403AE3AA9`), with fault address `0x0` - the driver's shader compiler
dereferencing a null pointer. v1.5.5 crashed at the same call, so this is the driver, not
the update.

- **Every pipeline creation is guarded.** `vkCreateGraphicsPipelines` runs under
  `faultguard` (a `sigsetjmp` with its own signal stack): a fault becomes a failed
  creation instead of a force-close. The draw is skipped and the game keeps running.
- **A faulted key tries a safe variant.** Attempt 0 is the normal creation with the
  pipeline cache; attempt 1 drops the cache (a bad blob faults the driver); attempt 2
  also sets `VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT`, which skips the optimiser
  where Mali null-derefs. The variant that worked is written to `variants.txt` beside
  `pipeline2.bin`, so the next run starts on it and never faults.
- **The failing shaders are dumped.** The first time a pipeline faults, the log names
  the module and offset of the faulting PC, and `logs/pso_<hash>.txt` plus
  `pso_<hash>_vs/_ps.{hlsl,spv}` hold the full creation state and the exact SPIR-V the
  driver rejected, so the crash can be reproduced off the device.
- **Cache hygiene.** `pipeline2.bin` is written atomically (a sibling then a rename, so a
  crash cannot leave a truncated blob), its header is validated before it is handed to
  `vkCreatePipelineCache` (with an empty-cache retry if the driver still rejects it), it
  is not written after a driver fault, and the cache is abandoned for the rest of a run
  once a fault points at it.
- **Module names now work on Android.** The maps snapshot was truncated before the
  driver's mappings; it is parsed as a stream, so the crash line and every backtrace
  frame name the real library and offset.
- Version `v1.6.0 (perf25 diag2)`, `versionCode 15`.

### diag3: the Mali compiler gets valid shaders, and a fault restarts into a fix

diag2's guard caught the fault but the game still force-closed six milliseconds later:
the Mali compiler faults on its own worker thread (`libGLES_mali.so+0xB3BB1C`, fault
`0x10008`), so the fault cannot be contained in-process. diag3 changes the shaders Mali
is asked to compile, and makes the unavoidable first fault restart the game into a
workaround instead of a dead end.

- **Valid SPIR-V for every GPU.** glslang without its optimizer passes a `Texture2D` or
  `SamplerState` through a function parameter, which becomes a store to an opaque type
  (VUID 06924); Adreno runs it, Mali samples garbage - the glow passes came out
  saturated and the shadow maps broken. The glow (`spreadtap`) and shadow helpers are
  now one per texture stage, reading that stage's own texture and sampler, so no module
  has an opaque parameter or store. The pixel shader also drops the `SV_Position` member
  it never reads and declares `SV_IsFrontFace` only for two-sided draws: the module the
  G95 faulted on declared both without reading either.
- **Mali compiles with the optimizer.** On vendor `0x13B5` (all Mali, G76 in the G95
  through G77), glslang's optimizer runs: helpers are inlined into the entry point, the
  inliner's dead code is removed, and `OpKill` is wrapped. The driver's compiler then
  sees one function and no opaque values in function variables. The SPIR-V cache is keyed
  on the flag and the flavour, so a device never reuses a module built the other way.
- **A driver fault restarts into a fix.** `vkCreateGraphicsPipelines` is still guarded,
  but the attempt is also journalled: `logs/pso_pending.txt` names the key and variant
  being built, and if the process dies there, the next launch steps that key down -
  level 1 builds it without the pipeline cache and with
  `VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT`, level 2 skips its draws. The level is
  kept per key in `logs/pso_bad.txt`, keyed by build label, so a given build faults at
  most twice per key per device - once per variant - and level 2 never faults at all. Both files sit beside the log, not in the shader cache.
- **The restart is explained.** Before leaving, the native side asks the activity to
  schedule the relaunch and show a long toast: "The graphics driver could not compile
  one effect (...). Restarting with a workaround - the game will not crash there again."
  The next launch shows "Graphics driver workaround applied (one effect built a safer
  way). The game will not crash there again.", or the skipped variant when the ladder
  reached level 2. The ladder has two steps per key (normal, then without cache and
  optimisation, then skip), so one key can fault at most twice on a device and the
  restart can never loop.
- Version `v1.6.0 (perf25 diag3)`, `versionCode 16`.

## What changed in v1.5.6

v1.5.6 is the public stability update: it hardens the driver-fault ladder that keeps a
Mali compiler crash from ending the session, removes the frame drop a socialize
interaction could still cause, and adds four small features. It changes no performance
default.

### Stability

- **The workaround ladder cannot lose its place.** `pso_bad.txt` is written to a sibling
  and renamed over the real file, and the journal is kept when that write fails, so a
  crash at the wrong moment costs one extra step instead of repeating the same fault
  forever. The journal is reopened truncated for each pipeline attempt and truncated and
  closed after it, so a descriptor never outlives the attempt or writes to a file the
  player deleted with Clear graphics workarounds.
- **Fault dumps keep the newest shaders.** The HLSL kept for a driver-fault dump is an
  8 MB ring, not a one-way budget: a crash late in a session now writes the shaders that
  were actually in play, instead of the ones from the first minutes.
- **A skipped final present is explained.** If the ladder reaches its last step for the
  present pass - the one effect whose loss freezes the picture - the activity shows
  "Graphics workaround applied" with **Restart** and **Later**, and names
  Settings > Graphics > Clear graphics workarounds for a driver that has since been
  fixed. It is shown once per run. The deliberate exit now waits 250 ms after asking the
  activity to relaunch, so the toast and the restart are visible before the process goes.
- **Clear graphics workarounds.** The Graphics tab can forget every effect the ladder
  stepped down or skipped and rebuild the pipeline cache from scratch. Working pipelines
  stay; the skipped ones are retried on their next use; `pso_bad.txt`,
  `pso_pending.txt` and the on-disk cache are removed. This is the way back after a
  driver update, or when a fault during an unrelated crash stepped down the wrong key.
- **Blit pipeline keys are marked.** They set bit 63. They share the workaround file
  with shader-pipeline keys, and the old three-bit pattern could be read as a real key;
  the high bit keeps the two kinds apart.
- **The give-up counter is gone.** The ladder has two steps per key (normal, then
  without cache and optimisation, then skip) and level 2 never reaches the fault
  handler, so it ends by itself. A key can fault at most twice on a device, however
  many relaunches that takes.

### The socialize frame drop

Log 005 (Realme RMX3430, Mali-G52 MC2) showed a conversation that still stalled the
title thread: two blocking read-backs of 39 ms and 579 ms, the second behind two
pipeline compiles of about 51 ms each, with a finished copy of the same surface already
in memory.

- **The frame buffer always uses a finished copy.** Its guest bytes are only a snapshot
  of what the GPU already drew - the title samples the GPU image, never those bytes - so
  a copy one frame old is exactly as correct as blocking for a fresh one. Every other
  surface still needs Fast surface locks on. The policy lives in one place
  (`DeliverLate`/`RecordLate`), so no caller can disagree with it.
- **One copy per surface per frame.** Several locks of one surface in the same present
  describe the same picture and the same dirty epoch; the second copy is skipped instead
  of spending a slot and a full-surface transfer.
- **The host's own copy is recognised without hashing.** A block raises the dirty epoch
  even when the read-back wrote every byte of the guest surface, so the frame-buffer
  check used to hash 300 KB to prove nothing had changed. The epoch the host wrote at is
  kept beside the hash; if the block only re-raised that epoch, the upload is skipped
  immediately. Any other bump still falls through to the comparison.
- **A new worst read-back is logged.** A lock that holds the title for more than 20 ms
  writes the surface and the reason at Report level, and the perf line ends with
  `worst wait N ms`. A frame-drop report can now name the lock instead of guessing.
- **A PSO compile no longer costs a frame.** While the render thread is inside
  `vkCreateGraphicsPipelines`, a copy up to four presents old is accepted instead of
  stalling on the compile, and the log says when the wider window saved the wait.

### Touch controls and the back gesture

- **Size and opacity live in the layout editor.** Under RESET/DONE the editor has three
  sliders: SIZE scales the whole pad (60-160%), OPACITY sets how solid it is (25-100%),
  and the third row sizes the control the player has tapped (50-200%) - it appears when a
  control is selected, with that control's name. Each row has a 100% reset box. The
  values live in `touch_layout.txt` as `all_scale`, `opacity` and per-slot `scale` lines; a
  layout written by an older build still loads, with 100% for everything. Tuning alone does
  not freeze positions - the zone lines are still only written for a custom layout. Reset
  layout resets everything.
- **The Android back gesture is the game's back button.** With the layout editor or the
  settings panel open, back closes that first. The performance overlay is a HUD, not a
  panel, so back does not spend itself closing it. In the game, the first back opens the
  game menu exactly as START does; a second back inside the menu shows the exit prompt.
  Moving a stick, pressing B, or toggling START disarms it, so a back after leaving the menu
  opens the menu again rather than quitting. There is no dedicated exit button. Exit runs
  the normal shutdown path.
- **A connected controller hides the on-screen pad.** Game controls and STATS step aside as
  soon as a real pad is open, and come back when it is unplugged; HOME stays so the settings
  panel is always reachable. The layout editor always shows the pad. The settings panel says
  a controller is connected instead of offering a switch.
- **The pad cannot stay stuck.** A stick now has a deadzone with hysteresis, so a resting or
  drifting finger no longer creeps. A finger dragged off the surface drops its binding, and
  every finger event is checked against SDL's own live finger list, so a missed `FINGER_UP`
  no longer holds a button down; a dropped stale finger is written to the log.
- **The performance overlay scales to 200%.** The overlay size slider now stops at 200%
  instead of 150%.
- **The attribution is smaller and clearer.** "By RaykaFpp (KopexInd)" is drawn in a bundled
  Montserrat SemiBold (SIL OFL, see `android/THIRD_PARTY.md`) with a soft shadow and a thin
  blue rule, at 36 px on a 1080p screen. It is hidden while the settings panel is open, where
  the footer repeats the credit. If the font is missing, the built-in face is used. The
  built-in ImGui font is now added first, so the UI keeps its normal size instead of being
  scaled up by the credit font.
- Version `v1.5.6`, `versionCode 17`.

## What changed in v1.5.5

v1.5.4 stopped the flicker but a conversation dropped to 36 fps: the rule blocked
every lock of the frame buffer (a scaled frame target always has `t.w != t.gw`), and
the title waited 19 ms a frame for the GPU.

- **Why the block was not needed.** The conversation effect never draws the guest
  bytes. It locks the surface, wraps the pointer in a texture, and draws it;
  `BindTargetTexture` recognises the target by its address and samples the GPU image
  itself (the log shows `0.0 tex uploads` and no "decoding the surface" line). The
  guest bytes only reached the screen because the block raised the dirty epoch and
  `LatchCpuWrite` re-uploaded the 640×480 read-back over the live 960×720 image.
- **The rule now.** `NeedsCurrentPicture` returns false for the frame buffer (a target
  at the guest 640×480 shape), so its locks take the fast path again. Offscreen targets
  whose guest bytes the title draws - scaled, shrunk, or sampled back as a texture -
  keep blocking exactly as in v1.5.4.
- **The re-upload.** `LatchCpuWrite` refuses to upload a frame buffer the GPU drew in
  the last two frames when the guest surface still hashes to what the host last wrote
  there (`t.sig`, refreshed by `Sync`, `RecordLate` and `UploadTarget`). A block raises
  the dirty epoch after the read-back has already written the guest surface, so the
  epoch alone cannot say whether the title touched the bytes. If it really did write,
  the hash differs and the upload applies exactly those pixels.
- `DeliverLate` now publishes `scaled = false, sampledAt = 0` for the frame buffer, so
  the frontend's fast path may serve it too. A conversation should read
  `0.0 copy-block` and about `1.0 upload-skip` per frame, with `0.0` waits.
- The perf line gains `N upload-skip` next to `N copy-block`.
- Version `v1.5.5 (perf24)`, `versionCode 14`.

## What changed in v1.5.4

v1.5.3 still flickered. The rule it added ("a widened crop target blocks") never
matched the surface the conversation effect locks, so the fast path stayed armed.

- **Why v1.5.3 missed.** The conversation backdrop is not a widened crop. The log
  says `front 8023C000 guest 640x480 target 960x720 scale 1.500 x 1.500 ... srcAspect 1.778`:
  the target is the frame buffer at 1.5× render scale, so `t.dx == 0`. `crop-block`
  stayed at `0.0` for the whole run while the same two surfaces alternated between a
  blocking read-back and `served from a finished copy` inside one second. That
  changing age is the flicker.
- **The rule.** A lock now waits for the frame on screen whenever the guest surface
  is not the GPU image itself (`t.dx != 0 || t.w != t.gw || t.h != t.gh`) or the
  title bound that target as a texture in the last frame (`t.sampled`). Those are the
  targets whose guest bytes the title reads straight back: a one-frame-old copy gets
  blitted over the newer image and the effect feeds on its own previous frame.
- **Where it applies.** `Sync` takes the blocking path for such a target; `RecordLate`
  refuses to record a copy for it; `SyncLate` (a NOOVERWRITE lock) delegates to `Sync`;
  and `DeliverLate` refuses it too, through a small table published by the render
  thread, because the frontend's fast path calls `DeliverLate` from the title thread
  and cannot see the target map.
- Surfaces that are only polled keep the fast path: the 128×128 targets in the log
  are 1:1 and never sampled, so they are still served without a wait.
- The perf line renames `crop-block` to `N copy-block`: the locks that took the
  current-frame path. During a conversation it should read about `1.0` per frame.
- Version `v1.5.4 (perf23)`, `versionCode 13`.

## What changed in v1.5.3

This build fixes the blur trail (ghosting) and the flicker still visible during a
socialize interaction, without giving up the frame rate of the rest of the game.

- **The trail.** During a conversation the title locks a 640×480 surface, wraps the
  locked pointer in a texture, and draws it blurred. v1.5.2 served that lock from a
  finished copy one or two presents old. The copy was not what reached the screen:
  `D3D_BlockOnResource` marks the surface dirty, so the next draw found the GPU
  target, uploaded the old copy back over the newer image, and sampled that. The
  effect then fed on its own previous frame, which is the trail, and the age of the
  copy changed from frame to frame, which is the flicker.
- **The fix.** A widened crop target (`t.dx != 0`) always takes the blocking
  read-back, whatever `fast_locks` says, so the guest surface holds the frame that
  is on screen. `RecordLate` refuses to record a copy for such a target, so neither
  the NOOVERWRITE path nor the render thread's seed can arm the fast path for it.
  Direct surfaces keep the fast path: the title locks those only to poll.
- **The cost.** A conversation runs at about 49 fps instead of 58–60, because each
  lock now waits ~10–17 ms for the current frame. Everything else keeps the v1.5.2
  frame rate.
- The perf line adds `N crop-block` to `read-backs:`, so a log says at once how many
  locks took the current-frame path.
- Version `v1.5.3 (perf22)`, `versionCode 12`.

## What changed in v1.5.2

This build removes the flicker and the ~10 fps drop that were left during a
socialize interaction, and takes the switches that are now fixed defaults out of
the settings panel.

- **The ~10 fps drop.** v1.5.1's fast locks stopped the *backend* from waiting on
  the GPU, but the frontend still submitted the open batch and waited for the
  render thread on every blocking lock: 10–11 ms per lock, one lock per frame
  while a conversation captured its backdrop, while the draw work itself was only
  8.4 ms. A blocking lock now delivers the finished copy on the title thread and
  only queues the copy that feeds the next lock — no submit, no wait. The blocking
  path is still there as the fallback when no finished copy exists.
- **The flicker.** A lock alternated between a one-frame-old copy and a fresh
  blocking read-back, so the backdrop changed source from frame to frame. A copy
  older than two presents is now refused (it is a different picture), and a copy
  whose slot is entirely black — recorded before the target had a picture — is
  refused too, so the lock blocks and reads the truth instead of showing a black
  frame between two real ones. A NOOVERWRITE lock no longer records a second copy
  after the blocking path already seeded one, so one lock records one copy.
- **Panel.** Full-target clear and Fast surface locks are gone from the Graphics
  page: they are fixed defaults (off and on). Both keys stay in `settings.toml`,
  so an A/B is still possible by editing the file, and the startup log keeps
  reporting them. BC textures stays, because the BC path depends on the GPU.
- The perf line now reports `read-backs: N lock, N NOOVERWRITE, N served from a
  copy without a wait, N black copy refused`, so a log says at once which path a
  lock took.
- Version `v1.5.2 (perf21)`, `versionCode 11`.

## What changed in v1.5.1

This build fixes the black conversation background, the frame drop while a
conversation captures its backdrop, the transparent settings panel, and the Mali
blackscreen.

- **The black conversation background.** The read-back that hands a locked surface
  back to the title cropped the frame into a temporary image and destroyed it after
  every call. `DestroyImage` freed the `VkImageView` but left the cached
  `VkFramebuffer` built for that view in `framebuffers_`; the driver recycles
  `VkImageView` handles, so from the third call on `GetFramebuffer` returned a
  framebuffer whose attachment no longer existed, the crop blit wrote nowhere and
  the title received `0/307200` non-black pixels. `DestroyImage` now destroys every
  cached framebuffer that references the view it is about to free, and the crop
  image is created once and reused instead of per call. The same change removes the
  per-call `vkCreateBuffer`/`vkAllocateMemory`/map/free for the read-back staging
  buffer: it is allocated once, mapped once and only grows.
- **The frame drop during a capture.** A conversation locks the same surface several
  times in one frame; each lock waited for the whole GPU frame (16–25 ms), which
  halved the frame rate. With the new **Fast surface locks** option (on by default)
  a lock that has a finished copy of the surface from the previous frame is served
  that copy instead of stalling. The capture is one frame behind, which a backdrop
  snapshot cannot show; the first lock in a burst still blocks. The option is in
  the Graphics page for an A/B.
- **The transparent settings panel.** The dark style drew the window at alpha 0.96
  and the scrolling child at 0.60, so over a bright scene the labels had no visible
  background. The settings window and its scroll page are now fully opaque.
- **Full-target clear is off again.** Three A/B runs (BC on/off, full-target
  on/off) left the black conversation background unchanged, so the switch was not
  the cause and its extra fill cost is gone. `settings.toml` is version 6: a file
  written by v1.5.0 turns it off once; a deliberate On is kept.
- **Mali blackscreen (mt6785, Android 11).** glslang was emitting
  `SPV_GOOGLE_hlsl_functionality1` decorations. Adreno ignores them; Mali rejected
  every module at `vkCreateGraphicsPipelines` with `VK_ERROR_INITIALIZATION_FAILED`
  (-3), including the internal blit, and v1.5.0 cached the null pipeline forever, so
  every draw was skipped. The extension is no longer declared (nothing in the
  backend reads those decorations), the on-disk SPIR-V cache is salted so modules
  built by the old compiler are not reused, and a failed pipeline is retried up to
  three times instead of being cached on the first failure. A failed
  `vkCreateRenderPass` is now logged and retried instead of cached.
- Version `v1.5.1 (perf20)`, `versionCode 10`.

## What changed in v1.5.0

This build targets the two remaining Poco F6 defects: the black conversation
background and the frozen frame that turned out to be a lost Vulkan device.

- **Image layouts are tracked per `VkImage`, not per `ImageRes` copy.** `Sync` and
  the late read-back handed `ReadBackImage` a copy of the target's `ImageRes`; the
  transition updated only the copy's `layout`, so the GPU image really moved to
  `TRANSFER_SRC` while the target still claimed `COLOR_ATTACHMENT`. The next draw
  then skipped its attachment barrier (undefined layout: black frame on Adreno) and
  the next read-back skipped its `TRANSFER_SRC` barrier (the copy returned zeros —
  the all-black captures). Every barrier now consults one authoritative
  `unordered_map<VkImage, VkImageLayout>` filled in `CreateImage` and cleared in
  `DestroyImage`.
- **Read-back diagnostics.** Each `Sync` logs `read-back <address> ... pre-layout
  <layout> direct <0/1> non-black <n>/<total>` for the first three and then every
  60th call per surface, and every capture BMP logs its non-black pixel count. A
  black conversation with `non-black 0` now separates "the title drew nothing"
  from "the blit/present lost it".
- **GPU device loss is diagnosed and reported.** `VK_EXT_device_fault` is enabled
  when the driver offers it; on any `VK_ERROR_DEVICE_LOST` (submit, acquire,
  present, fence wait) the log gets the driver's fault description, fault address
  and instruction pointer, preceded by a 32-entry ring of the last
  draw/clear/copy/present/read-back operations. A fence that has not signalled
  after 5 seconds dumps the same ring and then keeps waiting instead of freezing
  silently.
- **The user is told.** SDL3 has no Android message box, so the runtime calls
  `Sims2Activity.onGpuDeviceLost` over JNI; the activity shows a dialog with
  **Restart** (relaunch through the alarm path) and **Close** instead of leaving a
  frozen frame.
- **Boot-black triage.** The log now lists the surface's formats, present modes,
  composite-alpha support and chosen `preTransform`/mode, the first ten present
  results, and a non-black sample of the guest front buffer at presents 90 and 180.
  `preTransform` falls back to the surface's `currentTransform` when IDENTITY is
  not supported instead of asking for an unsupported value.
- **BC mips below one 4x4 block are skipped** (the base level is always uploaded).
  Vulkan requires a copy extent that is a multiple of the block size; a 2x2 BC mip
  cannot satisfy that and Adreno treated it as a GPU fault.
- Version `v1.5.0 (perf19)`, `versionCode 9`.

## What changed in v1.4.3

- A custom touch layout now survives a relaunch. The file was written correctly, but
  the loader read it with `while (in >> name >> x >> y >> r)`: the first line is a
  `#` comment, so it took `#` as the control name and then failed to read `The` as a
  number, ended the parse with nothing found and fell back to the default pad. The
  loader now reads line by line, skips comments and blanks, and lets one bad line
  cost only that line.
- The layout is also written when a dragged control is released, not only when DONE
  is tapped, so leaving the editor with the back gesture or by closing the app keeps
  the change. The log records `touch: layout saved to …` and `touch: layout loaded
  from … (N control(s))`, so a missing or unreadable file is visible.

## What changed in v1.4.2

This build is a defect-hunting release: it fixes the two confirmed renderer bugs
and adds the diagnostics needed to place the rest on a phone.

- A `Clear` with no rectangles now clears the whole render target, not the current
  viewport. D3D8 `Clear` ignores the viewport and the scissor, so v1.4.1 could
  leave most of a target at its old contents: the black conversation background
  and the stale border after an area or house change. The old behaviour is kept
  behind **Full-target clear** in Graphics for a direct A/B.
- Compressed textures upload every mip inside the level's real extent. A BC level
  below four texels wide was copied with a padded extent past the end of the mip,
  which is undefined on Vulkan and showed as boxed textures on Adreno. The whole
  upload is now prepared before anything is copied, so a failed allocation cannot
  leave half a texture new and half old while it is marked clean.
- Texture change detection samples far more of a large surface (256 rows of 256
  bytes, up from 64 rows of 64) and hashes up to 256 KB whole, so a partial write
  to a big texture is noticed.
- **BC textures** in Graphics decodes DXT1/3/5 to BGRA8 even on a GPU that
  supports BC. It is slower, but flipping it on the Poco F6 says at once whether
  the boxes come from the native BC path or from the upload.
- **Capture frame** in Display saves every target and the presented picture under
  `captures/` beside the game data, named by time. A read-back burst (a surface
  polled 20 times in under 1.5 s, the title's front-buffer wait) arms the same
  capture automatically, once a minute.
- A watchdog writes the live guest threads, their stacks and their top wait
  exports when no guest frame arrives for 5 seconds, so a conversation freeze
  leaves a place in the log instead of nothing.
- Pad auto-repeat is scaled by the real elapsed frame time, not the capped
  simulation step, so menus repeat at the same speed as the world.
- The push-buffer path refuses a wrapped size, a failed allocation and an
  `EndPush` outside the buffer instead of writing through them (the Helio P35
  heap-corruption crash path).

## What changed in v1.4.1

- Characters and the sky no longer turn into small multicoloured squares when a new
  story enters its world. v1.4 hashed every render target on every bind to catch
  guest writes that bypass a lock, but it sized that hash from a BGRA8 pitch. A
  16-bit 128×128 surface owns 32 KB, not the 64 KB the pitch implied, so the hash
  read the allocation next to it, saw false changes, and re-uploaded stale guest
  bytes over what the GPU had drawn. The bind now re-uploads only when the guest
  actually locked or blocked on the surface, as in v1.3, and every target tracks the
  format, pitch and footprint its header describes.
- Load/save thumbnails and backdrops work on 16-bit surfaces. Read-back used to
  write four bytes per pixel and refuse any surface smaller than a BGRA8 copy, which
  is why a 128×128 16-bit lock was rejected (`needs 65536 bytes, the surface has
  32768`). The read-back is now encoded into the surface's own format and pitch
  (A1R5G5B5, R5G6B5, A4R4G4B4, A8R8G8B8 and the other colour layouts).
- A lost Vulkan device is logged once and stops the renderer instead of retrying a
  dead queue every frame (the v1.4 freeze log had 1609 identical submit failures).
  The picture still cannot recover without a restart, but the log is no longer
  flooded and the CPU stops spinning on submit.

## What changed in v1.4

- No more thin black bars at the top and bottom. A fixed aspect within 10% of the
  panel's own shape (21:9 picked on a 20:9 phone) is presented at the panel aspect.
- The performance overlay has its own **Overlay size** setting (50–150%) and no
  longer inherits the settings panel's phone-density scale, so the default row is
  much smaller while staying readable.

## Troubleshooting

- **"Put the game files in ... first" during build** — `assets/default.xbe` is
  missing; see *Game files*.
- **APK installs but closes immediately** — check `adb logcat` for a Vulkan or
  missing-library error. The device must report Vulkan 1.0; the manifest refuses
  installation on devices without it.
- **Black screen after backgrounding** — the surface recreation path logs
  `vulkan: Android surface created` / `surface recreated`; if the driver returns
  only unsupported composite-alpha bits, that is logged as a swapchain failure.
- **No sound** — SDL uses the device's default output; check that another app is not
  holding the audio device and that the media volume is up.
- **Textures are missing or black on an old GPU** — the BC fallback is used when
  `textureCompressionBC` is absent; a driver bug is possible, and the log names the
  chosen device/format at startup.

## Legal

Do not commit or distribute the XBE, the disc image, extracted `DATA`/`movies`
content, or key material. `assets/`, `generated/`, `*.iso` and all Android build
outputs are git-ignored. SDL3 and its Java classes are zlib-licensed; see
`android/THIRD_PARTY.md`.
