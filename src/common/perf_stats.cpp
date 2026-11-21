#include "common/perf_stats.h"

#if defined(__linux__)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include <unistd.h>

namespace perfstats {

namespace {

constexpr double kSampleSeconds = 0.5;

struct Prev {
    uint64_t ticks = 0;  // utime + stime
    std::string name;
    bool seen = false;   // false on the first sample: its lifetime total is not a delta
};

std::map<int, Prev> g_prev;
std::chrono::steady_clock::time_point g_last;
bool g_have_last = false;
Snapshot g_snap;

// "1234 (name with spaces) S 1 2 ...": utime and stime are fields 14 and 15, the
// 12th and 13th tokens after the closing parenthesis.
bool ReadStat(int tid, uint64_t& ticks, std::string& name) {
    char path[64];
    std::snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    char buf[1024];
    size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    if (!n) return false;
    buf[n] = 0;
    const char* open = std::strchr(buf, '(');
    const char* close = std::strrchr(buf, ')');
    if (!open || !close || close < open) return false;
    name.assign(open + 1, size_t(close - open - 1));
    if (name.size() > 19) name.resize(19);
    const char* p = close + 1;
    // The state is a letter ("S"), not a number: skip it, then read the numeric fields
    // from ppid (4) through stime (15). utime is the 11th number, stime the 12th.
    while (*p == ' ') p++;
    while (*p && *p != ' ') p++;
    uint64_t fields[12] = {};
    for (int i = 0; i < 12; i++) {
        while (*p == ' ') p++;
        if (!*p) return false;
        char* end = nullptr;
        fields[i] = std::strtoull(p, &end, 10);
        if (end == p) return false;
        p = end;
    }
    ticks = fields[10] + fields[11];  // utime + stime
    return true;
}

void ReadMem(uint64_t& rss_kb, uint64_t& avail_kb, uint64_t& total_kb) {
    rss_kb = avail_kb = total_kb = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        unsigned long long size = 0, resident = 0;
        if (std::fscanf(f, "%llu %llu", &size, &resident) == 2)
            rss_kb = resident * uint64_t(sysconf(_SC_PAGESIZE)) / 1024;
        std::fclose(f);
    }
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            unsigned long long kb = 0;
            if (std::strncmp(line, "MemTotal:", 9) == 0) {
                if (std::sscanf(line + 9, "%llu", &kb) == 1) total_kb = kb;
            } else if (std::strncmp(line, "MemAvailable:", 13) == 0) {
                if (std::sscanf(line + 13, "%llu", &kb) == 1) avail_kb = kb;
            }
        }
        std::fclose(f);
    }
}

// Adreno publishes busy/total milliseconds here. Many production kernels restrict the
// file to root; a failed read simply leaves gpu_percent negative.
float ReadGpu() {
    FILE* f = std::fopen("/sys/class/kgsl/kgsl-3d0/gpubusy", "r");
    if (!f) return -1.0f;
    unsigned long long busy = 0, total = 0;
    int got = std::fscanf(f, "%llu %llu", &busy, &total);
    std::fclose(f);
    if (got != 2 || total == 0) return -1.0f;
    return std::clamp(float(busy) * 100.0f / float(total), 0.0f, 100.0f);
}

void Sample() {
    const bool had_prev = g_have_last;
    auto now = std::chrono::steady_clock::now();
    double elapsed = g_have_last ? std::chrono::duration<double>(now - g_last).count() : 0.0;
    if (g_have_last && elapsed < kSampleSeconds) return;
    const long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) return;
    if (elapsed <= 0.0) elapsed = kSampleSeconds;  // the first pass only records counters

    std::map<int, Prev> next;
    std::vector<std::pair<float, std::string>> cpus;
    double total = 0.0;
    if (DIR* dir = opendir("/proc/self/task")) {
        while (dirent* e = readdir(dir)) {
            int tid = std::atoi(e->d_name);
            if (tid <= 0) continue;
            uint64_t ticks = 0;
            std::string name;
            if (!ReadStat(tid, ticks, name)) continue;
            Prev p;
            p.ticks = ticks;
            p.name = name;
            auto it = g_prev.find(tid);
            if (it != g_prev.end()) {
                p.seen = true;
                double delta = ticks >= it->second.ticks ? double(ticks - it->second.ticks) : 0.0;
                float pct = float(delta / double(hz) / elapsed * 100.0);
                total += pct;
                cpus.emplace_back(pct, name);
            }
            next[tid] = p;
        }
        closedir(dir);
    }
    g_prev.swap(next);
    g_last = now;
    g_have_last = true;

    std::sort(cpus.begin(), cpus.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    g_snap.thread_count = int(cpus.size());
    g_snap.cpu_percent = float(total);
    for (int i = 0; i < 5; i++) {
        if (i < int(cpus.size())) {
            std::snprintf(g_snap.top[i].name, sizeof g_snap.top[i].name, "%s", cpus[i].second.c_str());
            g_snap.top[i].cpu = cpus[i].first;
        } else {
            g_snap.top[i] = Thread{};
        }
    }
    ReadMem(g_snap.rss_kb, g_snap.avail_kb, g_snap.total_kb);
    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    g_snap.core_count = cores > 0 ? int(cores) : 1;
    g_snap.gpu_percent = ReadGpu();
    // Percentages need two samples; the first pass only records the counters.
    g_snap.valid = had_prev;
}

}  // namespace

const Snapshot& Get() {
    Sample();
    return g_snap;
}

}  // namespace perfstats

#else

namespace perfstats {

const Snapshot& Get() {
    static const Snapshot empty;
    return empty;
}

}  // namespace perfstats

#endif
