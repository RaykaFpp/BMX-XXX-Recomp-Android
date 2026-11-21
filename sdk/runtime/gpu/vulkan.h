#pragma once
// Vulkan renderer seam for the non-Windows (native Linux) build. The Direct3D 12 backend in
// d3d12.cpp owns the Windows side; this header is what the SDL3 app layer (runtime/app/main_sdl.cpp)
// uses to hand the Vulkan instance/surface it made to the backend in vulkan.cpp, and to get the
// handles it needs for ImGui_ImplVulkan_Init back out. Nothing here is visible on Windows.
#if !defined(_WIN32)

#include <cstdint>

#include <vulkan/vulkan.h>

#include "gpu/backend.h"

namespace gpu {

// Instance extensions the window system needs (SDL_Vulkan_GetInstanceExtensions), handed over
// before the instance is created. Optional only for a headless run with no surface at all.
void SetVulkanInstanceExtensions(const char* const* extensions, uint32_t count);

// The backend-owned Vulkan instance: created on the first call (with the extensions above plus
// VK_KHR_surface), stable for the rest of the process, destroyed by the backend's teardown.
// The app layer creates its surface with this instance (SDL_Vulkan_CreateSurface).
VkInstance VulkanInstance();

// The surface the app layer created with VulkanInstance(), handed over before Backend::Init
// (the SDL app layer calls this before kernel::Boot). The backend builds its swapchain on it
// and destroys surface and instance at teardown; the app layer never destroys either.
void SetVulkanSurface(VkInstance instance, VkSurfaceKHR surface);
VkSurfaceKHR VulkanSurface();

// Android lifecycle. The window thread calls VulkanSurfaceLost() when the activity loses
// its ANativeWindow (before surfaceDestroyed), and VulkanSurfaceCreated() with a surface
// made by SDL_Vulkan_CreateSurface once one exists again. Both only publish intent; the
// render thread retires the old swapchain/surface and builds the new one in its next
// Present, so no Vulkan object is touched from the UI thread while a frame is in flight.
void VulkanSurfaceLost();
void VulkanSurfaceCreated(VkSurfaceKHR surface);
// The render thread has retired the old surface and has no replacement to adopt. The
// window thread polls this and calls VulkanSurfaceCreated with a surface made from the
// activity's current ANativeWindow. It is only set after the old surface is destroyed, so
// creating a second surface for the same window cannot fail with NATIVE_WINDOW_IN_USE.
// Cleared by VulkanSurfaceCreated.
bool VulkanSurfaceRecreateRequested();
// The render thread kept a lost VkSurfaceKHR instead of destroying it while Android was
// tearing down its ANativeWindow. While this is set, the window thread must not try to
// build a second surface for the same window (NATIVE_WINDOW_IN_USE); a genuinely new
// window is still fine.
bool VulkanSurfaceRetained();

// A recreated surface changed the swapchain format or image count. ImGui caches both,
// so the app layer must shut its Vulkan backend down and initialise it again. The render
// thread skips UI drawing while the request is outstanding.
bool ImGuiReinitRequested();
void AckImGuiReinit();

// Everything ImGui_ImplVulkan_Init needs. Filled in by Backend::Init; the render thread
// refreshes renderPass/colorFormat/imageCount when it rebuilds the swapchain, so the app
// layer must not cache them across a surface change.
struct VulkanHandles {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily = 0;
    // A pool the backend owns, sized for the overlay; ImGui_ImplVulkan_InitInfo::DescriptorPool.
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    // The swapchain's render pass (one colour attachment, subpass 0, final layout PRESENT_SRC).
    // Dynamic rendering is not used, so ImGui takes the RenderPass path.
    VkRenderPass renderPass = VK_NULL_HANDLE;
    bool dynamicRendering = false;
    VkFormat colorFormat = VK_FORMAT_B8G8R8A8_UNORM;  // the swapchain format actually chosen
    uint32_t minImageCount = 0;                       // ImGui_ImplVulkan_InitInfo::MinImageCount
    uint32_t imageCount = 0;                          // ... and ImageCount
    VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
};
VulkanHandles GetVulkanHandles();

}  // namespace gpu

#endif  // !defined(_WIN32)
