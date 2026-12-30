// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <deque>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>

#include "zerofg/backend_capabilities.h"

namespace zfgl {

class Swapchain;

#define ZFGL_INSTANCE_FUNCTIONS(X)             \
  X(DestroyInstance)                           \
  X(GetDeviceProcAddr)                         \
  X(EnumerateDeviceExtensionProperties)        \
  X(GetPhysicalDeviceProperties)               \
  X(GetPhysicalDeviceProperties2)              \
  X(GetPhysicalDeviceFeatures2)                \
  X(GetPhysicalDeviceFormatProperties)         \
  X(GetPhysicalDeviceMemoryProperties)         \
  X(GetPhysicalDeviceQueueFamilyProperties)    \
  X(GetPhysicalDeviceSurfaceCapabilitiesKHR)   \
  X(GetPhysicalDeviceSurfaceCapabilities2KHR)

#define ZFGL_DEVICE_FUNCTIONS(X)  \
  X(DestroyDevice)                \
  X(GetDeviceQueue)               \
  X(GetDeviceQueue2)              \
  X(DeviceWaitIdle)               \
  X(QueueSubmit)                  \
  X(QueueSubmit2)                 \
  X(QueueSubmit2KHR)              \
  X(QueueBindSparse)              \
  X(QueueWaitIdle)                \
  X(QueuePresentKHR)              \
  X(QueueBeginDebugUtilsLabelEXT) \
  X(QueueEndDebugUtilsLabelEXT)   \
  X(QueueInsertDebugUtilsLabelEXT)\
  X(CreateSwapchainKHR)           \
  X(DestroySwapchainKHR)          \
  X(GetSwapchainImagesKHR)        \
  X(AcquireNextImageKHR)          \
  X(AcquireNextImage2KHR)         \
  X(GetSwapchainStatusKHR)        \
  X(ReleaseSwapchainImagesEXT)    \
  X(ReleaseSwapchainImagesKHR)    \
  X(WaitForPresentKHR)            \
  X(WaitForPresent2KHR)           \
  X(SetSwapchainPresentTimingQueueSizeEXT) \
  X(GetSwapchainTimeDomainPropertiesEXT)   \
  X(GetPastPresentationTimingEXT)          \
  X(CreateImage)                  \
  X(DestroyImage)                 \
  X(GetImageMemoryRequirements)   \
  X(AllocateMemory)               \
  X(FreeMemory)                   \
  X(BindImageMemory)              \
  X(CreateImageView)              \
  X(DestroyImageView)             \
  X(CreateCommandPool)            \
  X(DestroyCommandPool)           \
  X(AllocateCommandBuffers)       \
  X(ResetCommandBuffer)           \
  X(BeginCommandBuffer)           \
  X(EndCommandBuffer)             \
  X(CmdPipelineBarrier)           \
  X(CmdCopyImage)                 \
  X(CmdCopyBufferToImage)         \
  X(CreateQueryPool)              \
  X(DestroyQueryPool)             \
  X(CmdResetQueryPool)            \
  X(CmdWriteTimestamp)            \
  X(GetQueryPoolResults)          \
  X(CreateBuffer)                 \
  X(DestroyBuffer)                \
  X(GetBufferMemoryRequirements)  \
  X(BindBufferMemory)             \
  X(MapMemory)                    \
  X(CreateFence)                  \
  X(DestroyFence)                 \
  X(WaitForFences)                \
  X(ResetFences)                  \
  X(CreateSemaphore)              \
  X(DestroySemaphore)

struct Instance {
  VkInstance handle = VK_NULL_HANDLE;
  std::string engine;  // what the game says it runs on, such as "DXVK 3.2.1"
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  uint32_t api_version = VK_API_VERSION_1_0;
  bool surface_caps2 = false;
#define X(name) PFN_vk##name name = nullptr;
  ZFGL_INSTANCE_FUNCTIONS(X)
#undef X
};

// Every use of a queue takes its lock: the present thread uses the game's queue too, and Vulkan wants one user at a time.
struct Queue {
  VkQueue handle = VK_NULL_HANDLE;
  uint32_t family = 0;
  VkQueueFlags flags = 0;
  uint32_t timestamp_bits = 0;
  std::mutex mutex;
};

// How the layer hears when a frame was shown: vkWaitForPresent*KHR, with the numbers given to the presents.
enum class Feedback {
  kNone,
  kGame,   // the game numbers its presents with VK_KHR_present_id
  kGame2,  // or with VK_KHR_present_id2, as DXVK does from 3.2 on
  kLayer,  // the game does not: the layer enabled VK_KHR_present_id and numbers them
};

struct Device {
  VkDevice handle = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  std::shared_ptr<Instance> instance;
  PFN_vkGetDeviceProcAddr gdpa = nullptr;
  PFN_vkSetDeviceLoaderData set_loader_data = nullptr;

  bool capable = false;  // the engine's requirements are enabled on this device
  std::string reason;    // why not
  zerofg::Capabilities caps;
  Feedback feedback = Feedback::kNone;
  bool present_timing = false;  // layer owns both the timing queue and the presentation IDs
  VkPhysicalDeviceMemoryProperties memory{};
  float timestamp_ns = 0;

#define X(name) PFN_vk##name name = nullptr;
  ZFGL_DEVICE_FUNCTIONS(X)
#undef X

  std::shared_mutex mutex;  // guards the two containers
  std::deque<Queue> queues;
  std::unordered_map<VkSwapchainKHR, std::shared_ptr<Swapchain>> swapchains;

  Queue* FindQueue(VkQueue queue);
  std::shared_ptr<Swapchain> FindSwapchain(VkSwapchainKHR swapchain);
};

inline VkImageMemoryBarrier Barrier(VkImage image, VkAccessFlags src, VkAccessFlags dst, VkImageLayout from, VkImageLayout to) {
  VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  barrier.srcAccessMask = src;
  barrier.dstAccessMask = dst;
  barrier.oldLayout = from;
  barrier.newLayout = to;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  return barrier;
}

// The vkGetInstanceProcAddr given to the engine: resolves past this layer.
PFN_vkVoidFunction VKAPI_CALL NextGetInstanceProcAddr(VkInstance instance, const char* name);

}  // namespace zfgl
