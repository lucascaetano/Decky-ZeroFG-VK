// SPDX-License-Identifier: Apache-2.0
// VK_LAYER_ZEROFG_frame_generation: the loader's side. Frame generation itself is in swapchain.cpp.
#include <string.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "device.h"
#include "swapchain.h"

#define ZFGL_EXPORT extern "C" __attribute__((visibility("default")))

namespace zfgl {

namespace {

// Smaller swapchains belong to launchers and splash screens.
constexpr uint32_t kMinWidth = 480, kMinHeight = 270;

std::shared_mutex g_mutex;
std::unordered_map<void*, std::shared_ptr<Instance>> g_instances;
std::unordered_map<void*, std::shared_ptr<Device>> g_devices;

// The loader's dispatch table pointer: the same for an instance and its physical devices, and for a device and its queues.
void* Key(const void* handle) { return *static_cast<void* const*>(handle); }

std::shared_ptr<Instance> FindInstance(const void* handle) {
  std::shared_lock lock(g_mutex);
  const auto it = g_instances.find(Key(handle));
  return it == g_instances.end() ? nullptr : it->second;
}

std::shared_ptr<Device> FindDevice(const void* handle) {
  std::shared_lock lock(g_mutex);
  const auto it = g_devices.find(Key(handle));
  return it == g_devices.end() ? nullptr : it->second;
}

template <typename Info>
Info* FindLink(const void* chain, VkStructureType type, VkLayerFunction function) {
  for (auto* node = static_cast<const VkBaseInStructure*>(chain); node; node = node->pNext) {
    auto* info = reinterpret_cast<const Info*>(node);
    if (node->sType == type && info->function == function) return const_cast<Info*>(info);
  }
  return nullptr;
}

// ---- instance -------------------------------------------------------------------------------------------------------

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* allocator,
                                              VkInstance* out) {
  auto* link = FindLink<VkLayerInstanceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO,
                                                   VK_LAYER_LINK_INFO);
  if (!link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
  auto* const chain = link->u.pLayerInfo;
  const auto gipa = chain->pfnNextGetInstanceProcAddr;
  const auto create = PFN_vkCreateInstance(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
  if (!create) return VK_ERROR_INITIALIZATION_FAILED;

  // The engine needs Vulkan 1.3; a game made for an older one gets it from the same driver.
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  if (info->pApplicationInfo) app = *info->pApplicationInfo;
  const uint32_t wanted = app.apiVersion ? app.apiVersion : VK_API_VERSION_1_0;
  app.apiVersion = std::max(wanted, uint32_t(VK_API_VERSION_1_3));
  VkInstanceCreateInfo raised = *info;
  raised.pApplicationInfo = &app;
  link->u.pLayerInfo = chain->pNext;
  VkResult result = create(&raised, allocator, out);
  uint32_t api_version = app.apiVersion;
  if (result != VK_SUCCESS && app.apiVersion != wanted) {
    link->u.pLayerInfo = chain->pNext;
    result = create(info, allocator, out);
    api_version = wanted;
  }
  if (result != VK_SUCCESS) return result;

  auto instance = std::make_shared<Instance>();
  instance->handle = *out;
  if (app.pEngineName) {
    instance->engine = std::string(app.pEngineName) + " " + std::to_string(VK_API_VERSION_MAJOR(app.engineVersion)) + "." +
                       std::to_string(VK_API_VERSION_MINOR(app.engineVersion)) + "." +
                       std::to_string(VK_API_VERSION_PATCH(app.engineVersion));
  }
  instance->gipa = gipa;
  instance->api_version = api_version;
  for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
    if (!strcmp(info->ppEnabledExtensionNames[i], VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME))
      instance->surface_caps2 = true;
  }
#define X(name) instance->name = PFN_vk##name(gipa(*out, "vk" #name));
  ZFGL_INSTANCE_FUNCTIONS(X)
#undef X
  std::unique_lock lock(g_mutex);
  g_instances[Key(*out)] = std::move(instance);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance handle, const VkAllocationCallbacks* allocator) {
  if (!handle) return;
  const auto instance = FindInstance(handle);
  {
    std::unique_lock lock(g_mutex);
    g_instances.erase(Key(handle));
  }
  if (instance) instance->DestroyInstance(handle, allocator);
}

// ---- device ---------------------------------------------------------------------------------------------------------

// What the layer switches on in the game's own feature structures while the device is made, put back afterwards.
class FeaturePatch {
 public:
  ~FeaturePatch() {
    for (VkBool32* field : fields_) *field = VK_FALSE;
  }
  void Enable(VkBool32& field) {
    if (field) return;
    field = VK_TRUE;
    fields_.push_back(&field);
  }

