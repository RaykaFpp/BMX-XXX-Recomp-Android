// The host on Linux: SDL3 window, event loop and boot; the game is described
// by app::kGame exactly as on Windows (app/main.cpp). The whole file is the
// non-Windows counterpart of main.cpp and defines the same app:: symbols, so
// exactly one of the two is ever linked (see cmake/XbeRecomp.cmake).
#if !defined(_WIN32)

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#if defined(__ANDROID__)
#include <SDL3/SDL_main.h>  // renames main() to the SDL_main the Java activity looks up
#include <SDL3/SDL_system.h>  // SDL_GetAndroidJNIEnv / SDL_GetAndroidActivity
#include <jni.h>
#endif
#include <vulkan/vulkan.h>

#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_vulkan.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <ucontext.h>
#include <unistd.h>
#include <unwind.h>

#include "app/app.h"
#include "app/platform.h"
#include "common/input_kbm.h"  // kbm::NoteMouse (D11 mouse cache)
#include "common/overlay.h"    // kVersion / kCopyright, the same labels the panel shows
#include "core/diag.h"
#include "core/fault_guard.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"  // gpu::g_capture (F3)
#include "gpu/vulkan.h"
#include "image_symbols.h"
#include "kernel/kernel.h"

namespace app {

namespace {

SDL_Window* g_window = nullptr;
char** g_argv = nullptr;
int g_argc = 0;
// Written on the window thread (creation, resize events, ApplyNow), read on
// any thread: SDL video calls belong to the main thread, guest threads do not.
std::atomic<uint32_t> g_client_w{0}, g_client_h{0};
// Published by the window thread so the render thread (which lays out the overlay) never has to
// call an SDL video function of its own.
std::atomic<float> g_display_scale{1.0f};
std::atomic<bool> g_focus{false};
std::atomic<bool> g_imgui_vulkan{false};
// Cross-thread requests to the window thread, mirroring main.cpp's
// kApplyDisplay / kOpenWindow window messages.
Uint32 g_apply_event = 0, g_open_event = 0;

#if defined(__ANDROID__)
// The activity's surface comes and goes with backgrounding. The window thread creates
// the new VkSurfaceKHR once SDL's ANativeWindow is back and hands it to the backend,
// which retires the old swapchain on the render thread.
// The ANativeWindow the current VkSurfaceKHR was made from. SurfaceView normally hands
// out a new window on resume; comparing it lets a DID_ENTER_FOREGROUND that arrives
// after the surface was already recreated skip a second, needless surface. A new window
// can be used at once; the same window is only reused after the render thread has
// retired the old surface (gpu::VulkanSurfaceRecreateRequested).
void* g_android_surface_window = nullptr;

void* AndroidWindow() {
    if (!g_window) return nullptr;
    return SDL_GetPointerProperty(SDL_GetWindowProperties(g_window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
}

void CreateAndroidSurface() {
    if (!g_window) return;
    // A hidden/minimised activity has no usable ANativeWindow: SDL_Vulkan_CreateSurface
    // on the stale pointer can fault inside the driver.
    if (SDL_GetWindowFlags(g_window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) return;
    VkInstance instance = gpu::VulkanInstance();
    if (instance == VK_NULL_HANDLE) return;
    void* window = AndroidWindow();
    if (!window) {
        // The activity is between surfaceDestroyed and surfaceCreated. DID_ENTER_FOREGROUND
        // or WINDOW_RESIZED will call us again once the window is back.
        return;
    }
    // A different ANativeWindow can be given a new surface immediately: the old
    // VkSurfaceKHR belongs to the window that is gone. The same window must wait until
    // the render thread has retired its surface (g_surface_recreate), or
    // vkCreateAndroidSurfaceKHR would fail with NATIVE_WINDOW_IN_USE.
    if (window == g_android_surface_window &&
        (!gpu::VulkanSurfaceRecreateRequested() || gpu::VulkanSurfaceRetained())) return;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(g_window, instance, nullptr, &surface)) {
        LOGW("vulkan: Android surface not ready yet: %s", SDL_GetError());
        return;
    }
    g_android_surface_window = window;
    gpu::VulkanSurfaceCreated(surface);
    LOGI("vulkan: Android surface created");
}
#endif

std::string Narrow(const wchar_t* wide) {
    std::string out;
    if (!wide) return out;
    for (const wchar_t* p = wide; *p; p++) {
        char32_t c = char32_t(*p);  // wchar_t is one UTF-32 code unit on Linux
        if (c < 0x80) {
            out += char(c);
        } else if (c < 0x800) {
            out += char(0xC0 | (c >> 6));
            out += char(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += char(0xE0 | (c >> 12));
            out += char(0x80 | ((c >> 6) & 0x3F));
            out += char(0x80 | (c & 0x3F));
        } else {
            out += char(0xF0 | (c >> 18));
            out += char(0x80 | ((c >> 12) & 0x3F));
            out += char(0x80 | ((c >> 6) & 0x3F));
            out += char(0x80 | (c & 0x3F));
        }
    }
    return out;
}

bool Relaunched() {
    for (int i = 1; i < g_argc; i++)
        if (g_argv[i] && std::strstr(g_argv[i], "--relaunched")) return true;
    return false;
}

// D11: window thread only. SDL_GetMouseState is main-thread-only, so it is sampled
// here, in the event loop, and published through kbm::NoteMouse's atomics; guest
// polling threads read that cache and never call SDL_GetMouseState themselves.
void CacheMouseState() {
    float x = 0.0f, y = 0.0f;
    SDL_MouseButtonFlags buttons = SDL_GetMouseState(&x, &y);
    kbm::NoteMouse(x, y, (buttons & SDL_BUTTON_MASK(SDL_BUTTON_RIGHT)) != 0,
                   (buttons & SDL_BUTTON_MASK(SDL_BUTTON_MIDDLE)) != 0);
}

void CacheClientSize() {
    if (!g_window) return;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(g_window, &w, &h);
    g_client_w = uint32_t(std::max(w, 0));
    g_client_h = uint32_t(std::max(h, 0));
    float scale = SDL_GetWindowDisplayScale(g_window);
    g_display_scale.store(scale > 0.0f ? scale : 1.0f, std::memory_order_relaxed);
}

// F3, as on Windows: dump every guest thread's stack and capture the frame.
void DumpThreads() {
    gpu::g_capture = true;
    for (auto& t : kernel::Threads())
        if (t->ctx) {
            LOGI("thread %X", t->id);
            kernel::LogGuestStack(*t->ctx, 32);
        }
}

// No minidump on Linux: the guest registers and return addresses go to the
// log, then the process dies with the signal, as the Windows filter leaves
// it to the system after writing its dump.

// A host PC inside the recompiled image names the guest entry it belongs to. The guest has no
// unwinder at run time, so this is the only way to place a host fault in the image without a
// symbol server: the public entry and the recompiled body are both in the tables.
const char* GuestPlace(uintptr_t pc, char* out, size_t n) {
    uintptr_t best = 0;
    uint32_t guest = 0;
    const char* kind = nullptr;
    for (const X86FuncMapping* m = X86BodyMappings; m->host; m++) {
        uintptr_t h = reinterpret_cast<uintptr_t>(m->host);
        if (h <= pc && h >= best) {
            best = h;
            guest = m->guest;
            kind = "body";
        }
    }
    for (const X86FuncMapping* m = X86FuncMappings; m->host; m++) {
        uintptr_t h = reinterpret_cast<uintptr_t>(m->host);
        if (h <= pc && h >= best) {
            best = h;
            guest = m->guest;
            kind = "entry";
        }
    }
    if (best) std::snprintf(out, n, "guest %08X+0x%llX (%s)", guest, (unsigned long long)(pc - best), kind);
    else std::snprintf(out, n, "host %p", reinterpret_cast<void*>(pc));
    return out;
}

struct HostTrace {
    uintptr_t pc[24];
    int count;
};

_Unwind_Reason_Code TraceFrame(struct _Unwind_Context* c, void* arg) {
    HostTrace* t = static_cast<HostTrace*>(arg);
    if (t->count >= int(sizeof t->pc / sizeof t->pc[0])) return _URC_END_OF_STACK;
    t->pc[t->count++] = uintptr_t(_Unwind_GetIP(c));
    return _URC_NO_REASON;
}

}  // namespace

// The loaded module that holds a host PC, read from /proc/self/maps. Without it a fault inside
// the Mali driver or libc reads as "guest 002DECAA+0x4CB44C18 (body)": GuestPlace names the
// nearest recompiled body below the PC, not the library the PC is in, and the G95 crash report
// could not say which module faulted. The base is the first mapping of the same file, so the
// offset lines up with the unstripped .so and addr2line.
#if defined(__linux__) || defined(__ANDROID__)
// /proc/self/maps on Android is far larger than one fixed buffer (every framework library
// adds mappings, and the Vulkan driver is mapped late), so the earlier one-shot read
// truncated before the driver and a driver fault printed "[anon]+0x0". Parse it as a stream
// instead: once for the mapping that holds the PC, once for that file's first mapping (its
// load base, since maps is address-ordered). No allocation and no stdio, because this also
// runs from the crash handler on the 64 KB alternate stack.
namespace mapsdetail {

struct MapsStream {
    int fd = -1;
    char buf[64 * 1024];
    size_t pos = 0, len = 0;
    bool eof = false;

    bool Reset() {
        if (fd >= 0) ::close(fd);
        fd = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        pos = len = 0;
        eof = false;
        return fd >= 0;
    }
    void Close() {
        if (fd >= 0) ::close(fd);
        fd = -1;
    }
    // Next line into out (NUL-terminated, truncated at cap). false at EOF.
    bool Next(char* out, size_t cap) {
        size_t o = 0;
        bool any = false;
        for (;;) {
            if (pos >= len) {
                if (eof) break;
                ssize_t r = ::read(fd, buf, sizeof buf);
                if (r <= 0) { eof = true; break; }
                pos = 0; len = size_t(r);
            }
            any = true;
            char c = buf[pos++];
            if (c == '\n') { out[o] = 0; return true; }
            if (o + 1 < cap) out[o++] = c;
        }
        out[o] = 0;
        return any;
    }
};
MapsStream g_mapsStream;

struct MapsLine {
    uintptr_t lo = 0, hi = 0;
    const char* path = nullptr;
    size_t pathLen = 0;
};

void ParseMapsLine(char* line, MapsLine& r) {
    r = MapsLine{};
    r.lo = uintptr_t(std::strtoull(line, nullptr, 16));
    char* dash = std::strchr(line, '-');
    r.hi = dash ? uintptr_t(std::strtoull(dash + 1, nullptr, 16)) : r.lo;
    char* slash = std::strchr(line, '/');
    if (slash) { r.path = slash; r.pathLen = std::strlen(slash); }
}

}  // namespace mapsdetail
#else
namespace mapsdetail {
struct MapsStream { bool Reset() { return false; } void Close() {} bool Next(char*, size_t) { return false; } };
}  // namespace mapsdetail
#endif

bool HostModuleOf(uintptr_t pc, char* out, size_t n, uintptr_t* baseOut) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!mapsdetail::g_mapsStream.Reset()) {
        std::snprintf(out, n, "?");
        if (baseOut) *baseOut = 0;
        return false;
    }
    char line[4096];
    char path[512] = {};
    size_t pathLen = 0;
    uintptr_t lo = pc;
    bool anon = false;
    while (mapsdetail::g_mapsStream.Next(line, sizeof line)) {
        mapsdetail::MapsLine r;
        mapsdetail::ParseMapsLine(line, r);
        if (pc >= r.lo && pc < r.hi) {
            lo = r.lo;
            if (r.path) {
                pathLen = std::min(r.pathLen, sizeof path - 1);
                std::memcpy(path, r.path, pathLen);
                path[pathLen] = 0;
            } else {
                anon = true;
            }
        }
    }
    uintptr_t base = lo;
    if (pathLen && mapsdetail::g_mapsStream.Reset()) {
        while (mapsdetail::g_mapsStream.Next(line, sizeof line)) {
            mapsdetail::MapsLine r;
            mapsdetail::ParseMapsLine(line, r);
            if (r.path && r.pathLen == pathLen && std::strncmp(r.path, path, pathLen) == 0 && r.lo < base) base = r.lo;
        }
    }
    mapsdetail::g_mapsStream.Close();
    if (pathLen) {
        const char* name = path;
        for (size_t i = 0; i < pathLen; i++)
            if (path[i] == '/') name = path + i + 1;
        std::snprintf(out, n, "%.*s+0x%llX", int(path + pathLen - name), name, (unsigned long long)(pc - base));
        if (baseOut) *baseOut = base;
        return true;
    }
    std::snprintf(out, n, "%s+0x%llX", anon ? "[anon]" : "[unknown]", (unsigned long long)(pc - lo));
    if (baseOut) *baseOut = lo;
    return false;
#else
    std::snprintf(out, n, "?");
    if (baseOut) *baseOut = 0;
    return false;
#endif
}

namespace {

// The faulting host PC is the guest instruction that touched memory, so print it with the fault
// address: a guest address below the committed range names the page the title touched too early.
void CrashHandler(int sig, siginfo_t* info, void* raw) {
    uintptr_t pc = 0;
#if defined(__aarch64__)
    if (raw) pc = uintptr_t(static_cast<ucontext_t*>(raw)->uc_mcontext.pc);
#elif defined(__x86_64__)
    if (raw) pc = uintptr_t(static_cast<ucontext_t*>(raw)->uc_mcontext.gregs[REG_RIP]);
#endif
    char place[96];
    GuestPlace(pc, place, sizeof place);
    char mod[128];
    HostModuleOf(pc, mod, sizeof mod, nullptr);
    const uintptr_t fault = info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    if (fault && base && fault >= base && fault < base + 0x100000000ull) {
        const uint32_t va = uint32_t(fault - base);
        LOGE("signal %d at %p (%s) [%s], fault %p = guest %08X (%s)", sig, reinterpret_cast<void*>(pc), place, mod,
             reinterpret_cast<void*>(fault), va, mem::IsCommitted(va) ? "committed" : "NOT committed");
    } else {
        LOGE("signal %d at %p (%s) [%s], fault %p (host)", sig, reinterpret_cast<void*>(pc), place, mod,
             reinterpret_cast<void*>(fault));
    }
    // The last driver call this thread made: a fault inside vkCreateGraphicsPipelines or
    // vkCreateImage is inside the driver, where the backtrace names no call of ours.
    if (const char* step = diag::LastStep(); step && step[0]) LOGE("gpu step: %s", step);
#if defined(__aarch64__)
    if (raw) {
        auto* uc = static_cast<ucontext_t*>(raw);
        LOGE("  lr %p sp %p fp %p", reinterpret_cast<void*>(uc->uc_mcontext.regs[30]),
             reinterpret_cast<void*>(uc->uc_mcontext.sp), reinterpret_cast<void*>(uc->uc_mcontext.regs[29]));
    }
#endif
    if (kernel::Thread* t = kernel::Current(); t && t->ctx) {
        LOGE("guest thread %X", t->id);
        kernel::LogGuestStack(*t->ctx, 256);
    }
    HostTrace trace{};
    _Unwind_Backtrace(TraceFrame, &trace);
    for (int i = 0; i < trace.count; i++) {
        if (!trace.pc[i]) continue;
        char where[96], whereMod[128];
        GuestPlace(trace.pc[i], where, sizeof where);
        HostModuleOf(trace.pc[i], whereMod, sizeof whereMod, nullptr);
        LOGE("  #%d %p %s [%s]", i, reinterpret_cast<void*>(trace.pc[i]), where, whereMod);
    }
    logx::Flush();
    std::signal(sig, SIG_DFL);
    std::raise(sig);
    _exit(128 + sig);
}

// Window thread only: put the settings' display mode on the SDL window.
// Visibility is preserved: a window held back for a splash or handover
// stays hidden until OpenGameWindow shows it.
void ApplyNow() {
    if (!g_window) return;
#if defined(__ANDROID__)
    // The activity owns the window: it is always fullscreen and landscape, and the
    // display mode/resolution settings have no window-manager counterpart here.
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_window, &ww, &wh);
    CacheClientSize();
    LOGI("display: Android %ux%u (window %dx%d)", g_client_w.load(std::memory_order_relaxed),
         g_client_h.load(std::memory_order_relaxed), ww, wh);
    return;
#endif
    const Settings& s = Get();
    Mode out = Output();
    platform::Size desk = platform::DesktopSize();
    bool hidden = (SDL_GetWindowFlags(g_window) & SDL_WINDOW_HIDDEN) != 0;
    const char* mode_name = s.display_mode == DisplayMode::Fullscreen ? "fullscreen"
                            : s.display_mode == DisplayMode::Borderless ? "borderless" : "windowed";
    bool mode_set = true;
    if (s.display_mode == DisplayMode::Fullscreen) {
        SDL_DisplayMode mode{};
        mode.w = int(s.width ? s.width : desk.width);
        mode.h = int(s.height ? s.height : desk.height);
        mode_set = SDL_SetWindowFullscreenMode(g_window, (s.width && s.height) ? &mode : nullptr);
        SDL_SetWindowFullscreen(g_window, true);
    } else if (s.display_mode == DisplayMode::Borderless) {
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SetWindowBordered(g_window, false);
        SDL_Rect bounds{};
        if (SDL_GetDisplayBounds(SDL_GetDisplayForWindow(g_window), &bounds)) {
            SDL_SetWindowPosition(g_window, bounds.x, bounds.y);
            SDL_SetWindowSize(g_window, bounds.w, bounds.h);
        } else {
            SDL_SetWindowSize(g_window, int(desk.width), int(desk.height));
        }
    } else {  // Windowed
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SetWindowBordered(g_window, true);
        SDL_SetWindowSize(g_window, int(std::max(out.width, 1u)), int(std::max(out.height, 1u)));
        SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(g_window)),
                              SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(g_window)));
    }
    if (hidden) SDL_HideWindow(g_window);
    CacheClientSize();
    // What was asked for, and what the window reports right after asking. On Wayland a
    // size change lands through the compositor's configure, so the drawable here can
    // still be the old size: the SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED log below and the
    // backend's "swapchain %ux%u (window drawable ...)" line are the settled answer.
    LOGI("display: %s, settings %ux%u, output %ux%u, fullscreen mode set %d, window drawable now %ux%u",
         mode_name, s.width, s.height, out.width, out.height, int(mode_set),
         g_client_w.load(std::memory_order_relaxed), g_client_h.load(std::memory_order_relaxed));
}

