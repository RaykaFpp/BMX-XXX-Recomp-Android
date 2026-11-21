#include "common/guest_profiler.h"

// Signal-based sampling: the handler does nothing but publish (pc, tid) into a lock-free
// ring; the background thread maps those host addresses back to guest entries.
#if defined(__linux__) && (defined(__aarch64__) || defined(__x86_64__))

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <signal.h>
#include <string>
#include <sys/syscall.h>
#include <thread>
#include <ucontext.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace guestprof {

namespace {

constexpr uint32_t kRing = 16384;        // slots, a power of two
constexpr uintptr_t kMaxFnSpan = 64 << 10;  // reject gaps larger than this (driver/libc code)
constexpr auto kSampleEvery = std::chrono::milliseconds(10);
constexpr auto kLogEvery = std::chrono::seconds(10);

struct Slot {
    std::atomic<uint32_t> seq{0};
    std::atomic<uintptr_t> pc{0};
    std::atomic<int> tid{0};
    std::atomic<uint32_t> sys{0};   // aarch64 x8 at sample time, meaningful in the syscall wrapper
    std::atomic<uintptr_t> arg1{0}; // x1 at sample time: the second syscall argument (futex op)
};

Slot g_ring[kRing];
std::atomic<uint32_t> g_write{0};
std::atomic<bool> g_running{false};

struct Entry {
    uintptr_t host;
    uintptr_t end;   // next symbol's host address: exact range, no 64 KB guess
    uint32_t guest;  // 0 for a host/HLE symbol
    const char* name;
};
std::vector<Entry> g_map;  // sorted by host: public entries, __imp__ bodies, HLE bodies
std::vector<std::pair<uint32_t, const char*>> g_names;  // sorted by guest address

void Handler(int, siginfo_t*, void* raw) {
    auto* uc = static_cast<ucontext_t*>(raw);
#if defined(__aarch64__)
    uintptr_t pc = uintptr_t(uc->uc_mcontext.pc);
    // Read x8 before syscall(SYS_gettid) below overwrites it: inside libc's syscall
    // wrapper x8 still holds the number the guest is asking the kernel for. x1 is
    // the second argument (for futex: the operation).
    const uint32_t sysno = uint32_t(uc->uc_mcontext.regs[8]);
    const uintptr_t a1 = uintptr_t(uc->uc_mcontext.regs[1]);
#else
    uintptr_t pc = uintptr_t(uc->uc_mcontext.gregs[REG_RIP]);
    const uint32_t sysno = 0;
    const uintptr_t a1 = 0;
#endif
    const int tid = int(syscall(SYS_gettid));
    const uint32_t i = g_write.fetch_add(1, std::memory_order_relaxed);
    Slot& s = g_ring[i & (kRing - 1)];
    s.seq.fetch_add(1, std::memory_order_relaxed);  // odd: write in progress
    s.pc.store(pc, std::memory_order_relaxed);
    s.tid.store(tid, std::memory_order_relaxed);
    s.sys.store(sysno, std::memory_order_relaxed);
    s.arg1.store(a1, std::memory_order_relaxed);
    s.seq.fetch_add(1, std::memory_order_relaxed);  // even: complete
}

std::string ThreadName(int tid) {
    char path[64], buf[64] = {};
    std::snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
    FILE* f = std::fopen(path, "r");
    if (!f) return {};
    size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    return buf;
}

// utime + stime of a thread, in clock ticks. -1 when the thread is gone.
long long ThreadTicks(int tid) {
    char path[64], buf[512];
    std::snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
    FILE* f = std::fopen(path, "r");
    if (!f) return -1;
    size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    if (!n) return -1;
    buf[n] = 0;
    // the comm field can contain spaces and parentheses, so start after the last ')'
    char* p = std::strrchr(buf, ')');
    if (!p) return -1;
    char state = 0;
    unsigned long long v[12] = {};
    int got = std::sscanf(p + 1,
                          " %c %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &state, &v[0],
                          &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11]);
    if (got < 13) return -1;
    return (long long)(v[10] + v[11]);  // utime + stime
}

// A thread that is not on a CPU right now has nothing to say about where the frame time
// goes: sampling every thread made ~99.5% of the samples land in sleeping code. Only 'R'
// (running or runnable) threads get the signal.
bool ThreadRunning(int tid) {
    char path[64], buf[512];
    std::snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    if (!n) return false;
    buf[n] = 0;
    char* p = std::strrchr(buf, ')');
    if (!p || p[1] != ' ') return false;
    return p[2] == 'R';
}