 private:
  std::vector<VkBool32*> fields_;
};

template <typename T>
T* FindFeatures(const VkDeviceCreateInfo& info, VkStructureType type) {
  return const_cast<T*>(FindInChain<T>(info.pNext, type));
}

bool HasExtension(const VkDeviceCreateInfo& info, const char* name) {
  return std::any_of(info.ppEnabledExtensionNames, info.ppEnabledExtensionNames + info.enabledExtensionCount,
                     [name](const char* enabled) { return strcmp(enabled, name) == 0; });
}

std::vector<VkExtensionProperties> DeviceExtensions(const Instance& instance, VkPhysicalDevice physical) {
  uint32_t count = 0;
  if (instance.EnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr) != VK_SUCCESS || !count) return {};
  std::vector<VkExtensionProperties> list(count);
  if (instance.EnumerateDeviceExtensionProperties(physical, nullptr, &count, list.data()) != VK_SUCCESS) return {};
  list.resize(count);
  return list;
}

const char* Name(Feedback feedback) {
  switch (feedback) {
    case Feedback::kGame: return "the game's present_wait";
    case Feedback::kGame2: return "the game's present_wait2";
    case Feedback::kLayer: return "present_wait";
    case Feedback::kNone: break;
  }
  return "no present_wait";
}

void DescribeDevice(Device& device) {
  VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
  VkPhysicalDeviceVulkan13Properties v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES, &driver};
  VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &v13};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &subgroup};
  device.instance->GetPhysicalDeviceProperties2(device.physical, &properties);
  zerofg::Capabilities& caps = device.caps;
  caps.effective_api_version = std::min(properties.properties.apiVersion, device.instance->api_version);
  caps.synchronization2_enabled = true;
  caps.shader_storage_image_extended_formats_enabled = true;
  caps.subgroup_size = subgroup.subgroupSize;
  caps.subgroup_min_size = v13.minSubgroupSize;
  caps.subgroup_max_size = v13.maxSubgroupSize;
  caps.subgroup_supported_stages = subgroup.supportedStages;
  caps.subgroup_supported_operations = subgroup.supportedOperations;
  device.instance->GetPhysicalDeviceMemoryProperties(device.physical, &device.memory);
  Log("device ready: %s, %s %s, subgroup %u, %s, %s", properties.properties.deviceName, driver.driverName, driver.driverInfo,
      caps.subgroup_size, device.instance->engine.empty() ? "unnamed engine" : device.instance->engine.c_str(),
      Name(device.feedback));
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                            const VkAllocationCallbacks* allocator, VkDevice* out) {
  auto* link = FindLink<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO,
                                                 VK_LAYER_LINK_INFO);
  const auto instance = FindInstance(physical);
  if (!link || !link->u.pLayerInfo || !instance) return VK_ERROR_INITIALIZATION_FAILED;
  auto* const chain = link->u.pLayerInfo;
  const auto gdpa = chain->pfnNextGetDeviceProcAddr;
  const auto create = PFN_vkCreateDevice(chain->pfnNextGetInstanceProcAddr(instance->handle, "vkCreateDevice"));
  if (!create) return VK_ERROR_INITIALIZATION_FAILED;
  const auto* callback = FindLink<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO,
                                                           VK_LOADER_DATA_CALLBACK);

  auto device = std::make_shared<Device>();
  device->physical = physical;
  device->instance = instance;
  device->gdpa = gdpa;
  device->set_loader_data = callback ? callback->u.pfnSetDeviceLoaderData : nullptr;

  // What the device has.
  VkPhysicalDeviceProperties properties{};
  instance->GetPhysicalDeviceProperties(physical, &properties);
  device->timestamp_ns = properties.limits.timestampPeriod;
  const uint32_t api_version = std::min(properties.apiVersion, instance->api_version);
  VkPhysicalDevicePresentWaitFeaturesKHR has_wait{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR};
  VkPhysicalDevicePresentIdFeaturesKHR has_id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR, &has_wait};
  VkPhysicalDeviceVulkan13Features has_13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &has_id};
  VkPhysicalDeviceFeatures2 has{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &has_13};
  if (api_version >= VK_API_VERSION_1_3) instance->GetPhysicalDeviceFeatures2(physical, &has);
  if (!HasExtension(*info, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) device->reason = "the device has no swapchain";
  else if (api_version < VK_API_VERSION_1_3) device->reason = "ZeroFG needs a Vulkan 1.3 driver";
  else if (!has_13.synchronization2) device->reason = "the driver has no synchronization2";
  else if (!has.features.shaderStorageImageExtendedFormats) device->reason = "the driver has no extended storage formats";
  else if (!device->set_loader_data) device->reason = "the Vulkan loader gave no data callback";
  device->capable = device->reason.empty();

  VkResult result = VK_ERROR_INITIALIZATION_FAILED;
  if (device->capable) {
    FeaturePatch patch;
    VkDeviceCreateInfo raised = *info;
    std::vector<const char*> extensions(info->ppEnabledExtensionNames,
                                        info->ppEnabledExtensionNames + info->enabledExtensionCount);
    const void* extra = info->pNext;

    VkPhysicalDeviceFeatures features{};
    if (auto* in_chain = FindFeatures<VkPhysicalDeviceFeatures2>(*info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2)) {
      patch.Enable(in_chain->features.shaderStorageImageExtendedFormats);
    } else {
      if (info->pEnabledFeatures) features = *info->pEnabledFeatures;
      features.shaderStorageImageExtendedFormats = VK_TRUE;
      raised.pEnabledFeatures = &features;
    }

    VkPhysicalDeviceSynchronization2Features sync2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    sync2.synchronization2 = VK_TRUE;
    if (auto* in_13 = FindFeatures<VkPhysicalDeviceVulkan13Features>(
            *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES)) {
      patch.Enable(in_13->synchronization2);
    } else if (auto* alone = FindFeatures<VkPhysicalDeviceSynchronization2Features>(
                   *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES)) {
      patch.Enable(alone->synchronization2);
    } else {
      sync2.pNext = const_cast<void*>(extra);
      extra = &sync2;
    }

    // vkWaitForPresentKHR tells when a frame was shown. A game that uses either version of it numbers its own presents.
    auto* app_id = FindFeatures<VkPhysicalDevicePresentIdFeaturesKHR>(
        *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR);
    auto* app_wait = FindFeatures<VkPhysicalDevicePresentWaitFeaturesKHR>(
        *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
    const bool app_v1 = HasExtension(*info, VK_KHR_PRESENT_ID_EXTENSION_NAME) ||
                        HasExtension(*info, VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
    const bool app_v2 = HasExtension(*info, VK_KHR_PRESENT_ID_2_EXTENSION_NAME) ||
                        HasExtension(*info, VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME);
    auto* app_id2 = FindFeatures<VkPhysicalDevicePresentId2FeaturesKHR>(
        *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR);
    auto* app_wait2 = FindFeatures<VkPhysicalDevicePresentWait2FeaturesKHR>(
        *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR);
    if (app_id && app_id->presentId && app_wait && app_wait->presentWait) device->feedback = Feedback::kGame;
    else if (app_id2 && app_id2->presentId2 && app_wait2 && app_wait2->presentWait2) device->feedback = Feedback::kGame2;
    VkPhysicalDevicePresentIdFeaturesKHR add_id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR};
    VkPhysicalDevicePresentWaitFeaturesKHR add_wait{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR};
    add_id.presentId = add_wait.presentWait = VK_TRUE;
    const bool own_ids = !app_id && !app_wait && !app_v1 && !app_v2 && !app_id2 && !app_wait2;
    const auto available = own_ids ? DeviceExtensions(*instance, physical) : std::vector<VkExtensionProperties>{};
    const auto offers = [&](const char* name, uint32_t revision = 1) {
      return std::any_of(available.begin(), available.end(), [&](const VkExtensionProperties& e) {
        return !strcmp(e.extensionName, name) && e.specVersion >= revision;
      });
    };
    if (own_ids && has_id.presentId && has_wait.presentWait &&
        offers(VK_KHR_PRESENT_ID_EXTENSION_NAME) && offers(VK_KHR_PRESENT_WAIT_EXTENSION_NAME)) {
      extensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
      extensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
      add_id.pNext = const_cast<void*>(extra);
      add_wait.pNext = &add_id;
      extra = &add_wait;
      device->feedback = Feedback::kLayer;
    }

    // Present IDs from v1 and v2 share a namespace. Never take it or a results queue from the game.
    // Keep the ordinary frame-generation request intact for a retry without these optional features.
    const auto ordinary_count = uint32_t(extensions.size());
    const void* const ordinary_chain = extra;
    VkPhysicalDevicePresentTimingFeaturesEXT timing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT};
    VkPhysicalDevicePresentId2FeaturesKHR id2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR, &timing};
    if (own_ids && instance->surface_caps2 && instance->GetPhysicalDeviceSurfaceCapabilities2KHR &&
        !HasExtension(*info, VK_EXT_PRESENT_TIMING_EXTENSION_NAME) &&
        !HasExtension(*info, VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME) &&
        !HasExtension(*info, VK_NV_LOW_LATENCY_2_EXTENSION_NAME) &&
        !FindFeatures<VkPhysicalDevicePresentTimingFeaturesEXT>(
            *info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT) &&
        offers(VK_EXT_PRESENT_TIMING_EXTENSION_NAME, VK_EXT_PRESENT_TIMING_SPEC_VERSION) &&
        offers(VK_KHR_PRESENT_ID_2_EXTENSION_NAME) && offers(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
      VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &id2};
      instance->GetPhysicalDeviceFeatures2(physical, &supported);
      if (id2.presentId2 && timing.presentTiming) {
        timing.presentAtAbsoluteTime = timing.presentAtRelativeTime = VK_FALSE;
        timing.pNext = const_cast<void*>(extra);
        extra = &id2;
        extensions.push_back(VK_KHR_PRESENT_ID_2_EXTENSION_NAME);
        if (!HasExtension(*info, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))
          extensions.push_back(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
        extensions.push_back(VK_EXT_PRESENT_TIMING_EXTENSION_NAME);
        device->present_timing = true;
      }
    }
    raised.pNext = extra;
    raised.enabledExtensionCount = uint32_t(extensions.size());
    raised.ppEnabledExtensionNames = extensions.data();
    link->u.pLayerInfo = chain->pNext;
    result = create(physical, &raised, allocator, out);
    if (result != VK_SUCCESS && device->present_timing) {
      device->present_timing = false;
      raised.pNext = ordinary_chain;
      raised.enabledExtensionCount = ordinary_count;
      link->u.pLayerInfo = chain->pNext;
      result = create(physical, &raised, allocator, out);
    }
    if (result != VK_SUCCESS) {
      device->capable = false;
      device->feedback = Feedback::kNone;
      device->reason = "the driver refused the features ZeroFG needs (" + std::to_string(int(result)) + ")";
    }
  }
  if (!device->capable) {
    link->u.pLayerInfo = chain->pNext;
    result = create(physical, info, allocator, out);
  }
  if (result != VK_SUCCESS) return result;

  device->handle = *out;
#define X(name) device->name = PFN_vk##name(gdpa(*out, "vk" #name));
  ZFGL_DEVICE_FUNCTIONS(X)
#undef X
  if (device->capable) {
    DescribeDevice(*device);
  } else {
    Log("frame generation off on %s: %s", properties.deviceName, device->reason.c_str());
  }
  std::unique_lock lock(g_mutex);
  g_devices[Key(*out)] = std::move(device);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice handle, const VkAllocationCallbacks* allocator) {
  if (!handle) return;
  const auto device = FindDevice(handle);
  {
    std::unique_lock lock(g_mutex);
    g_devices.erase(Key(handle));
  }
  if (!device) return;
  device->swapchains.clear();
  device->DestroyDevice(handle, allocator);
}

