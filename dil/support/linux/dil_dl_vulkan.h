// libvulkan through dlopen. The Vulkan entry points are fetched the way the loader
// wants: the global ones from vkGetInstanceProcAddr(null), the instance ones once there is an instance, the device ones
// from vkGetDeviceProcAddr. Each member's type is the PFN_ typedef of vulkan_core.h, so a changed signature fails the
// build. Platform surfaces (Wayland, Xlib) are declared here by hand, with their pointers as void*: the real headers
// pull in wayland-client.h and Xlib's macros, which must not reach the rest of DIL.
#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>

namespace dil {
namespace vk {

// VK_KHR_wayland_surface / VK_KHR_xlib_surface, as the specification lays them out.
struct WaylandSurfaceCreateInfo
{
    VkStructureType sType = (VkStructureType)1000006000;
    const void*     pNext = nullptr;
    VkFlags         flags = 0;
    void*           display = nullptr;   // wl_display*
    void*           surface = nullptr;   // wl_surface*
};
struct XlibSurfaceCreateInfo
{
    VkStructureType sType = (VkStructureType)1000004000;
    const void*     pNext = nullptr;
    VkFlags         flags = 0;
    void*           dpy = nullptr;       // Display*
    unsigned long   window = 0;          // Window
};
typedef VkResult (*PFN_createWaylandSurface)(VkInstance, const WaylandSurfaceCreateInfo*, const VkAllocationCallbacks*, VkSurfaceKHR*);
typedef VkResult (*PFN_createXlibSurface)(VkInstance, const XlibSurfaceCreateInfo*, const VkAllocationCallbacks*, VkSurfaceKHR*);

#define DIL_VK_GLOBAL_FNS(X)                                                                  \
    X(vkCreateInstance) X(vkEnumerateInstanceExtensionProperties)

#define DIL_VK_INSTANCE_FNS(X)                                                                \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)      \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties)       \
    X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkEnumerateDeviceExtensionProperties)         \
    X(vkGetPhysicalDeviceFormatProperties)

#define DIL_VK_SURFACE_FNS(X)                                                                 \
    X(vkDestroySurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR)                           \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR)     \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR)

#define DIL_VK_DEVICE_FNS(X)                                                                  \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueWaitIdle)            \
    X(vkQueueSubmit) X(vkAllocateMemory) X(vkFreeMemory) X(vkMapMemory) X(vkUnmapMemory)     \
    X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) \
    X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory)  \
    X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateSampler) X(vkDestroySampler)        \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateRenderPass) X(vkDestroyRenderPass) \
    X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateDescriptorSetLayout)            \
    X(vkDestroyDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout)     \
    X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) X(vkCreateDescriptorPool)              \
    X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkFreeDescriptorSets)           \
    X(vkUpdateDescriptorSets) X(vkCreateCommandPool) X(vkDestroyCommandPool)                 \
    X(vkAllocateCommandBuffers) X(vkFreeCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer)              \
    X(vkEndCommandBuffer) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer)             \
    X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDrawIndexed) X(vkCmdDraw)                  \
    X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer)              \
    X(vkCmdBlitImage) X(vkCmdCopyImage) X(vkCmdClearAttachments)                             \
    X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences)                   \
    X(vkCreateSemaphore) X(vkDestroySemaphore)

#define DIL_VK_SWAPCHAIN_FNS(X)                                                               \
    X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR)              \
    X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)

struct Table
{
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
#define X(n) PFN_##n n = nullptr;
    DIL_VK_GLOBAL_FNS(X)
    DIL_VK_INSTANCE_FNS(X)
    DIL_VK_SURFACE_FNS(X)
    DIL_VK_DEVICE_FNS(X)
    DIL_VK_SWAPCHAIN_FNS(X)
#undef X
    PFN_createWaylandSurface createWaylandSurface = nullptr;
    PFN_createXlibSurface    createXlibSurface    = nullptr;
};

} // namespace vk
} // namespace dil
