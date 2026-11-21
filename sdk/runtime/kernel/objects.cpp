#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#include <queue>

#include "kernel/kernel.h"

namespace kernel {

// One per blocked multi-object/alertable wait. The waiter parks on this node's own
// condition variable and is linked into every object it watches, so a signal wakes
// just that waiter instead of broadcasting to every thread in the process.
struct WaitNode {
    std::condition_variable cv;
};

namespace {

std::mutex g_waiters_lock;  // guards every Object::multi_waiters list
std::mutex g_dispatch;
std::condition_variable g_cv;                 // alertable waits that are not registered on a thread
std::atomic<uint32_t> g_legacy_waiters{0};
std::atomic<uint64_t> g_stat_waits{0}, g_stat_sets{0}, g_stat_one{0}, g_stat_all{0}, g_stat_legacy{0};
std::atomic<uint64_t> g_stat_multi{0}, g_stat_blocked{0}, g_stat_timeouts{0}, g_stat_immediate{0};

// Lock-free fixed tables for the wait/signal call sites. A collision just shares the
// slot: the profiler only needs the top few names, and the counts still add up.
constexpr uint32_t kSiteSlots = 48;
struct SiteSlot {
    std::atomic<const char*> name{nullptr};
    std::atomic<uint32_t> ret{0};
    std::atomic<uint64_t> count{0};
};
SiteSlot g_wait_sites[kSiteSlots];
SiteSlot g_signal_sites[kSiteSlots];

void CountSite(SiteSlot* table, const char* name, uint32_t ret) {
    if (!name) return;
    const uint32_t h = (uint32_t(uintptr_t(name) >> 3) * 2654435761u) ^ (ret * 40503u);
    for (uint32_t i = 0; i < kSiteSlots; i++) {
        SiteSlot& s = table[(h + i) & (kSiteSlots - 1)];
        const char* cur = s.name.load(std::memory_order_relaxed);
        if (cur == name && s.ret.load(std::memory_order_relaxed) == ret) {
            s.count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (!cur) {
            s.ret.store(ret, std::memory_order_relaxed);
            s.name.store(name, std::memory_order_relaxed);
            s.count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
}

std::vector<SyncSite> TakeSites(SiteSlot* table) {
    std::vector<SyncSite> out;
    for (uint32_t i = 0; i < kSiteSlots; i++) {
        SiteSlot& s = table[i];
        const char* name = s.name.load(std::memory_order_relaxed);
        if (!name) continue;
        const uint64_t n = s.count.exchange(0, std::memory_order_relaxed);
        if (n) out.push_back({name, s.ret.load(std::memory_order_relaxed), n});
    }
    std::sort(out.begin(), out.end(), [](const SyncSite& a, const SyncSite& b) { return a.count > b.count; });
    return out;
}

// The dispatcher lock is still the state lock, but the two lookup maps used to be
// one mutex pair taken on every wait and every signal. Sharding keeps the miss
// path from serialising every guest thread, and the thread-local cache below
// removes the lock from the repeated critical-section lookups entirely.
constexpr uint32_t kShards = 16;

struct HandleShard {
    std::mutex lock;
    std::unordered_map<uint32_t, ObjectRef> map;
};
HandleShard g_handles[kShards];
std::atomic<uint32_t> g_next_handle{0x1000};

struct PtrEntry {
    ObjectRef obj;
    uint32_t serial;
};
struct PtrShard {
    std::mutex lock;
    std::unordered_map<uint32_t, PtrEntry> map;
};
PtrShard g_by_ptr[kShards];
std::atomic<uint32_t> g_serial{1};
constexpr uint32_t kStamp = 0x4A424F4Bu;  // written into WaitListHead.Blink of objects the host tracks

// A thread-local direct-mapped cache for FromPointer. The guest takes and releases
// critical sections thousands of times a frame and looks up the same few dispatcher
// bodies every time; the stamp/serial pair Bind wrote validates a hit, so a
// reinitialised structure or a reused stack slot misses and rebuilds.
struct PtrCacheEntry {
    uint32_t guest = 0;
    uint32_t serial = 0;
    ObjectRef obj;
};
thread_local PtrCacheEntry t_ptr_cache[64];

std::mutex g_names_lock;
std::unordered_map<std::string, std::weak_ptr<Object>> g_names;

}  // namespace

std::mutex& DispatchLock() { return g_dispatch; }

SyncStats TakeSyncStats() {
    SyncStats s;
    s.waits = g_stat_waits.exchange(0, std::memory_order_relaxed);
    s.sets = g_stat_sets.exchange(0, std::memory_order_relaxed);
    s.notify_one = g_stat_one.exchange(0, std::memory_order_relaxed);
    s.notify_all = g_stat_all.exchange(0, std::memory_order_relaxed);
    s.legacy = g_stat_legacy.exchange(0, std::memory_order_relaxed);
    s.multi = g_stat_multi.exchange(0, std::memory_order_relaxed);
    s.blocked = g_stat_blocked.exchange(0, std::memory_order_relaxed);
    s.timeouts = g_stat_timeouts.exchange(0, std::memory_order_relaxed);
    s.immediate = g_stat_immediate.exchange(0, std::memory_order_relaxed);
    return s;
}

std::vector<SyncSite> TakeWaitSites() { return TakeSites(g_wait_sites); }
std::vector<SyncSite> TakeSignalSites() { return TakeSites(g_signal_sites); }

void SignalChanged() {
    if (g_legacy_waiters.load(std::memory_order_relaxed)) {
        g_stat_legacy.fetch_add(1, std::memory_order_relaxed);
        g_cv.notify_all();
    }
}

void NotifyWaiters(Object& o, const char* site) {
    CountSite(g_signal_sites, site, 0);
    if (o.waiters.load(std::memory_order_relaxed)) {
        // An auto-reset event and a mutant hand the signal to one waiter. Waking
        // every waiter made each contended leave a thundering herd: all but one
        // woke, found the object taken, and went back to futex sleep, so one
        // signal cost a wake and a re-wait per blocked thread. One wake keeps a
        // release to a single futex call.
        const bool one = o.type == ObjType::Mutant ||
                         ((o.type == ObjType::Event || o.type == ObjType::Timer) && !o.notification);
        if (one) {
            g_stat_one.fetch_add(1, std::memory_order_relaxed);
            o.cv.notify_one();
        } else {
            g_stat_all.fetch_add(1, std::memory_order_relaxed);
            o.cv.notify_all();
        }
    }
    // A multi-object/alertable waiter is linked into every object it watches and
    // has its own condition variable. Waking just those is what removes the
    // process-wide broadcast that made each signal a futex storm. The atomic count
    // skips the waiter-list lock when there is nothing to wake, which is almost every
    // signal in a title that polls with immediate waits.
    if (o.multi_count.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> wl(g_waiters_lock);
        if (!o.multi_waiters.empty()) {
            g_stat_legacy.fetch_add(1, std::memory_order_relaxed);
            for (WaitNode* n : o.multi_waiters) n->cv.notify_one();
        }
    }
}

uint32_t NewHandle(ObjectRef obj) {
    uint32_t h = g_next_handle.fetch_add(4, std::memory_order_relaxed);
    HandleShard& shard = g_handles[(h >> 2) & (kShards - 1)];
    std::lock_guard<std::mutex> lock(shard.lock);
    shard.map[h] = std::move(obj);
    return h;
}

ObjectRef FromHandle(uint32_t handle) {
    if (handle == 0xFFFFFFFE) return CurrentRef();  // NtCurrentThread pseudo handle
    HandleShard& shard = g_handles[(handle >> 2) & (kShards - 1)];
    std::lock_guard<std::mutex> lock(shard.lock);
    auto it = shard.map.find(handle);
    return it == shard.map.end() ? nullptr : it->second;
}

bool CloseHandle(uint32_t handle) {
    HandleShard& shard = g_handles[(handle >> 2) & (kShards - 1)];
    std::lock_guard<std::mutex> lock(shard.lock);
    return shard.map.erase(handle) != 0;
}

uint32_t DuplicateHandle(uint32_t handle) {
    ObjectRef o = FromHandle(handle);
    return o ? NewHandle(o) : 0;
}

// serial in WaitListHead.Flink, stamp in Blink
static void Stamp(uint32_t guest, uint32_t serial) {
    W32(guest + 8, serial);
    W32(guest + 12, kStamp);
}

void Bind(ObjectRef obj, uint32_t guest) {
    obj->guest = guest;
    uint32_t serial = g_serial.fetch_add(1, std::memory_order_relaxed);
    PtrShard& shard = g_by_ptr[(guest >> 4) & (kShards - 1)];
    std::lock_guard<std::mutex> lock(shard.lock);
    shard.map[guest] = {obj, serial};
    // Publish the stamp before the shard is unlocked: FromPointer on another thread
    // must not see the new map entry with the guest's old serial.
    Stamp(guest, serial);
}

ObjectRef FromPointer(uint32_t guest) {
    if (!guest) return nullptr;
    PtrCacheEntry& ce = t_ptr_cache[(guest >> 4) & 63];
    if (ce.guest == guest && ce.obj && R32(guest + 12) == kStamp && R32(guest + 8) == ce.serial) return ce.obj;
    PtrShard& shard = g_by_ptr[(guest >> 4) & (kShards - 1)];
    std::lock_guard<std::mutex> lock(shard.lock);
    auto it = shard.map.find(guest);
    if (it != shard.map.end() && R32(guest + 12) == kStamp && R32(guest + 8) == it->second.serial) {
        ce = {guest, it->second.serial, it->second.obj};
        return it->second.obj;
    }
    // first sight, or the guest reinitialised the structure: build from the header
    uint8_t type = G<uint8_t>(guest);
    int32_t state = int32_t(R32(guest + 4));
    ObjectRef o;
    switch (type) {
        case 0:
        case 1:
            o = std::make_shared<Object>(ObjType::Event);
            o->notification = type == 0;
            o->signal = state;
            break;
        case 2:
            o = std::make_shared<Object>(ObjType::Mutant);
            o->signal = state;
            break;
        case 4: {  // QueueObject: R12, the packet-carrying port type so NtRemoveIoCompletion/PostIoCompletion accept it
            // packets live host-side, and the port's SignalState must equal its packet count (a Wait on a
            // signalled port with no packet would never block), so it starts empty; entries the guest
            // linked into its own KQUEUE list cannot be carried over
            if (state) LOG_FIRST(8, "objects: guest queue at %08X built with %d entries, starting empty", guest, state);
            o = NewIoCompletion(R32(guest + 0x1C));
            break;
        }
        case 5:
            o = std::make_shared<Object>(ObjType::Semaphore);
            o->signal = state;
            o->limit = int32_t(R32(guest + 0x10));
            break;
        case 8:
        case 9:
            o = std::make_shared<Object>(ObjType::Timer);
            o->notification = type == 8;
            o->signal = state;
            break;
        case 6:
            if (it != shard.map.end()) {
                ce = {guest, it->second.serial, it->second.obj};
                return it->second.obj;  // threads keep their object
            }
            o = std::make_shared<Object>(ObjType::Other);
            break;
        default:
            LOGW("objects: unknown dispatcher type %u at %08X", type, guest);
            if (Current()) LogGuestStack(*Current()->ctx, 64);
            o = std::make_shared<Object>(ObjType::Event);
            o->notification = true;
            o->signal = state;
            break;
    }
    o->guest = guest;
    uint32_t serial = g_serial.fetch_add(1, std::memory_order_relaxed);
    shard.map[guest] = {o, serial};
    Stamp(guest, serial);
    ce = {guest, serial, o};
    return o;
}
ObjectRef FindNamed(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_names_lock);
    auto it = g_names.find(name);
    if (it != g_names.end())
        if (ObjectRef found = it->second.lock()) return found;
    // the object namespace is case-insensitive (OBJ_CASE_INSENSITIVE): fall back to a folded match
    auto fold = [](std::string s) {
        for (char& c : s) c = char(std::toupper(uint8_t(c)));
        return s;
    };
    std::string want = fold(name);
    for (auto& [key, weak] : g_names)
        if (fold(key) == want)
            if (ObjectRef found = weak.lock()) return found;
    return nullptr;
}

void AddNamed(const std::string& name, ObjectRef obj) {
    std::lock_guard<std::mutex> lock(g_names_lock);
    obj->name = name;
    g_names[name] = obj;
}

void SetSignal(Object& o, int32_t v) {
    o.signal = v;
    if (o.guest) W32(o.guest + 4, uint32_t(v));
}

static uint32_t Me() {
    Thread* t = Current();
    return t ? t->ethread : 1;
}

static bool Satisfied(Object& o, uint32_t me) {
    if (o.type == ObjType::Mutant) return o.signal > 0 || o.owner == me;
    return o.signal > 0;
}

static void Consume(Object& o, uint32_t me) {
    switch (o.type) {
        case ObjType::Event:
        case ObjType::Timer:
            if (!o.notification) SetSignal(o, 0);
            break;
        case ObjType::Semaphore:
            SetSignal(o, o.signal - 1);
            break;
        case ObjType::Mutant:
            if (o.owner == me) {
                o.recursion++;
            } else {
                o.owner = me;
                o.recursion = 1;
                SetSignal(o, 0);
            }
            break;
        default:
            break;
    }
}

int64_t Now100ns() {
    using namespace std::chrono;
    // 1601 to 1970 in 100 ns units
    auto t = duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
    return t / 100 + 116444736000000000ll;
}

// D13: a span multiplied unchecked wraps a far-future wait (due == INT64_MIN, or anything beyond ~292
// years) into the past and times out at once; saturate the deadline at INT64_MAX instead
static int64_t AddSpan100(int64_t now, int64_t span_100ns) {
    if (span_100ns <= 0) return now;
    if (span_100ns > (INT64_MAX - now) / 100) return INT64_MAX;
    return now + span_100ns * 100;
}

int64_t ToDeadline(int64_t due) {
    using namespace std::chrono;
    int64_t now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    // negative due is relative, positive is absolute system time
    if (due < 0) return AddSpan100(now, due == INT64_MIN ? INT64_MAX : -due);
    return AddSpan100(now, due - Now100ns());
}

static uint32_t WaitFor(const std::vector<ObjectRef>& objs, bool wait_all, int64_t timeout, bool alertable,
                        const char* site, uint32_t ret) {
    using namespace std::chrono;
    g_stat_waits.fetch_add(1, std::memory_order_relaxed);
    CountSite(g_wait_sites, site, ret);
    Thread* self = Current();
    uint32_t me = Me();
    bool infinite = timeout == INT64_MAX;
    int64_t deadline = infinite ? 0 : ToDeadline(timeout);
    // A plain single-object wait parks on that object's own condition variable, so a
    // signal only wakes the threads that can actually use it. Every other wait links a
    // node into each object it watches (and into the current thread for APC delivery),
    // so it too is woken only by a signal it can use.
    const bool single = !alertable && objs.size() == 1 && objs[0];
    std::unique_lock<std::mutex> lock(g_dispatch);

    // The common case is a wait that is already satisfied: take it before registering, so an
    // immediate wait costs one dispatcher lock instead of two waiter-list locks and a vector
    // push/erase. This is the title's polling pattern (NtWaitForSingleObjectEx at 0x21B1B9).
    auto try_take = [&]() -> int32_t {
        if (wait_all) {
            bool all = std::all_of(objs.begin(), objs.end(), [&](const ObjectRef& o) { return o && Satisfied(*o, me); });
            if (!all) return -1;
            for (auto& o : objs) Consume(*o, me);
            return int32_t(kWait0);
        }
        for (size_t i = 0; i < objs.size(); i++)
            if (objs[i] && Satisfied(*objs[i], me)) {
                Consume(*objs[i], me);
                return int32_t(kWait0 + uint32_t(i));
            }
        return -1;
    };
    auto apc_pending = [&] {
        if (!alertable || !self) return false;
        std::lock_guard<std::mutex> al(self->apc_lock);
        return !self->apcs.empty();
    };
    if (int32_t r = try_take(); r >= 0) {
        g_stat_immediate.fetch_add(1, std::memory_order_relaxed);
        return uint32_t(r);
    }
    if (apc_pending()) {
        lock.unlock();
        RunApcs(*self);
        return kUserApc;
    }

    WaitNode node;
    std::vector<Object*> registered;
    if (single) {
        objs[0]->waiters.fetch_add(1, std::memory_order_relaxed);
    } else {
        std::lock_guard<std::mutex> wl(g_waiters_lock);
        for (auto& o : objs)
            if (o) {
                o->multi_waiters.push_back(&node);
                o->multi_count.fetch_add(1, std::memory_order_relaxed);
                registered.push_back(o.get());
            }
        if (alertable && self) {
            self->multi_waiters.push_back(&node);
            self->multi_count.fetch_add(1, std::memory_order_relaxed);
            registered.push_back(self);
        }
        g_stat_multi.fetch_add(1, std::memory_order_relaxed);
    }
    auto release_waiter = [&] {
        if (single) {
            objs[0]->waiters.fetch_sub(1, std::memory_order_relaxed);
        } else {
            std::lock_guard<std::mutex> wl(g_waiters_lock);
            for (Object* o : registered) {
                auto& v = o->multi_waiters;
                v.erase(std::remove(v.begin(), v.end(), &node), v.end());
                o->multi_count.fetch_sub(1, std::memory_order_relaxed);
            }
        }
    };
    std::condition_variable* cv = single ? &objs[0]->cv : &node.cv;
    bool parked = false;
    for (;;) {
        if (int32_t r = try_take(); r >= 0) {
            release_waiter();
            if (!parked) g_stat_immediate.fetch_add(1, std::memory_order_relaxed);
            return uint32_t(r);
        }
        if (apc_pending()) {
            release_waiter();
            lock.unlock();
            RunApcs(*self);
            return kUserApc;
        }
        if (!infinite) {
            int64_t now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
            if (now >= deadline) {
                release_waiter();
                g_stat_timeouts.fetch_add(1, std::memory_order_relaxed);
                return kTimeout;
            }
            int64_t rem = deadline - now;
            // bounded so an alertable wait notices a new APC
            if (alertable) rem = std::min<int64_t>(rem, 50000000);
            if (!parked) {
                parked = true;
                g_stat_blocked.fetch_add(1, std::memory_order_relaxed);
            }
            cv->wait_for(lock, nanoseconds(rem));
        } else if (alertable) {
            if (!parked) {
                parked = true;
                g_stat_blocked.fetch_add(1, std::memory_order_relaxed);
            }
            cv->wait_for(lock, milliseconds(50));
        } else {
            if (!parked) {
                parked = true;
                g_stat_blocked.fetch_add(1, std::memory_order_relaxed);
            }
            cv->wait(lock);
        }
    }
}

uint32_t Wait(const std::vector<ObjectRef>& objs, bool wait_all, int64_t timeout, bool alertable, const char* site,
              uint32_t ret) {
    SuspendPoint();
    uint32_t r = WaitFor(objs, wait_all, timeout, alertable, site, ret);
    SuspendPoint();
    return r;
}

int32_t SetEvent(Object& o, const char* site) {
    g_stat_sets.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    // An event that is already set has no waiter left to wake: anyone arriving now
    // sees it set and consumes it under this same lock. Skipping the wake here removes
    // the redundant signals a title emits when it sets the same event repeatedly.
    if (old > 0) {
        CountSite(g_signal_sites, site, 0);
        return old;
    }
    SetSignal(o, 1);
    NotifyWaiters(o, site);
    return old;
}

int32_t ResetEvent(Object& o) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    SetSignal(o, 0);
    return old;
}

int32_t PulseEvent(Object& o) {
    // waiters already blocked cannot be told apart here, so a pulse behaves like set for one pass
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    SetSignal(o, 1);
    NotifyWaiters(o, "PulseEvent");
    return old;
}

int32_t ReleaseSemaphore(Object& o, int32_t count, uint32_t& status) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    if (o.limit && old + count > o.limit) {
        status = kSemaphoreLimitExceeded;
        return old;
    }
    SetSignal(o, old + count);
    status = kSuccess;
    NotifyWaiters(o, "ReleaseSemaphore");
    return old;
}

int32_t ReleaseMutant(Object& o, uint32_t& status) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    uint32_t me = Me();
    if (o.owner != me) {
        status = kMutantNotOwned;
        return o.signal;
    }
    int32_t old = o.signal;
    if (--o.recursion == 0) {
        o.owner = 0;
        SetSignal(o, 1);
        NotifyWaiters(o, "ReleaseMutant");
    }
    status = kSuccess;
    return old;
}

