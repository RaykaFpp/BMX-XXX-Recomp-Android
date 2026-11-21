# Third-party code in the Android app

## SDL3

`sdk/runtime/app/main_sdl.cpp` links SDL 3.4.16, built from source by the SDK's CMake
(`FetchContent`), statically into `libmain.so`.

The Java classes under `android/app/src/main/java/org/libsdl/app/` are copied
unmodified from the same SDL 3.4.16 release (`android-project/app/src/main/java/...`)
so that the activity, surface, input, audio and HID JNI bindings match the native
library. SDL is licensed under the zlib license:

```
Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied warranty. In no
event will the authors be held liable for any damages arising from the use of this
software.

Permission is granted to anyone to use this software for any purpose, including
commercial applications, and to alter it and redistribute it freely, subject to the
following restrictions:

1. The origin of this software must not be misrepresented; you must not claim that
   you wrote the original software. If you use this software in a product, an
   acknowledgment in the product documentation would be appreciated but is not
   required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

## glslang, SPIRV-Tools and SPIRV-Headers

The Vulkan backend compiles the title's HLSL to SPIR-V at run time. On Android all
three are built from source by the SDK's CMake and linked statically into
`libmain.so`, because the platform has no system copies:

- glslang 14.3.0 (HLSL front end, SPIR-V generator)
- SPIRV-Tools and SPIRV-Headers at the commits glslang 14.3.0's `known_good.json`
  names; glslang runs spirv-opt over HLSL output to make it valid Vulkan SPIR-V

glslang is BSD-3-Clause with the Khronos Apache-2.0 notice; SPIRV-Tools and
SPIRV-Headers are Apache-2.0. Their full texts ship in their source trees.

The rest of the app (the Gradle project, manifest, resources and `BMX3XActivity`) is
part of this repository. glslang, ImGui, toml++ and Zydis are built or used exactly
as on the desktop targets; their licenses are covered by `sdk/THIRD_PARTY.txt` and
`sdk/LICENSE`.

## Montserrat

`android/shared/assets/fonts/Montserrat-SemiBold.ttf` is the in-game credit's face
(`src/common/overlay.cpp`, `LoadFonts`). Montserrat is by Julieta Ulanovsky and the
Montserrat Project Authors, licensed under the SIL Open Font License 1.1. The full
text ships beside it as `android/shared/assets/fonts/OFL.txt`, as the license
requires when the font is redistributed.
