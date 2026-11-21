# Third-party credits and licenses

## Recompiler / runtime

- **[TGP482/XboxXBERecomp](https://github.com/TGP482/XboxXBERecomp)** — upstream toolchain
  (static XBE recompilation, XDK HLE, host runtime). MIT License.
- **[RaykaFpp/XboxXBERecomp](https://github.com/RaykaFpp/XboxXBERecomp)** — fork yang
  dipakai project ini (`bmx3x-android`, commit `4ffa2714`). Berisi snapshot SDK yang persis
  sama dengan build yang diuji; TGP482 tetap upstream.
- **[abilliontokens/XboxXBERecomp](https://github.com/abilliontokens/XboxXBERecomp)** —
  kredit untuk lineage patch runtime Android (SDL3/Vulkan, NDK, perbaikan XDK 5028).
  Bukan sumber/upstream repo ini.

## Dependencies yang diambil saat build

| Dependency | Link | Lisensi |
| --- | --- | --- |
| SDL3 | https://github.com/libsdl-org/SDL | zlib |
| Dear ImGui | https://github.com/ocornut/imgui | MIT |
| Zydis | https://github.com/zyantific/zydis | MIT |
| toml++ | https://github.com/marzer/tomlplusplus | MIT |
| glslang | https://github.com/KhronosGroup/glslang | Apache-2.0 (Khronos BSD-style parts) |
| SPIRV-Tools | https://github.com/KhronosGroup/SPIRV-Tools | Apache-2.0 |
| SPIRV-Headers | https://github.com/KhronosGroup/SPIRV-Headers | Apache-2.0 / MIT |

Lisensi lengkap mengikuti file `LICENSE` masing-masing di source dependency saat build.
Game, XBE, dan asset game **tidak** disertakan di repository ini.