// timers and DPCs

namespace {

struct TimerEntry {
    int64_t deadline;
    uint64_t seq;
    ObjectRef timer;
    int32_t period_ms;
    uint32_t dpc;
    std::weak_ptr<Thread> apc_thread;
    uint32_t apc_routine, apc_context;
    bool operator>(const TimerEntry& o) const { return deadline > o.deadline; }
};

std::mutex g_timer_lock;
std::condition_variable g_timer_cv;
std::priority_queue<TimerEntry, std::vector<TimerEntry>, std::greater<TimerEntry>> g_timers;
std::unordered_map<Object*, uint64_t> g_timer_seq;  // latest arm per timer, older entries are stale
uint64_t g_seq = 1;
bool g_timer_thread = false;

std::mutex g_dpc_lock;
std::condition_variable g_dpc_cv;
std::deque<std::array<uint32_t, 3>> g_dpcs;
bool g_dpc_thread = false;

}  // namespace

void RunDpcs(X86Context& ctx) {
    for (;;) {
        std::array<uint32_t, 3> d;
        {
            std::unique_lock<std::mutex> lock(g_dpc_lock);
            g_dpc_cv.wait(lock, [] { return !g_dpcs.empty(); });
            d = g_dpcs.front();
            g_dpcs.pop_front();
        }
        uint32_t dpc = d[0];
        G<uint8_t>(dpc + 2) = 0;  // Inserted
        uint32_t routine = R32(dpc + 0x0C), context = R32(dpc + 0x10);  // KDPC.DeferredRoutine and DeferredContext
        if (routine) CallGuest(ctx, routine, {dpc, context, d[1], d[2]});
    }
}