struct OpenRequest {
    bool apply;
    SDL_Semaphore* done;
};

void DoOpenGameWindow(bool apply) {
    CloseSplash();
    if (apply) ApplyNow();
    SDL_ShowWindow(g_window);
    SDL_RaiseWindow(g_window);
}

// The Vulkan backend owns the device; once its Init has run (on a guest
// thread), finish the ImGui Vulkan backend on this thread under UiLock.
void TryInitImGuiVulkan() {
    if (g_imgui_vulkan.load(std::memory_order_relaxed) || !ImGui::GetCurrentContext()) return;
    const gpu::VulkanHandles& h = gpu::GetVulkanHandles();
    if (h.device == VK_NULL_HANDLE || h.renderPass == VK_NULL_HANDLE) return;
    std::lock_guard lock(UiLock());
    if (g_imgui_vulkan.load(std::memory_order_relaxed)) return;
    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = h.instance;
    info.PhysicalDevice = h.physicalDevice;
    info.Device = h.device;
    info.QueueFamily = h.graphicsQueueFamily;
    info.Queue = h.graphicsQueue;
    info.PipelineCache = h.pipelineCache;
    info.DescriptorPool = h.descriptorPool;
    info.RenderPass = h.renderPass;
    info.Subpass = 0;
    info.MinImageCount = h.minImageCount;
    info.ImageCount = h.imageCount;
    info.MSAASamples = h.msaaSamples;
    info.UseDynamicRendering = false;
    ImGui_ImplVulkan_Init(&info);
    g_imgui_vulkan.store(true, std::memory_order_relaxed);
    LOGI("imgui: Vulkan backend ready (%u images)", h.imageCount);
}

