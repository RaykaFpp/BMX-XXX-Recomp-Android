#pragma once
#include <cstdint>

// Host-side numbers for the performance overlay: process and per-thread CPU, GPU busy,
// and memory. Sampling reads /proc, so Get() caches its answer for half a second.
namespace perfstats {

struct Thread {
    char name[20] = {};
    float cpu = 0.0f;  // percent of one core, the same unit top uses
};

struct Snapshot {
    bool valid = false;       // false until a second sample exists (percentages need a delta)
    float cpu_percent = 0.0f; // the whole process, can exceed 100 on a multi-core phone
    float gpu_percent = -1.0f;  // Adreno kgsl busy, negative when the kernel hides it
    uint64_t rss_kb = 0;        // resident memory of this process
    uint64_t avail_kb = 0;      // MemAvailable
    uint64_t total_kb = 0;      // MemTotal, for the simple overlay's "used / total" reading
    int core_count = 0;         // online CPUs, so the simple overlay can show 0-100% CPU
    int thread_count = 0;
    Thread top[5] = {};  // busiest threads, descending
};

const Snapshot& Get();

}  // namespace perfstats