void QueueDpc(uint32_t dpc, uint32_t arg1, uint32_t arg2) {
    std::lock_guard<std::mutex> lock(g_dpc_lock);
    W32(dpc + 0x14, arg1);  // KDPC.SystemArgument1 and 2
    W32(dpc + 0x18, arg2);
    g_dpcs.push_back({dpc, arg1, arg2});
    g_dpc_cv.notify_one();
    if (!g_dpc_thread) {
        g_dpc_thread = true;
        StartHostThread("dpc", [](X86Context& ctx) { RunDpcs(ctx); });
    }
}

static void TimerLoop() {
    using namespace std::chrono;
    std::unique_lock<std::mutex> lock(g_timer_lock);
    for (;;) {
        if (g_timers.empty()) {
            g_timer_cv.wait(lock);
            continue;
        }
        int64_t now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
        TimerEntry e = g_timers.top();
        if (e.deadline > now) {
            // D13: a saturated deadline would overflow wait_for's own now + span; the cv is notified on every new timer
            g_timer_cv.wait_for(lock, nanoseconds(std::min<int64_t>(e.deadline - now, 3600ll * 1000000000ll)));
            continue;
        }
        g_timers.pop();
        auto it = g_timer_seq.find(e.timer.get());
        if (it == g_timer_seq.end() || it->second != e.seq) continue;
        {
            std::lock_guard<std::mutex> dl(g_dispatch);
            SetSignal(*e.timer, 1);
            NotifyWaiters(*e.timer, "Timer");
        }
        if (e.dpc) QueueDpc(e.dpc, uint32_t(Now100ns()), uint32_t(Now100ns() >> 32));
        if (auto t = e.apc_thread.lock(); t && e.apc_routine)
            QueueApc(*t, e.apc_routine, e.apc_context, uint32_t(Now100ns()), uint32_t(Now100ns() >> 32));
        if (e.period_ms > 0) {
            e.deadline += int64_t(e.period_ms) * 1000000;
            g_timers.push(e);
        } else {
            g_timer_seq.erase(e.timer.get());
        }
    }
}

void SetTimer(ObjectRef timer, int64_t due, int32_t period_ms, uint32_t dpc, std::shared_ptr<Thread> apc_thread,
              uint32_t apc_routine, uint32_t apc_context) {
    std::lock_guard<std::mutex> lock(g_timer_lock);
    if (!g_timer_thread) {
        g_timer_thread = true;
        std::thread(TimerLoop).detach();
    }
    {
        std::lock_guard<std::mutex> dl(g_dispatch);
        SetSignal(*timer, 0);
    }
    uint64_t seq = g_seq++;
    g_timer_seq[timer.get()] = seq;
    g_timers.push({ToDeadline(due), seq, timer, period_ms, dpc, apc_thread, apc_routine, apc_context});
    g_timer_cv.notify_all();
}

bool CancelTimer(Object& timer) {
    std::lock_guard<std::mutex> lock(g_timer_lock);
    return g_timer_seq.erase(&timer) != 0;
}

}  // namespace kernel