bool HandleEvent(const SDL_Event& e) {  // window thread; true: quit
    // ImGui first, under the same lock the renderer builds its frame with,
    // as ImGui_ImplWin32_WndProcHandler is in main.cpp's WndProc.
    if (ImGui::GetCurrentContext()) {
        std::lock_guard lock(UiLock());
        ImGui_ImplSDL3_ProcessEvent(&e);
    }
    // Game-specific event hook (Android touch overlay reads finger events here).
    if (app::kGame.event) app::kGame.event(const_cast<SDL_Event*>(&e));
#if defined(__ANDROID__)
    if (e.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        gpu::VulkanSurfaceLost();
        LOGI("vulkan: Android surface going away");
    }
    // A resume or a surfaceChanged can arrive after the surface was destroyed and
    // recreated while we were busy; CreateAndroidSurface compares the ANativeWindow
    // and rebuilds only when it differs (or when WILL_ENTER_BACKGROUND was seen).
    if (e.type == SDL_EVENT_DID_ENTER_FOREGROUND || e.type == SDL_EVENT_WINDOW_RESIZED) CreateAndroidSurface();
#endif
    // GameInfo::message is a Win32-message hook; there are no window
    // messages to offer it here, and games leave it null off Windows.
    if (e.type == g_apply_event) {
        ApplyNow();
        return false;
    }
    if (e.type == g_open_event) {
        auto* req = static_cast<OpenRequest*>(e.user.data1);
        DoOpenGameWindow(req->apply);
        SDL_SignalSemaphore(req->done);
        return false;
    }
    if (e.type == SDL_EVENT_QUIT) return true;
    if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(g_window)) return true;
    // Pixel size / display scale changes refresh the cached drawable size; the
    // Vulkan backend polls it (platform::ClientSize) in ResizeSwapIfNeeded and
    // recreates the swapchain at the new size - on Wayland the swapchain
    // extent is the window size, so this event is what drives fullscreen.
    if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_RESIZED ||
        e.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
        uint32_t was_w = g_client_w.load(std::memory_order_relaxed), was_h = g_client_h.load(std::memory_order_relaxed);
        CacheClientSize();
        if (g_client_w.load(std::memory_order_relaxed) != was_w || g_client_h.load(std::memory_order_relaxed) != was_h)
            LOGI("display: window drawable now %ux%u", g_client_w.load(std::memory_order_relaxed),
                 g_client_h.load(std::memory_order_relaxed));
    }
    if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) g_focus = true;
    if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) g_focus = false;
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
        if (e.key.scancode == SDL_SCANCODE_F3) {
            DumpThreads();
        } else if (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)) {
            // Alt+Enter: desktop fullscreen and back, without rewriting the
            // saved display mode (the F1 panel owns that setting).
            SDL_SetWindowFullscreen(g_window, (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) == 0);
            CacheClientSize();
        }
        // F1/F2 need no host handling: ImGui has the key from ProcessEvent
        // above and the overlay toggles itself in GameInfo::ui.
    }
    return false;
}

}  // namespace

