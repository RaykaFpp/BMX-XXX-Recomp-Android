#pragma once
// HLSL (as gpu/shaders.cpp emits it) to SPIR-V, at run time. Split out of vulkan.cpp so the
// shader-compiler choice lives in one place: DXC (libdxcompiler) first, glslang's HLSL front
// end as the fallback. See spirv.cpp for which one a build got and why.
#if !defined(_WIN32)

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gpu {

// Compiles one HLSL entry point to SPIR-V words. fragment selects ps vs vs. Bindings come out
// in the one layout the Vulkan backend binds: b0/b1 at bindings 0/1, t0..t3 at 2..5, s0..s3
// at 6..9, all in descriptor set 0. Results are cached in memory and, once SetSpirvCacheDir
// has run, as .spv files keyed by a hash of source, entry point and stage. On failure returns
// false and, when error is given, leaves the compiler's message there.
bool CompileHlslToSpirv(const std::string& hlsl, const char* entry, bool fragment,
                        std::vector<uint32_t>& words, std::string* error = nullptr);

// D4: forget one shader's cached SPIR-V, in memory and on disk. Called when a blob
// that passed CompileHlslToSpirv is rejected by vkCreateShaderModule, so the next
// attempt and the next run recompile from HLSL instead of reusing the bad entry.
void DiscardCachedSpirv(const std::string& hlsl, const char* entry, bool fragment);

// Where compiled SPIR-V (and, by the backend, its pipeline cache) is kept between runs: the
// shadercache folder beside the exe. device_key names the adapter and driver the cache belongs
// to, so a cache never crosses adapters; it becomes a folder name under dir.
void SetSpirvCacheDir(std::filesystem::path dir, std::string device_key);

// "dxc", "glslang", or "none": the compiler the last CompileHlslToSpirv call used (the one the
// first call picked, after that). For the backend's init log line.
const char* SpirvCompilerName();

// Compiles with glslang's optimizer (inline, then dead-code elimination) instead of the raw
// front-end output, and keys the cache on it. The optimizer folds the HLSL helpers into the
// entry point, so the driver's compiler sees one function and no texture or sampler passed as
// a parameter. Set once, before the first CompileHlslToSpirv; the Mali driver gets it.
void SetSpirvOptimize(bool on);
bool SpirvOptimize();

// Writes the SPIR-V this HLSL compiles to (from the in-memory or on-disk cache, so it does
// not recompile) to path. Used by the backend when a driver faults creating a pipeline: the
// module is the only thing that can be reproduced off the device.
bool SaveSpirvToFile(const std::string& hlsl, const char* entry, bool fragment,
                     const std::filesystem::path& path);

}  // namespace gpu

#endif  // !defined(_WIN32)