void NoteQueue(Device& device, VkQueue handle, uint32_t family) {
  if (!handle || device.FindQueue(handle)) return;
  uint32_t count = 0;
  device.instance->GetPhysicalDeviceQueueFamilyProperties(device.physical, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  device.instance->GetPhysicalDeviceQueueFamilyProperties(device.physical, &count, families.data());
  std::unique_lock lock(device.mutex);
  Queue& queue = device.queues.emplace_back();
  queue.handle = handle;
  queue.family = family;
  queue.flags = family < count ? families[family].queueFlags : 0;
  queue.timestamp_bits = family < count ? families[family].timestampValidBits : 0;
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice handle, uint32_t family, uint32_t index, VkQueue* out) {
  const auto device = FindDevice(handle);
  device->GetDeviceQueue(handle, family, index, out);
  NoteQueue(*device, *out, family);
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue2(VkDevice handle, const VkDeviceQueueInfo2* info, VkQueue* out) {
  const auto device = FindDevice(handle);
  device->GetDeviceQueue2(handle, info, out);
  NoteQueue(*device, *out, info->queueFamilyIndex);
}

// ---- the queue's users ----------------------------------------------------------------------------------------------

template <typename Call>
auto WithQueue(VkQueue handle, Call&& call) {
  const auto device = FindDevice(handle);
  Queue* const queue = device->FindQueue(handle);
  std::unique_lock<std::mutex> lock;
  if (queue) lock = std::unique_lock(queue->mutex);
  return call(*device);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo* submits, VkFence fence) {
  return WithQueue(queue, [&](Device& d) { return d.QueueSubmit(queue, count, submits, fence); });
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit2(VkQueue queue, uint32_t count, const VkSubmitInfo2* submits, VkFence fence) {
  return WithQueue(queue, [&](Device& d) { return d.QueueSubmit2(queue, count, submits, fence); });
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit2KHR(VkQueue queue, uint32_t count, const VkSubmitInfo2* submits, VkFence fence) {
  return WithQueue(queue, [&](Device& d) { return d.QueueSubmit2KHR(queue, count, submits, fence); });
}

VKAPI_ATTR VkResult VKAPI_CALL QueueBindSparse(VkQueue queue, uint32_t count, const VkBindSparseInfo* binds, VkFence fence) {
  return WithQueue(queue, [&](Device& d) { return d.QueueBindSparse(queue, count, binds, fence); });
}

VKAPI_ATTR VkResult VKAPI_CALL QueueWaitIdle(VkQueue queue) {
  return WithQueue(queue, [&](Device& d) { return d.QueueWaitIdle(queue); });
}

VKAPI_ATTR void VKAPI_CALL QueueBeginDebugUtilsLabelEXT(VkQueue queue, const VkDebugUtilsLabelEXT* label) {
  WithQueue(queue, [&](Device& d) { d.QueueBeginDebugUtilsLabelEXT(queue, label); });
}

VKAPI_ATTR void VKAPI_CALL QueueEndDebugUtilsLabelEXT(VkQueue queue) {
  WithQueue(queue, [&](Device& d) { d.QueueEndDebugUtilsLabelEXT(queue); });
}

VKAPI_ATTR void VKAPI_CALL QueueInsertDebugUtilsLabelEXT(VkQueue queue, const VkDebugUtilsLabelEXT* label) {
  WithQueue(queue, [&](Device& d) { d.QueueInsertDebugUtilsLabelEXT(queue, label); });
}

VKAPI_ATTR VkResult VKAPI_CALL DeviceWaitIdle(VkDevice handle) {
  const auto device = FindDevice(handle);
  std::shared_lock list(device->mutex);
  std::vector<std::unique_lock<std::mutex>> locks;
  for (Queue& queue : device->queues) locks.emplace_back(queue.mutex);
  return device->DeviceWaitIdle(handle);
}

// ---- swapchain ------------------------------------------------------------------------------------------------------

std::string WhyNot(const Device& device, const VkSwapchainCreateInfoKHR& info, const VkSurfaceCapabilitiesKHR& surface) {
  constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (!device.capable) return device.reason;
  if (info.imageExtent.width < kMinWidth || info.imageExtent.height < kMinHeight) return "the window is too small for a game";
  if (info.imageArrayLayers != 1) return "stereo swapchain";
  if (info.flags & (VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR | VK_SWAPCHAIN_CREATE_SPLIT_INSTANCE_BIND_REGIONS_BIT_KHR)) {
    return "protected or multi-GPU swapchain";
  }
  if (UnormFormat(info.imageFormat) == VK_FORMAT_UNDEFINED) {
    return "the swapchain's format (" + std::to_string(int(info.imageFormat)) + ") is not supported; turn HDR off";
  }
  if ((surface.supportedUsageFlags & kUsage) != kUsage) return "the display does not allow copies to its images";
  return {};
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice handle, const VkSwapchainCreateInfoKHR* info,
                                                  const VkAllocationCallbacks* allocator, VkSwapchainKHR* out) {
  const auto device = FindDevice(handle);
  if (info->oldSwapchain) {
    if (const auto old = device->FindSwapchain(info->oldSwapchain)) old->Retire();
  }
  VkSurfaceCapabilitiesKHR surface{};
  if (device->capable) {
    device->instance->GetPhysicalDeviceSurfaceCapabilitiesKHR(device->physical, info->surface, &surface);
  }
  const std::string why_not = WhyNot(*device, *info, surface);
  if (!why_not.empty()) {
    Log("swapchain %ux%u left alone: %s", info->imageExtent.width, info->imageExtent.height, why_not.c_str());
    StatusInfo status;
    status.state = "unsupported";
    status.reason = why_not;
    status.width = info->imageExtent.width;
    status.height = info->imageExtent.height;
    if (info->imageExtent.width >= kMinWidth && !BiggerWindowElsewhere(status.width, status.height)) WriteStatus(status);
    return device->CreateSwapchainKHR(handle, info, allocator, out);
  }

  VkSwapchainCreateInfoKHR raised = *info;
  raised.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  ConfigWatcher config;
  const bool deck = config.Poll(NowNs()).deck_60;
  const bool timed = deck && DeckTiming::Enable(*device, raised);
  const auto transfer_usage = raised.imageUsage;
  if (deck && info->imageFormat == VK_FORMAT_R8G8B8A8_UNORM &&
      !(info->flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) &&
      (surface.supportedUsageFlags & VK_IMAGE_USAGE_STORAGE_BIT)) {
    VkFormatProperties p{};
    device->instance->GetPhysicalDeviceFormatProperties(device->physical, info->imageFormat, &p);
    if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) raised.imageUsage |= VK_IMAGE_USAGE_STORAGE_BIT;
  }
  raised.minImageCount += deck ? Swapchain::kDeckExtraImages : Swapchain::kExtraImages;
  if (surface.maxImageCount) raised.minImageCount = std::min(raised.minImageCount, std::max(surface.maxImageCount, info->minImageCount));
  // Any other mode drops or tears frames that the pacing put one after the other.
  raised.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  static constexpr VkPresentModeKHR kFifo = VK_PRESENT_MODE_FIFO_KHR;
  auto* modes = const_cast<VkSwapchainPresentModesCreateInfoEXT*>(FindInChain<VkSwapchainPresentModesCreateInfoEXT>(
      info->pNext, VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODES_CREATE_INFO_EXT));
  const VkSwapchainPresentModesCreateInfoEXT wanted = modes ? *modes : VkSwapchainPresentModesCreateInfoEXT{};
  if (modes) {
    modes->presentModeCount = 1;
    modes->pPresentModes = &kFifo;
  }
  VkResult result = device->CreateSwapchainKHR(handle, &raised, allocator, out);
  if (result != VK_SUCCESS && (timed || raised.imageUsage != transfer_usage)) {
    raised.flags = info->flags;
    raised.imageUsage = transfer_usage;
    raised.oldSwapchain = VK_NULL_HANDLE;  // retired even on failure
    result = device->CreateSwapchainKHR(handle, &raised, allocator, out);
  }
  if (modes) *modes = wanted;
  if (result != VK_SUCCESS) {
    Log("the driver refused the changed swapchain (%d): frame generation off", int(result));
    auto original = *info;
    original.oldSwapchain = VK_NULL_HANDLE;
    return device->CreateSwapchainKHR(handle, &original, allocator, out);
  }
  Log("swapchain %ux%u format %d color space %d: %u images asked, %u with frame generation", info->imageExtent.width,
      info->imageExtent.height, int(info->imageFormat), int(info->imageColorSpace), info->minImageCount, raised.minImageCount);
  auto swapchain = std::make_shared<Swapchain>(*device, *out, raised, std::move(config));
  std::unique_lock lock(device->mutex);
  device->swapchains[*out] = std::move(swapchain);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice handle, VkSwapchainKHR swapchain,
                                               const VkAllocationCallbacks* allocator) {
  const auto device = FindDevice(handle);
  std::shared_ptr<Swapchain> ours;
  {
    std::unique_lock lock(device->mutex);
    if (const auto it = device->swapchains.find(swapchain); it != device->swapchains.end()) {
      ours = std::move(it->second);
      device->swapchains.erase(it);
    }
  }
  ours.reset();  // joins its threads and waits for its work
  device->DestroySwapchainKHR(handle, swapchain, allocator);
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice handle, VkSwapchainKHR swapchain, uint64_t timeout,
                                                   VkSemaphore semaphore, VkFence fence, uint32_t* index) {
  const auto device = FindDevice(handle);
  const auto acquire = [&](uint64_t wait) {
    return device->AcquireNextImageKHR(handle, swapchain, wait, semaphore, fence, index);
  };
  const auto ours = device->FindSwapchain(swapchain);
  return ours ? ours->AcquireForGame(timeout, acquire) : acquire(timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice handle, const VkAcquireNextImageInfoKHR* info, uint32_t* index) {
  const auto device = FindDevice(handle);
  const auto acquire = [&](uint64_t wait) {
    VkAcquireNextImageInfoKHR with = *info;
    with.timeout = wait;
    return device->AcquireNextImage2KHR(handle, &with, index);
  };
  const auto ours = device->FindSwapchain(info->swapchain);
  return ours ? ours->AcquireForGame(info->timeout, acquire) : acquire(info->timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue handle, const VkPresentInfoKHR* info) {
  const auto device = FindDevice(handle);
  Queue* const queue = device->FindQueue(handle);
  for (uint32_t i = 0; i < info->swapchainCount; ++i) {
    if (auto found = device->FindSwapchain(info->pSwapchains[i])) {
      if (queue && info->swapchainCount == 1) return found->Present(*queue, *info);
      // A single call presenting several swapchains must go to the driver intact.
      found->Retire();
    }
  }
  std::unique_lock<std::mutex> lock;
  if (queue) lock = std::unique_lock(queue->mutex);
  return device->QueuePresentKHR(handle, info);
}

// The game may wait for a present that the present thread still has to do.
VKAPI_ATTR VkResult VKAPI_CALL WaitForPresentKHR(VkDevice handle, VkSwapchainKHR swapchain, uint64_t id, uint64_t timeout) {
  const auto device = FindDevice(handle);
  const auto wait = [&](uint64_t left) { return device->WaitForPresentKHR(handle, swapchain, id, left); };
  const auto ours = device->FindSwapchain(swapchain);
  return ours ? ours->WaitForGame(id, timeout, wait) : wait(timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL WaitForPresent2KHR(VkDevice handle, VkSwapchainKHR swapchain, const VkPresentWait2InfoKHR* info) {
  const auto device = FindDevice(handle);
  const auto wait = [&](uint64_t left) {
    VkPresentWait2InfoKHR with = *info;
    with.timeout = left;
    return device->WaitForPresent2KHR(handle, swapchain, &with);
  };
  const auto ours = device->FindSwapchain(swapchain);
  return ours ? ours->WaitForGame(info->presentId, info->timeout, wait) : wait(info->timeout);
}

template <typename Call>
VkResult WithSwapchain(Device& device, VkSwapchainKHR handle, Call&& call) {
  const auto ours = device.FindSwapchain(handle);
  std::unique_lock<std::mutex> lock;
  if (ours) lock = std::unique_lock(ours->swapchain_mutex());
  return call();
}

VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainStatusKHR(VkDevice handle, VkSwapchainKHR swapchain) {
  const auto device = FindDevice(handle);
  return WithSwapchain(*device, swapchain, [&] { return device->GetSwapchainStatusKHR(handle, swapchain); });
}

VKAPI_ATTR VkResult VKAPI_CALL ReleaseSwapchainImagesEXT(VkDevice handle, const VkReleaseSwapchainImagesInfoEXT* info) {
  const auto device = FindDevice(handle);
  return WithSwapchain(*device, info->swapchain, [&] { return device->ReleaseSwapchainImagesEXT(handle, info); });
}

VKAPI_ATTR VkResult VKAPI_CALL ReleaseSwapchainImagesKHR(VkDevice handle, const VkReleaseSwapchainImagesInfoKHR* info) {
  const auto device = FindDevice(handle);
  return WithSwapchain(*device, info->swapchain, [&] { return device->ReleaseSwapchainImagesKHR(handle, info); });
}

// ---- entry points ---------------------------------------------------------------------------------------------------

PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char* name);
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char* name);

struct Hook {
  const char* name;
  PFN_vkVoidFunction function;
};

#define HOOK(name) {"vk" #name, reinterpret_cast<PFN_vkVoidFunction>(name)}
const Hook kInstanceHooks[] = {HOOK(GetInstanceProcAddr), HOOK(CreateInstance), HOOK(DestroyInstance), HOOK(CreateDevice)};
const Hook kDeviceHooks[] = {
    HOOK(GetDeviceProcAddr),
    HOOK(DestroyDevice),
    HOOK(GetDeviceQueue),
    HOOK(GetDeviceQueue2),
    HOOK(DeviceWaitIdle),
    HOOK(QueueSubmit),
    HOOK(QueueSubmit2),
    HOOK(QueueSubmit2KHR),
    HOOK(QueueBindSparse),
    HOOK(QueueWaitIdle),
    HOOK(QueuePresentKHR),
    HOOK(QueueBeginDebugUtilsLabelEXT),
    HOOK(QueueEndDebugUtilsLabelEXT),
    HOOK(QueueInsertDebugUtilsLabelEXT),
    HOOK(CreateSwapchainKHR),
    HOOK(DestroySwapchainKHR),
    HOOK(AcquireNextImageKHR),
    HOOK(AcquireNextImage2KHR),
    HOOK(WaitForPresentKHR),
    HOOK(WaitForPresent2KHR),
    HOOK(GetSwapchainStatusKHR),
    HOOK(ReleaseSwapchainImagesEXT),
    HOOK(ReleaseSwapchainImagesKHR),
};
#undef HOOK

template <size_t N>
PFN_vkVoidFunction Find(const Hook (&hooks)[N], const char* name) {
  for (const Hook& hook : hooks) {
    if (strcmp(hook.name, name) == 0) return hook.function;
  }
  return nullptr;
}

PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice handle, const char* name) {
  const auto device = FindDevice(handle);
  if (!device) return nullptr;
  const auto next = device->gdpa(handle, name);
  const auto hook = Find(kDeviceHooks, name);
  // A command the device does not have stays absent.
  return next && hook ? hook : next;
}

PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance handle, const char* name) {
  if (const auto hook = Find(kInstanceHooks, name)) return hook;
  if (!handle) return nullptr;
  const auto instance = FindInstance(handle);
  if (!instance) return nullptr;
  const auto next = instance->gipa(handle, name);
  const auto hook = Find(kDeviceHooks, name);
  return next && hook ? hook : next;
}

}  // namespace

Queue* Device::FindQueue(VkQueue queue) {
  std::shared_lock lock(mutex);
  for (Queue& known : queues) {
    if (known.handle == queue) return &known;
  }
  return nullptr;
}

std::shared_ptr<Swapchain> Device::FindSwapchain(VkSwapchainKHR swapchain) {
  std::shared_lock lock(mutex);
  const auto it = swapchains.find(swapchain);
  return it == swapchains.end() ? nullptr : it->second;
}

PFN_vkVoidFunction VKAPI_CALL NextGetInstanceProcAddr(VkInstance handle, const char* name) {
  const auto instance = FindInstance(handle);
  return instance ? instance->gipa(handle, name) : nullptr;
}

}  // namespace zfgl

ZFGL_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* version) {
  if (!version || version->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT || version->loaderLayerInterfaceVersion < 2) {
    return VK_ERROR_INITIALIZATION_FAILED;
  }
  version->loaderLayerInterfaceVersion = 2;
  version->pfnGetInstanceProcAddr = zfgl::GetInstanceProcAddr;
  version->pfnGetDeviceProcAddr = zfgl::GetDeviceProcAddr;
  version->pfnGetPhysicalDeviceProcAddr = nullptr;
  return VK_SUCCESS;
}