#if defined(__ANDROID__)
namespace {

// The game lives in one outer folder named after app::kGame.name ("BMX3X", or "BMX3X"
// for the second image), so the player can see and manage it with a normal file manager:
// /storage/emulated/0/<name> or <SD card>/<name>. The app-specific directory
// (Android/data/<package>/files) still exists and holds root.txt, the small pointer to the
// chosen folder, plus the previous location of the game for migration.
std::string TrimPath(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    return s.substr(i);
}

bool CanWrite(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return false;
    const std::filesystem::path probe = dir / ".sims2_write_test";
    {
        std::ofstream f(probe);
        if (!f) return false;
        f << "ok";
    }
    std::filesystem::remove(probe, ec);
    return true;
}

bool EnsureWritable(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return !ec && CanWrite(dir);
}

// A folder is the game when it is either the extracted copy itself (default.xbe, DATA,
// movies, or assets/default.xbe) or a BMX3X folder holding an assets folder. This is only
// used to pick between candidate folders before the loader runs.
bool LooksLikeGame(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return false;
    if (std::filesystem::is_regular_file(dir / "assets" / IMAGE_XBE, ec)) return true;
    if (std::filesystem::is_regular_file(dir / IMAGE_XBE, ec)) return true;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_directory(ec)) continue;
        std::string name = e.path().filename().string();
        for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (name == "assets" || name == "data" || name == "movies") return true;
    }
    return false;
}