std::vector<int> ListThreads() {
    std::vector<int> out;
    DIR* dir = opendir("/proc/self/task");
    if (!dir) return out;
    while (dirent* e = readdir(dir)) {
        int tid = std::atoi(e->d_name);
        if (tid > 0) out.push_back(tid);
    }
    closedir(dir);
    return out;
}

void SignalThreads(int self) {
    DIR* dir = opendir("/proc/self/task");
    if (!dir) return;
    const pid_t pid = getpid();
    while (dirent* e = readdir(dir)) {
        int tid = std::atoi(e->d_name);
        if (tid <= 0 || tid == self) continue;
        if (!ThreadRunning(tid)) continue;
        syscall(SYS_tgkill, pid, tid, SIGPROF);
    }
    closedir(dir);
}

const char* GuestName(uint32_t va) {
    auto it = std::upper_bound(g_names.begin(), g_names.end(), va,
                               [](uint32_t v, const auto& n) { return v < n.first; });
    if (it == g_names.begin()) return nullptr;
    --it;
    return it->first == va ? it->second : nullptr;
}

const char* EntryName(const Entry& e) {
    if (e.name) return e.name;
    if (e.guest) return GuestName(e.guest);
    return nullptr;
}

// A pc outside every known range is libc, the kernel's host side, the driver, or a runtime
// helper that was not registered in the map. dladdr names the module, and for exported symbols
// the function; the offset still separates the hot loops inside one symbol.
std::string UnmappedName(uintptr_t pc) {
    char buf[320];
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void*>(pc), &info) || !info.dli_fname) {
        std::snprintf(buf, sizeof buf, "<unknown@%llx>", (unsigned long long)pc);
        return buf;
    }
    const char* slash = std::strrchr(info.dli_fname, '/');
    const char* mod = slash ? slash + 1 : info.dli_fname;
    if (info.dli_sname)
        std::snprintf(buf, sizeof buf, "%s!%s+0x%llx", mod, info.dli_sname,
                      (unsigned long long)(pc - reinterpret_cast<uintptr_t>(info.dli_saddr)));
    else
        std::snprintf(buf, sizeof buf, "%s+0x%llx", mod,
                      (unsigned long long)(pc - reinterpret_cast<uintptr_t>(info.dli_fbase)));
    return buf;
}

// AArch64 syscall numbers worth naming: the ones a game loop can plausibly block in.
const char* SyscallName(uint32_t n) {
    switch (n) {
        case 22: return "epoll_pwait";
        case 29: return "ioctl";
        case 57: return "close";
        case 63: return "read";
        case 64: return "write";
        case 73: return "ppoll";
        case 98: return "futex";
        case 101: return "nanosleep";
        case 113: return "clock_gettime";
        case 115: return "clock_nanosleep";
        case 124: return "sched_yield";
        case 131: return "tgkill";
        case 167: return "prctl";
        case 178: return "gettid";
        case 215: return "munmap";
        case 222: return "mmap";
        case 226: return "mprotect";
        case 233: return "madvise";
        case 279: return "memfd_create";
        case 441: return "epoll_pwait2";
        default: return nullptr;
    }
}

// FUTEX_CMD_MASK is 0x7F; the private/shared flag in bit 7 does not change the call.
const char* FutexOpName(uint32_t op) {
    switch (op & 0x7F) {
        case 0: return "wait";
        case 1: return "wake";
        case 2: return "fd";
        case 3: return "requeue";
        case 4: return "cqe";
        case 5: return "wait_requeue";
        case 6: return "wake_op";
        case 7: return "lock_pi";
        case 8: return "unlock_pi";
        case 9: return "wait_bitset";
        case 10: return "wake_bitset";
        case 11: return "requeue_pi";
        case 12: return "cqe_requeue";
        case 13: return "wait_requeue_pi";
        default: return nullptr;
    }
}

