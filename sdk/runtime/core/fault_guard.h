#pragma once
// A guarded call into a GPU driver. The Mali shader compiler inside
// vkCreateGraphicsPipelines null-derefs on one shader pair (M2101K7BNY / mt6785, driver
// 109051904): the process used to die at the first 3D pipeline. While a guard is active
// the fault is recorded and the call reports failure, so the backend can skip that
// pipeline and keep the game running.
//
// Init() installs one process-wide handler for the crash signals. It consumes a fault
// only while a guard is active on the faulting thread and hands every other signal to
// the app's crash handler, so a real crash still prints the usual report.
#include <cstdint>
#include <setjmp.h>
#include <signal.h>

namespace faultguard {

struct Fault {
    bool faulted = false;
    int sig = 0;
    uintptr_t pc = 0;    // faulting instruction
    uintptr_t addr = 0;  // si_addr (0 for the Mali compiler crash)
    uintptr_t lr = 0;    // aarch64 return address, 0 elsewhere
};

using Fallback = void (*)(int, siginfo_t*, void*);

// Installs the handler for SIGABRT/SIGSEGV/SIGBUS/SIGILL/SIGFPE on an alternate signal
// stack, keeping `fallback` for unguarded faults. Call once from main.
void Init(Fallback fallback);

// Installs the alternate signal stack on the calling thread. Init() does that for its own
// thread; a thread that may call into the driver (the render thread) needs its own, or a
// fault there runs the handler on that thread's normal stack.
void InitThread();

namespace detail {
struct State {
    sigjmp_buf jmp;
    volatile sig_atomic_t active = 0;
    Fault* fault = nullptr;
};
State& StateRef();  // thread_local
}  // namespace detail

// Runs fn() with faults caught on this thread. Returns true when it completed, false
// when it faulted (out then says where). Not reentrant. fn() must be a plain call: a
// fault returns through siglongjmp, so nothing with a destructor may sit between the
// guard and the driver call (keep that call in its own noinline function).
template <class F>
bool Guard(F&& fn, Fault& out) {
    out = Fault{};
#if defined(_WIN32)
    fn();
    return true;
#else
    detail::State& st = detail::StateRef();
    st.fault = &out;
    if (sigsetjmp(st.jmp, 1) != 0) {
        st.active = 0;
        st.fault = nullptr;
        return false;
    }
    st.active = 1;
    fn();
    st.active = 0;
    st.fault = nullptr;
    return true;
#endif
}

}  // namespace faultguard