// Rename is instant on one volume; across the internal/SD boundary it fails and the copy
// takes over. An existing destination is never overwritten, so running the migration twice
// cannot lose the newer copy.
void MoveInto(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code ec;
    if (!std::filesystem::exists(from, ec) || std::filesystem::exists(to, ec)) return;
    std::filesystem::rename(from, to, ec);
    if (!ec) return;
    ec.clear();
    std::filesystem::copy(from, to,
                          std::filesystem::copy_options::recursive | std::filesystem::copy_options::copy_symlinks,
                          ec);
    if (!ec) std::filesystem::remove_all(from, ec);
}

void MigrateLegacy(const std::filesystem::path& base, const std::filesystem::path& root) {
    if (base == root) return;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(base, ec)) {
        std::string lower;
        for (char c : e.path().filename().string()) lower += char(std::tolower(static_cast<unsigned char>(c)));
        // The old game data (either the assets folder or a flat copy) and the host folders
        // settings and friends. root.txt stays behind: it is the pointer, not the game.
        const bool move = lower == "assets" || lower == "data" || lower == "movies" || lower == "default.xbe" ||
                          lower == "hdd" || lower == "settings.toml" || lower == "logs" ||
                          lower == "shadercache" || lower == "captures";
        if (move) MoveInto(e.path(), root / e.path().filename());
    }
}

std::filesystem::path PickAndroidRoot() {
    std::filesystem::path base;
    if (const char* ext = SDL_GetAndroidExternalStoragePath(); ext && *ext)
        base = std::filesystem::path(ext);
    else if (const char* in = SDL_GetAndroidInternalStoragePath(); in && *in)
        base = std::filesystem::path(in);
    else
        base = std::filesystem::current_path();

    // The outer folder is per image, so the two games never share or overwrite each other.
    const std::string folder = Narrow(kGame.name);
    const std::filesystem::path primary = std::filesystem::path("/storage/emulated/0") / folder;
    std::vector<std::filesystem::path> candidates;

    // An explicit path in root.txt always wins: that is how a player moves the game to an SD
    // card (or anywhere else) without rebuilding. The file sits in the app-specific folder and
    // is written on the first successful launch. A pointer that merely repeats the primary path
    // is treated as "no override", so moving the data to an SD card still works automatically.
    std::filesystem::path explicit_root;
    std::ifstream pointer(base / "root.txt");
    std::string line;
    if (pointer && std::getline(pointer, line)) {
        std::string path = TrimPath(line);
        if (!path.empty()) {
            explicit_root = std::filesystem::path(path);
            if (!explicit_root.is_absolute()) explicit_root = base / explicit_root;
        }
    }
    const bool forced = !explicit_root.empty() && explicit_root != primary;
    if (forced) candidates.push_back(explicit_root);
    const size_t explicit_count = candidates.size();
    candidates.push_back(primary);
    // Removable volumes are mounted as /storage/<UUID>; include their game folder too. The
    // primary one is already above, and "self" is the app's own namespace.
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator("/storage", ec)) {
        if (!e.is_directory(ec)) continue;
        const std::string name = e.path().filename().string();
        if (name == "emulated" || name == "self") continue;
        candidates.push_back(e.path() / folder);
    }

    // 1. An explicit folder, if it can be written.
    // 2. Any folder that already contains the game, so an SD-card copy is used automatically
    //    even when the primary BMX3X folder exists but is empty.
    // 3. The primary folder, created on first run.
    // 4. Any writable removable volume.
    // 5. The app-specific folder, which needs no permission at all.
    std::filesystem::path chosen;
    if (explicit_count && EnsureWritable(candidates[0])) chosen = candidates[0];
    if (chosen.empty())
        for (size_t i = explicit_count; i < candidates.size(); i++)
            if (LooksLikeGame(candidates[i]) && CanWrite(candidates[i])) {
                chosen = candidates[i];
                break;
            }
    if (chosen.empty())
        for (size_t i = explicit_count; i < candidates.size(); i++)
            if (EnsureWritable(candidates[i])) {
                chosen = candidates[i];
                break;
            }
    if (chosen.empty()) return base;

    // First run after an update: the old Android/data folder still holds the game. Move it
    // into the new outer folder once; later launches find the destination already there.
    MigrateLegacy(base, chosen);
    if (chosen != base) {
        std::error_code write_ec;
        std::ofstream out(base / "root.txt", std::ios::trunc);
        if (out) out << chosen.string() << "\n";
    }
    return chosen;
}

}  // namespace
#endif