// hot: sample count per g_map index. Every sample that lands inside an exact [host, end)
// range is reported, including the HLE bodies that used to fall through as "host code".
void Log(const std::unordered_map<uint32_t, uint64_t>& hot, const std::unordered_map<int, uint64_t>& threads,
         const std::unordered_map<int, long long>& cpu, const std::unordered_map<std::string, uint64_t>& unmapped,
         const std::unordered_map<uint32_t, uint64_t>& syscalls,
         const std::unordered_map<uint32_t, uint64_t>& futex_ops,
         const std::unordered_map<int, uint64_t>& futex_threads, double seconds, uint64_t mapped,
         uint64_t samples) {
    if (!samples) return;
    std::vector<std::pair<uint64_t, uint32_t>> top;  // (count, g_map index)
    top.reserve(hot.size());
    for (const auto& [idx, n] : hot) top.emplace_back(n, idx);
    std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    LOGI("profile: %llu samples in %.1f s, %llu mapped to recompiled guest/HLE code (%.1f%% of samples)",
         (unsigned long long)samples, seconds, (unsigned long long)mapped,
         double(mapped) * 100.0 / double(samples));
    char line[1024];
    size_t used = 0;
    for (size_t i = 0; i < top.size() && i < 15; i++) {
        const Entry& e = g_map[top[i].second];
        const char* name = EntryName(e);
        const double pct = double(top[i].first) * 100.0 / double(mapped);
        int n;
        if (e.guest)
            n = std::snprintf(line + used, sizeof line - used, "%s%08X %s %.1f%%", i ? "  " : "", e.guest,
                              name ? name : "guest", pct);
        else
            n = std::snprintf(line + used, sizeof line - used, "%s%s %.1f%%", i ? "  " : "",
                              name ? name : "host", pct);
        if (n <= 0 || size_t(n) >= sizeof line - used) break;
        used += size_t(n);
    }
    if (used) LOGI("profile: hot entries (of mapped): %s", line);

    // Every thread gets a CPU share, not just the ones that happened to be sampled; a
    // thread that slept through the interval is exactly what the guest's 44 ms is not.
    const long hz = std::max(1L, sysconf(_SC_CLK_TCK));
    std::vector<std::pair<long long, int>> ts;  // (cpu%, tid)
    ts.reserve(cpu.size());
    for (const auto& [tid, ticks] : cpu) {
        long long pct = 0;
        if (ticks >= 0)
            pct = (long long)(double(ticks) * 100.0 / (double(hz) * std::max(seconds, 0.001)));
        ts.emplace_back(pct, tid);
    }
    std::sort(ts.begin(), ts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    used = 0;
    for (size_t i = 0; i < ts.size() && i < 8; i++) {
        std::string name = ThreadName(ts[i].second);
        auto s = threads.find(ts[i].second);
        int n = std::snprintf(line + used, sizeof line - used, "%s%s %lld%% (%llu)", i ? "  " : "",
                              name.empty() ? "?" : name.c_str(), ts[i].first,
                              (unsigned long long)(s == threads.end() ? 0 : s->second));
        if (n <= 0 || size_t(n) >= sizeof line - used) break;
        used += size_t(n);
    }
    if (used) LOGI("profile: threads cpu%% (samples): %s", line);

    // What is left once the recompiled code and the HLE bodies are named. This is where a
    // title that is slow in the guest but not in a guest function actually spends its time.
    std::vector<std::pair<uint64_t, const std::string*>> um;
    um.reserve(unmapped.size());
    for (const auto& [name, n] : unmapped) um.emplace_back(n, &name);
    std::sort(um.begin(), um.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    used = 0;
    for (size_t i = 0; i < um.size() && i < 8; i++) {
        int n = std::snprintf(line + used, sizeof line - used, "%s%s %.1f%%", i ? "  " : "",
                              um[i].second->c_str(), double(um[i].first) * 100.0 / double(samples));
        if (n <= 0 || size_t(n) >= sizeof line - used) break;
        used += size_t(n);
    }
    if (used) LOGI("profile: outside recompiled/HLE code: %s", line);

    // The kernel side of the libc!syscall samples: futex and ioctl mean something very
    // different for a frame, and the exported symbol alone cannot tell them apart.
    // (count, syscall number): the old pair was built from the map's (number, count)
    // order, so it printed the sample count as the syscall number.
    if (!syscalls.empty()) {
        std::vector<std::pair<uint64_t, uint32_t>> sc;
        sc.reserve(syscalls.size());
        uint64_t total = 0;
        for (const auto& [n, c] : syscalls) {
            sc.emplace_back(c, n);
            total += c;
        }
        std::sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        used = 0;
        for (size_t i = 0; i < sc.size() && i < 8; i++) {
            const char* name = SyscallName(sc[i].second);
            char num[24];
            if (!name) {
                std::snprintf(num, sizeof num, "syscall#%u", sc[i].second);
                name = num;
            }
            int n = std::snprintf(line + used, sizeof line - used, "%s%s %.1f%%", i ? "  " : "", name,
                                  double(sc[i].first) * 100.0 / double(total));
            if (n <= 0 || size_t(n) >= sizeof line - used) break;
            used += size_t(n);
        }
        if (used) LOGI("profile: top syscalls (of %llu syscall samples): %s", (unsigned long long)total, line);
    }

    // futex wait and futex wake are the two halves of every lock: a wake storm and a
    // wait storm look identical in the symbol table and need opposite fixes.
    if (!futex_ops.empty()) {
        std::vector<std::pair<uint64_t, uint32_t>> fo;
        fo.reserve(futex_ops.size());
        uint64_t total = 0;
        for (const auto& [op, c] : futex_ops) {
            fo.emplace_back(c, op);
            total += c;
        }
        std::sort(fo.begin(), fo.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        used = 0;
        for (size_t i = 0; i < fo.size() && i < 6; i++) {
            const char* name = FutexOpName(fo[i].second);
            char num[24];
            if (!name) {
                std::snprintf(num, sizeof num, "op#%u", fo[i].second & 0x7F);
                name = num;
            }
            int n = std::snprintf(line + used, sizeof line - used, "%s%s %.1f%%", i ? "  " : "", name,
                                  double(fo[i].first) * 100.0 / double(total));
            if (n <= 0 || size_t(n) >= sizeof line - used) break;
            used += size_t(n);
        }
        if (used) LOGI("profile: futex ops (of %llu futex samples): %s", (unsigned long long)total, line);

        // Which thread issues the futex calls says whether this is the guest's locks,
        // SDL's event loop or the renderer's hand-off.
        std::vector<std::pair<uint64_t, int>> ft;
        ft.reserve(futex_threads.size());
        for (const auto& [tid, c] : futex_threads) ft.emplace_back(c, tid);
        std::sort(ft.begin(), ft.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        used = 0;
        for (size_t i = 0; i < ft.size() && i < 6; i++) {
            std::string name = ThreadName(ft[i].second);
            int n = std::snprintf(line + used, sizeof line - used, "%s%s %.1f%%", i ? "  " : "",
                                  name.empty() ? "?" : name.c_str(),
                                  double(ft[i].first) * 100.0 / double(total));
            if (n <= 0 || size_t(n) >= sizeof line - used) break;
            used += size_t(n);
        }
        if (used) LOGI("profile: futex by thread: %s", line);
    }

    // Host-side dispatcher rates: a high wait rate with a low wake rate is a
    // serialised critical section, a high wake rate is a signal storm.
    const kernel::SyncStats ss = kernel::TakeSyncStats();
    const double inv = seconds > 0.001 ? 1.0 / seconds : 0.0;
    LOGI("profile: sync/s waits %.0f  signals %.0f  wake1 %.0f  wakeAll %.0f  legacy %.0f",
         double(ss.waits) * inv, double(ss.sets) * inv, double(ss.notify_one) * inv,
         double(ss.notify_all) * inv, double(ss.legacy) * inv);
    LOGI("profile: sync waits/s multi %.0f  blocked %.0f  timeouts %.0f  immediate %.0f",
         double(ss.multi) * inv, double(ss.blocked) * inv, double(ss.timeouts) * inv, double(ss.immediate) * inv);
    // The guest call behind the wait: a futex storm named by its export and return address
    // says which lock the title is hammering, not just that libc was in futex.
    auto sites = [&](const char* label, std::vector<kernel::SyncSite> v) {
        if (v.empty()) return;
        char text[768];
        size_t used = 0;
        for (size_t i = 0; i < v.size() && i < 8; i++) {
            int n = std::snprintf(text + used, sizeof text - used, "%s%s@%08X %.0f", i ? "  " : "",
                                  v[i].name ? v[i].name : "?", v[i].ret, double(v[i].count) * inv);
            if (n <= 0 || size_t(n) >= sizeof text - used) break;
            used += size_t(n);
        }
        if (used) LOGI("profile: %s sites/s: %s", label, text);
    };
    sites("wait", kernel::TakeWaitSites());
    sites("signal", kernel::TakeSignalSites());
}

void Run() {
    uint32_t read = g_write.load(std::memory_order_relaxed);
    std::unordered_map<uint32_t, uint64_t> hot;
    std::unordered_map<int, uint64_t> threads;
    std::unordered_map<int, long long> cpu, cpu_prev, cpu_now;
    std::unordered_map<std::string, uint64_t> unmapped;
    std::unordered_map<uint32_t, uint64_t> syscalls;
    std::unordered_map<uint32_t, uint64_t> futex_ops;
    std::unordered_map<int, uint64_t> futex_threads;
    std::unordered_map<uintptr_t, std::string> symcache;
    uint64_t mapped = 0, samples = 0;
    auto lastLog = std::chrono::steady_clock::now();
    const int self = int(syscall(SYS_gettid));
    // Seed the totals so the first ten-second line reports a real share instead of 0%.
    for (int tid : ListThreads()) {
        long long t = ThreadTicks(tid);
        if (t >= 0) cpu_prev[tid] = t;
    }

    while (g_running.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(kSampleEvery);
        SignalThreads(self);

        const uint32_t write = g_write.load(std::memory_order_acquire);
        for (; read != write; read++) {
            Slot& s = g_ring[read & (kRing - 1)];
            const uint32_t a = s.seq.load(std::memory_order_acquire);
            if (a & 1) continue;  // a writer owns this slot
            const uintptr_t pc = s.pc.load(std::memory_order_relaxed);
            const int tid = s.tid.load(std::memory_order_relaxed);
            const uint32_t sysno = s.sys.load(std::memory_order_relaxed);
            const uintptr_t arg1 = s.arg1.load(std::memory_order_relaxed);
            const uint32_t b = s.seq.load(std::memory_order_acquire);
            if (a != b) continue;
            samples++;
            threads[tid]++;
            bool known = false;
            auto it = std::upper_bound(g_map.begin(), g_map.end(), pc,
                                       [](uintptr_t v, const Entry& e) { return v < e.host; });
            if (it != g_map.begin()) {
                --it;
                // exact range: the next symbol's host address. A pc in the gap is a helper,
                // libc or the driver, not the previous function's tail.
                if (pc < it->end) {
                    hot[uint32_t(it - g_map.begin())]++;
                    mapped++;
                    known = true;
                }
            }
            if (!known) {
                if (symcache.size() > 8192) symcache.clear();
                auto n = symcache.find(pc);
                if (n == symcache.end()) n = symcache.emplace(pc, UnmappedName(pc)).first;
                unmapped[n->second]++;
#if defined(__aarch64__)
                // x8 is only a syscall number when the sample is in the wrapper; anywhere
                // else it is whatever the guest code left there. Keep only the numbers the
                // kernel actually uses so one stray x8 does not create a fake entry.
                const std::string& sym = n->second;
                if ((sym.find("syscall") != std::string::npos || sym.find("futex") != std::string::npos) &&
                    sysno <= 500) {
                    syscalls[sysno]++;
                    if (sysno == 98) {  // futex
                        futex_ops[uint32_t(arg1)]++;
                        futex_threads[tid]++;
                    }
                }
#endif
            }
        }

        auto now = std::chrono::steady_clock::now();
        const auto elapsed = now - lastLog;
        if (elapsed >= kLogEvery) {
            const double seconds = std::chrono::duration<double>(elapsed).count();
            // cpu_prev holds the totals from the previous interval, not the deltas: storing a
            // delta here made the next interval subtract a delta from a total and report a
            // share several times too large (the 500-900% threads in the perf5 log).
            cpu.clear();
            cpu_now.clear();
            for (int tid : ListThreads()) {
                long long t = ThreadTicks(tid);
                if (t < 0) continue;
                cpu_now[tid] = t;
                auto p = cpu_prev.find(tid);
                cpu[tid] = p == cpu_prev.end() ? 0 : t - p->second;
            }
            Log(hot, threads, cpu, unmapped, syscalls, futex_ops, futex_threads, seconds, mapped, samples);
            cpu_prev.swap(cpu_now);
            hot.clear();
            threads.clear();
            unmapped.clear();
            syscalls.clear();
            futex_ops.clear();
            futex_threads.clear();
            mapped = samples = 0;
            lastLog = now;
        }
    }
}

}  // namespace

void Start() {
    if (g_running.exchange(true, std::memory_order_acq_rel)) return;
    if (const char* off = std::getenv("BMX3X_NO_PROFILE"); off && off[0] && std::strcmp(off, "0") != 0) {
        g_running.store(false, std::memory_order_relaxed);
        return;
    }
    g_map.clear();
    for (const X86FuncMapping* m = X86FuncMappings; m->host; m++)
        g_map.push_back({reinterpret_cast<uintptr_t>(m->host), 0, m->guest, nullptr});
    for (const X86FuncMapping* m = X86BodyMappings; m->host; m++)
        g_map.push_back({reinterpret_cast<uintptr_t>(m->host), 0, m->guest, nullptr});
    for (const hle::HostSymbol& s : hle::HostSymbols())
        g_map.push_back({reinterpret_cast<uintptr_t>(s.addr), 0, 0, s.name});
    // xboxkrnl exports are host bodies too: without them a title that spends its time in
    // KeQueryPerformanceCounter or a critical section looks like unmapped libc.
    for (uint32_t ord = 0; ord < 400; ord++)
        if (kernel::KernelFn fn = kernel::ExportHost(ord))
            g_map.push_back({reinterpret_cast<uintptr_t>(fn), 0, 0, kernel::ExportName(ord)});
    // Runtime services the generated code calls directly. A sample in the indirect-call
    // dispatch is not a guest function, but naming it says what the guest is waiting on.
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_icall), 0, 0, "x86_icall"});
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_resume), 0, 0, "x86_resume"});
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_kernel), 0, 0, "x86_kernel"});
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_trap), 0, 0, "x86_trap"});
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_priv), 0, 0, "x86_priv"});
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_trace), 0, 0, "x86_trace"});
    // Instructions the translator emits as a service call: a sample here is the guest
    // reading its clock or its CPU id, not a guest function.
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_rdtsc), 0, 0, "x86_rdtsc"});
    g_map.push_back({reinterpret_cast<uintptr_t>(&x86_cpuid), 0, 0, "x86_cpuid"});
    std::sort(g_map.begin(), g_map.end(), [](const Entry& a, const Entry& b) {
        if (a.host != b.host) return a.host < b.host;
        if ((a.guest != 0) != (b.guest != 0)) return a.guest != 0;
        return a.name && !b.name;
    });
    g_map.erase(std::unique(g_map.begin(), g_map.end(),
                            [](const Entry& a, const Entry& b) { return a.host == b.host; }),
                g_map.end());
    // The next symbol's host address is this one's end. The last entry has no successor,
    // so keep the old span bound there rather than claiming everything above it.
    for (size_t i = 0; i < g_map.size(); i++) {
        uintptr_t next = i + 1 < g_map.size() ? g_map[i + 1].host : g_map[i].host + kMaxFnSpan;
        // A large gap is another translation unit, not this function's tail.
        if (next - g_map[i].host > kMaxFnSpan) next = g_map[i].host + kMaxFnSpan;
        // Named runtime services (x86_cpuid, x86_rdtsc, the HLE wrappers) are small functions,
        // but the next registered symbol can be tens of KB away: x86_cpuid at 0x639104 used to
        // claim every sample up to the threaded GPU backend at 0x63a478 and report it as cpuid.
        // A named symbol's tail is never more than a few KB, so cap it and let the gap above it
        // fall through to unmapped rather than be attributed to the wrong function.
        if (g_map[i].name) {
            const uintptr_t named = 4u << 10;
            if (next - g_map[i].host > named) next = g_map[i].host + named;
        }
        g_map[i].end = next;
    }
    g_names.clear();
    for (const X86GuestName* n = X86GuestNames; n->name; n++)
        if (n->guest) g_names.emplace_back(n->guest, n->name);
    std::sort(g_names.begin(), g_names.end());
    if (g_map.empty()) {
        g_running.store(false, std::memory_order_relaxed);
        return;
    }

    struct sigaction sa {};
    sa.sa_sigaction = Handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGPROF, &sa, nullptr) != 0) {
        LOGE("profile: sigaction(SIGPROF) failed, guest sampling off");
        g_running.store(false, std::memory_order_relaxed);
        return;
    }
    std::thread(Run).detach();
    LOGI("profile: sampling %zu host entries (%zu named) at %d Hz", g_map.size(), g_names.size(),
         int(1000 / kSampleEvery.count()));
}

}  // namespace guestprof

#else

namespace guestprof {
void Start() {}
}  // namespace guestprof

#endif
