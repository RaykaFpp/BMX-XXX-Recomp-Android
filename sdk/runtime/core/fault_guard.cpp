#include "core/fault_guard.h"

#if !defined(_WIN32)

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <ucontext.h>
#include <unistd.h>

namespace faultguard {
namespace {

Fallback g_fallback = nullptr;

// The handler runs on this stack, so a driver that faults with a deep (or exhausted)
// stack of its own still reaches it. The handler itself only records registers.
alignas(16) char g_altStack[64 * 1024];

// sigaltstack is per-thread: every thread that may fault (main, render) installs its own.
void InstallAltStack() {
    stack_t ss{};
    ss.ss_sp = g_altStack;
    ss.ss_size = sizeof g_altStack;
    ss.ss_flags = 0;
    sigaltstack(&ss, nullptr);
}

void FaultHandler(int sig, siginfo_t* info, void* raw) {
    detail::State& st = detail::StateRef();
    if (st.active && st.fault) {
        Fault* f = st.fault;
        f->faulted = true;
        f->sig = sig;
        f->addr = info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0;
#if defined(__aarch64__)
        if (raw) {
            auto* uc = static_cast<ucontext_t*>(raw);
            f->pc = uintptr_t(uc->uc_mcontext.pc);
            f->lr = uintptr_t(uc->uc_mcontext.regs[30]);
        }
#elif defined(__x86_64__)
        if (raw) {
            auto* uc = static_cast<ucontext_t*>(raw);
            f->pc = uintptr_t(uc->uc_mcontext.gregs[REG_RIP]);
        }
#endif
        st.active = 0;
        st.fault = nullptr;
        siglongjmp(st.jmp, 1);
    }
    if (g_fallback) g_fallback(sig, info, raw);
    // No fallback, or it returned: the default action, as the crash handler does.
    ::signal(sig, SIG_DFL);
    ::raise(sig);
    _exit(128 + sig);
}

}  // namespace

namespace detail {
State& StateRef() {
    static thread_local State st;
    return st;
}
}  // namespace detail

void Init(Fallback fallback) {
    g_fallback = fallback;
    InstallAltStack();
    struct sigaction sa {};
    sa.sa_sigaction = FaultHandler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE}) sigaction(sig, &sa, nullptr);
}

void InitThread() { InstallAltStack(); }

}  // namespace faultguard

#else

namespace faultguard {
void Init(Fallback) {}
void InitThread() {}
}  // namespace faultguard

#endif  // !defined(_WIN32)