std::filesystem::path ExeDir() {
#if defined(__ANDROID__)
    // /proc/self/exe is app_process, and the APK's lib directory is read-only. PickAndroidRoot
    // resolves the outer BMX3X folder once per process; every path built from ExeDir (assets,
    // settings, logs, hdd, shader cache, captures) follows it.
    static const std::filesystem::path root = PickAndroidRoot();
    return root;
#else
    char self[4096] = {};
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n <= 0) return std::filesystem::current_path();
    return std::filesystem::path(std::string(self, size_t(n))).parent_path();
#endif
}

int Instance() {
    static const int n = [] {
        auto clamp = [](int v) { return std::max(0, std::min(8, v)); };
        for (int i = 1; i < g_argc; i++) {
            if (!g_argv[i]) continue;
            // D10: the documented forms are "--instance 2" (two argv entries) and
            // "--instance=2"; the old strstr(p + 10) read the empty string / "=2"
            // for both and silently yielded instance 0. The glued "--instance2"
            // that used to be the only working form is still accepted.
            if (std::strcmp(g_argv[i], "--instance") == 0) {
                if (i + 1 < g_argc && g_argv[i + 1]) return clamp(std::atoi(g_argv[i + 1]));
                return 0;
            }
            if (std::strncmp(g_argv[i], "--instance=", 11) == 0) return clamp(std::atoi(g_argv[i] + 11));
            if (std::strncmp(g_argv[i], "--instance", 10) == 0 && g_argv[i][10] >= '0' && g_argv[i][10] <= '9')
                return clamp(std::atoi(g_argv[i] + 10));
        }
        return 0;
    }();
    return n;
}

void* Window() { return g_window; }

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void ApplyDisplay() {
    if (!g_window || !g_apply_event) return;
    SDL_Event e{};
    e.type = g_apply_event;
    SDL_PushEvent(&e);
}

void OpenGameWindow(bool apply) {
    if (!g_window) return;
    if (!g_open_event) {
        DoOpenGameWindow(apply);
        return;
    }
    // SendMessage on Windows: returns once the window is up.
    SDL_Semaphore* done = SDL_CreateSemaphore(0);
    OpenRequest req{apply, done};
    SDL_Event e{};
    e.type = g_open_event;
    e.user.data1 = &req;
    if (!SDL_PushEvent(&e)) {
        DoOpenGameWindow(apply);
        SDL_DestroySemaphore(done);
        return;
    }
    SDL_WaitSemaphore(done);
    SDL_DestroySemaphore(done);
}

void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    auto period = std::chrono::nanoseconds(1000000000ull / kFixedFps);
    auto now = clock::now();
    next += period;
    if (next < now - period) next = now;
    while (clock::now() + std::chrono::milliseconds(2) < next) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    while (clock::now() < next) std::this_thread::yield();
}

namespace platform {

NativeWindow NativeHandle() { return g_window; }

SDL_Window* SdlWindow() { return g_window; }

Size ClientSize() { return {g_client_w.load(std::memory_order_relaxed), g_client_h.load(std::memory_order_relaxed)}; }

float DisplayScale() { return g_display_scale.load(std::memory_order_relaxed); }

Size DesktopSize() {
    SDL_DisplayID display = g_window ? SDL_GetDisplayForWindow(g_window) : SDL_GetPrimaryDisplay();
    if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display)) return {uint32_t(mode->w), uint32_t(mode->h)};
    return {1280, 720};
}

bool HasFocus() { return g_focus.load(std::memory_order_relaxed); }

bool IsVisible() { return g_window && (SDL_GetWindowFlags(g_window) & SDL_WINDOW_HIDDEN) == 0; }

bool IsMinimized() { return g_window && (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED) != 0; }

void SetVisible(bool visible) {
    if (!g_window) return;
    if (visible) SDL_ShowWindow(g_window);
    else SDL_HideWindow(g_window);
}

void Raise() {
    if (g_window) SDL_RaiseWindow(g_window);
}

void SetCursorVisible(bool visible) {
    if (visible) SDL_ShowCursor();
    else SDL_HideCursor();
}

bool CursorVisible() { return SDL_CursorVisible(); }

HdrInfo QueryHdr() {
    // No HDR swap chain exists in the Vulkan build; say so, never pretend.
    return {false, false, 0, "HDR is not available on Linux"};
}

void NotifyGpuLost(const char* detail) {
#if defined(__ANDROID__)
    // SDL_GetAndroidActivity() is SDLActivity.getContext(), i.e. the real
    // Bmx3xActivity. The render thread is attached to the JVM by SDL, so JNI is
    // safe here; the activity posts the dialog to its own UI thread.
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        LOGE("gpu: no JNI env/activity for the device-lost notice");
        return;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID mid = cls ? env->GetMethodID(cls, "onGpuDeviceLost", "(Ljava/lang/String;)V") : nullptr;
    if (mid) {
        jstring msg = env->NewStringUTF(detail ? detail : "GPU device lost");
        env->CallVoidMethod(activity, mid, msg);
        if (msg) env->DeleteLocalRef(msg);
        if (env->ExceptionCheck()) env->ExceptionClear();
    } else {
        LOGE("gpu: Bmx3xActivity.onGpuDeviceLost not found");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
#else
    LOGE("gpu: %s (device lost; restart the game)", detail ? detail : "GPU device lost");
#endif
}

// Calls one void(String) method on the activity. Returns false when there is no JNI
// activity to call (desktop, or a launch without one).
static bool CallActivityString(const char* method, const char* detail, const char* fallback) {
#if defined(__ANDROID__)
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        LOGE("gpu: no JNI env/activity for %s", method);
        return false;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID mid = cls ? env->GetMethodID(cls, method, "(Ljava/lang/String;)V") : nullptr;
    bool ok = false;
    if (mid) {
        jstring msg = env->NewStringUTF(detail ? detail : fallback);
        env->CallVoidMethod(activity, mid, msg);
        if (msg) env->DeleteLocalRef(msg);
        ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
    } else {
        LOGE("gpu: Bmx3xActivity.%s not found", method);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return ok;
#else
    LOGE("gpu: %s (%s)", detail ? detail : fallback, method);
    return false;
#endif
}

bool NotifyGpuDriverBug(const char* detail) {
    // Must reach Java before the slow fault dump: the journal is already on disk, and the
    // activity schedules the relaunch that applies it. The caller exits right after.
    return CallActivityString("onGpuDriverBug", detail, "pipeline");
}

void NotifyGpuRecovered(const char* detail) {
    CallActivityString("onGpuRecovered", detail, "Graphics driver workaround applied");
}

void NotifyGpuSkipped(const char* detail) {
    // A skipped final present leaves the last frame on screen, so this is the one
    // workaround the player has to be told about: the activity's dialog offers the
    // restart and names the settings panel's Clear graphics workarounds.
    CallActivityString("onGpuSkipped", detail, "the final present");
}

void QuitGame() {
#if defined(__ANDROID__)
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        LOGE("quit: no JNI env/activity for the exit prompt");
        return;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID mid = cls ? env->GetMethodID(cls, "onQuitRequested", "()V") : nullptr;
    if (mid) {
        env->CallVoidMethod(activity, mid);
        if (env->ExceptionCheck()) env->ExceptionClear();
    } else {
        LOGE("quit: Bmx3xActivity.onQuitRequested not found");
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
#else
    LOGE("quit: the exit prompt is an Android-only path");
#endif
}

}  // namespace platform

}  // namespace app

int main(int argc, char** argv) {
    app::g_argc = argc;
    app::g_argv = argv;
    // SA_SIGINFO gives the handler the faulting host PC and the fault address; a plain signal()
    // handler only knows the signal number, which cannot place a crash in the recompiled image.
    // faultguard owns the five handlers: while a guarded driver call is active it turns the
    // fault into a failure (the Mali compiler crash at vkCreateGraphicsPipelines), and every
    // other fault goes to CrashHandler below unchanged.
    faultguard::Init(&app::CrashHandler);
    // One log a session: a relaunch into another image carries on its predecessor's.
    bool relaunched = app::Relaunched();
    std::string log = app::kGame.log;
    if (app::Instance() > 1) log += "-" + std::to_string(app::Instance());
    logx::Init((app::ExeDir() / "logs").string(), log, relaunched);
#if defined(__ANDROID__)
    // diag::Perf() caches its environment lookup on first use; on-device the log is the
    // only window into the present path, and Info lines still stay hidden in a release
    // build. One present summary a second is cheap and separates a black guest frame
    // from a black blit.
    if (!std::getenv("XBE_PERF")) setenv("XBE_PERF", "1", 0);
    // The settings panel's Capture frame button and the read-back burst capture write under
    // captures/ beside the game data. On a phone there is no shell to set the variable.
    if (!std::getenv("XBE_CAPTURE_DIR")) setenv("XBE_CAPTURE_DIR", "captures", 0);
#endif
    LOGR("%s  |  %s", app::kGame.version, overlay::kCopyright);
    {
        // The base addr2line needs: a crash log's "libmain.so+0x..." only resolves against the
        // unstripped build when the load address is known, and ASLR picks a new one per run.
        char mod[128];
        uintptr_t base = 0;
        app::HostModuleOf(reinterpret_cast<uintptr_t>(&app::CrashHandler), mod, sizeof mod, &base);
        LOGI("host: crash handler in %s, base %p", mod, reinterpret_cast<void*>(base));
    }
    app::Load();
    if (app::kGame.init) app::kGame.init();
    if (relaunched && !logx::kVerbose) LOGR("Relaunched: %s", IMAGE_XBE);
    else app::LogSystem();

    app::GameFiles game;
    if (!app::FindGame(game)) return 1;

    bool splash = app::OpenSplash(), handover = app::StartHandover();

#if defined(__ANDROID__)
    // SDL blocks the event pump while the activity is paused by default. If the pause
    // lands while the inner SDL_PollEvent loop runs, that block can happen before the
    // queued WILL_ENTER_BACKGROUND is returned, so the backend would keep presenting
    // into a surface Android has already destroyed. Keep pumping (SDL uses a 100 ms
    // timeout while paused) so the lifecycle event is always delivered.
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
#endif

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        LOGE("sdl: video failed to start: %s", SDL_GetError());
        return 1;
    }
    app::g_apply_event = SDL_RegisterEvents(2);
    app::g_open_event = app::g_apply_event + 1;

    app::Mode out = app::Output();
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN;
#if defined(__ANDROID__)
    // One fullscreen landscape activity surface; the manifest pins the orientation.
    flags |= SDL_WINDOW_FULLSCREEN;
#else
    if (app::Get().display_mode == app::DisplayMode::Windowed) flags |= SDL_WINDOW_RESIZABLE;
    else if (app::Get().display_mode == app::DisplayMode::Borderless) flags |= SDL_WINDOW_BORDERLESS;
#endif
    if (splash || handover) flags |= SDL_WINDOW_HIDDEN;
    std::string title = app::Narrow(app::kGame.title);
    app::g_window = SDL_CreateWindow(title.c_str(), int(std::max(out.width, 1u)), int(std::max(out.height, 1u)), flags);
    if (!app::g_window) {
        LOGE("sdl: window failed: %s", SDL_GetError());
        return 1;
    }
#if !defined(__ANDROID__)
    SDL_SetWindowPosition(app::g_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
#endif
    app::CacheClientSize();
#if defined(__ANDROID__)
    app::g_focus = true;  // the foreground activity owns input; there is no desktop focus ring
#else
    app::g_focus = SDL_GetKeyboardFocus() == app::g_window;
#endif
    // HDR is honestly off on this platform, from the start.
#if defined(__ANDROID__)
    app::SetHdr({false, false, 0, "HDR is not available on Android"});
#else
    app::SetHdr({false, false, 0, "HDR is not available on Linux"});
#endif

    // Vulkan handshake: the backend owns the instance; SDL names the
    // extensions it needs, the backend creates it, SDL makes the surface.
    uint32_t ext_count = 0;
    char const* const* exts = SDL_Vulkan_GetInstanceExtensions(&ext_count);
    if (!exts) {
        LOGE("sdl: no Vulkan instance extensions: %s", SDL_GetError());
        return 1;
    }
    gpu::SetVulkanInstanceExtensions(exts, ext_count);
    VkInstance instance = gpu::VulkanInstance();
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (instance == VK_NULL_HANDLE || !SDL_Vulkan_CreateSurface(app::g_window, instance, nullptr, &surface)) {
        LOGE("vulkan: surface failed: %s", SDL_GetError());
        return 1;
    }
    gpu::SetVulkanSurface(instance, surface);
#if defined(__ANDROID__)
    app::g_android_surface_window = app::AndroidWindow();
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    // A game's own font, before the backend bakes the atlas (Android's watermark face).
    if (app::kGame.fonts) app::kGame.fonts();
    ImGui_ImplSDL3_InitForVulkan(app::g_window);
    // ImGui_ImplVulkan_Init waits for the backend's device: TryInitImGuiVulkan
    // in the loop below, once gpu::GetVulkanHandles() is valid.

    input::Init();
    if (app::kGame.window) app::kGame.window(app::g_window);
    std::string hdd = app::Instance() > 1 ? "hdd" + std::to_string(app::Instance()) : "hdd";
    if (app::Instance()) SDL_SetWindowTitle(app::g_window, (title + " [" + std::to_string(app::Instance()) + "]").c_str());
    // Behind a splash the window stays hidden until the game's first frame;
    // handed over, it is set up hidden.
    if (handover) {
        app::ApplyNow();
    } else if (!splash) {
        app::ApplyNow();
        SDL_ShowWindow(app::g_window);
    }
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), (app::ExeDir() / hdd).string())) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, app::Narrow(app::kGame.short_title).c_str(),
                                 "The game failed to start, see the log in the logs folder.", app::g_window);
        return 1;
    }

    bool quit = false;
    while (!quit) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 16)) {
            if (app::HandleEvent(e)) quit = true;
            while (!quit && SDL_PollEvent(&e))
                if (app::HandleEvent(e)) quit = true;
        }
        app::CacheMouseState();  // D11: sample SDL mouse state here, on the window thread
#if defined(__ANDROID__)
        // The render thread may have found the surface stale without a lifecycle
        // event reaching us (see VulkanSurfaceRecreateRequested). Once the activity
        // has a window again, build a fresh VkSurfaceKHR for it.
        if (gpu::VulkanSurfaceRecreateRequested() && app::AndroidWindow()) {
            app::CreateAndroidSurface();
        }
#endif
        // A recreated Android surface can change the swapchain format or image count;
        // ImGui caches both. Retire its Vulkan backend and build it again against the
        // new handles before the next frame can use it.
        if (gpu::ImGuiReinitRequested()) {
            if (app::g_imgui_vulkan.load(std::memory_order_relaxed)) {
                std::lock_guard lock(app::UiLock());
                const gpu::VulkanHandles& vh = gpu::GetVulkanHandles();
                if (vh.device != VK_NULL_HANDLE) vkDeviceWaitIdle(vh.device);
                if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplVulkan_Shutdown();
                app::g_imgui_vulkan.store(false, std::memory_order_relaxed);
            }
            gpu::AckImGuiReinit();
        }
        app::TryInitImGuiVulkan();
    }
    // Vulkan teardown handshake (the one main_sdl change in the present fix): the
    // render thread records ImGui draw data into the backend's command buffers, so
    // ImGui's pipeline can still be in flight here. Wait for the device to go idle
    // before ImGui destroys it - validation otherwise reports vkDestroyPipeline
    // on a pipeline still in use by a command buffer at shutdown.
    if (app::g_imgui_vulkan.load(std::memory_order_relaxed)) {
        const gpu::VulkanHandles& vh = gpu::GetVulkanHandles();
        if (vh.device != VK_NULL_HANDLE) vkDeviceWaitIdle(vh.device);
        ImGui_ImplVulkan_Shutdown();
    }
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    // The instance and surface belong to the Vulkan backend and die with it
    // in kernel::Shutdown; the window is the process's, exiting with it.
    logx::Flush();
    kernel::Shutdown(0);
}

#endif  // !defined(_WIN32)
