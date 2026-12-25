// SPDX-License-Identifier: Apache-2.0
// Test layer: gives a driver without VK_KHR_present_id and VK_KHR_present_wait (lavapipe) both, over a FIFO display that exists
// only as arithmetic. It sits between the frame generation layer and the driver, and writes what the display showed to
// ZEROFG_DUMP/display.csv: one vsync number per present.
//
// The display runs at 59.94 Hz when the settings say 60, and its vsync has a phase of its own: what the layer has to find out.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr uint64_t kPeriod = 16683350, kPhase = 5000000, kLatch = 3000000;  // the compositor's deadline before a vsync

PFN_vkGetInstanceProcAddr g_gipa;
PFN_vkGetDeviceProcAddr g_gdpa;
VkInstance g_instance;
VkDevice g_device;
std::mutex g_mutex;
std::map<uint64_t, uint64_t> g_shown;  // present id -> vsync
uint64_t g_last_vsync = 0;

uint64_t Now() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

template <typename Info>
Info* Link(const void* chain, VkStructureType type) {
  for (auto* node = static_cast<const VkBaseInStructure*>(chain); node; node = node->pNext) {
    auto* info = reinterpret_cast<const Info*>(node);
    if (node->sType == type && info->function == VK_LAYER_LINK_INFO) return const_cast<Info*>(info);
  }
  return nullptr;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* allocator,
                                              VkInstance* out) {
  auto* link = Link<VkLayerInstanceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
  g_gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  link->u.pLayerInfo = link->u.pLayerInfo->pNext;
  const VkResult result = PFN_vkCreateInstance(g_gipa(nullptr, "vkCreateInstance"))(info, allocator, out);
  g_instance = *out;
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice physical, const char* layer, uint32_t* count,
                                                                  VkExtensionProperties* out) {
  const auto next =
      PFN_vkEnumerateDeviceExtensionProperties(g_gipa(g_instance, "vkEnumerateDeviceExtensionProperties"));
  if (layer) return next(physical, layer, count, out);
  uint32_t n = 0;
  next(physical, nullptr, &n, nullptr);
  std::vector<VkExtensionProperties> list(n);
  next(physical, nullptr, &n, list.data());
  VkExtensionProperties id{VK_KHR_PRESENT_ID_EXTENSION_NAME, 1}, wait{VK_KHR_PRESENT_WAIT_EXTENSION_NAME, 1};
  list.push_back(id);
  list.push_back(wait);
  if (!out) {
    *count = uint32_t(list.size());
    return VK_SUCCESS;
  }
  const bool all = *count >= list.size();
  *count = std::min(*count, uint32_t(list.size()));
  std::copy(list.begin(), list.begin() + *count, out);
  return all ? VK_SUCCESS : VK_INCOMPLETE;
}

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceFeatures2(VkPhysicalDevice physical, VkPhysicalDeviceFeatures2* out) {
  PFN_vkGetPhysicalDeviceFeatures2(g_gipa(g_instance, "vkGetPhysicalDeviceFeatures2"))(physical, out);
  for (auto* node = static_cast<VkBaseOutStructure*>(out->pNext); node; node = node->pNext) {
    if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR) {
      reinterpret_cast<VkPhysicalDevicePresentIdFeaturesKHR*>(node)->presentId = VK_TRUE;
    } else if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR) {
      reinterpret_cast<VkPhysicalDevicePresentWaitFeaturesKHR*>(node)->presentWait = VK_TRUE;
    }
  }
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                            const VkAllocationCallbacks* allocator, VkDevice* out) {
  auto* link = Link<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
  g_gdpa = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
  const auto create = PFN_vkCreateDevice(link->u.pLayerInfo->pfnNextGetInstanceProcAddr(g_instance, "vkCreateDevice"));
  link->u.pLayerInfo = link->u.pLayerInfo->pNext;
  // The driver ignores the two feature structures it does not know, but not extension names.
  std::vector<const char*> names;
  for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
    const char* name = info->ppEnabledExtensionNames[i];
    if (strcmp(name, VK_KHR_PRESENT_ID_EXTENSION_NAME) && strcmp(name, VK_KHR_PRESENT_WAIT_EXTENSION_NAME)) names.push_back(name);
  }
  VkDeviceCreateInfo reduced = *info;
  reduced.enabledExtensionCount = uint32_t(names.size());
  reduced.ppEnabledExtensionNames = names.data();
  const VkResult result = create(physical, &reduced, allocator, out);
  g_device = *out;
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) {
  static PFN_vkQueuePresentKHR next;
  static FILE* const file = [] {
    const char* folder = getenv("ZEROFG_DUMP");
    return folder ? fopen((std::string(folder) + "/display.csv").c_str(), "w") : nullptr;
  }();
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t vsync = std::max((Now() + kLatch - kPhase) / kPeriod + 1, g_last_vsync + 1);
    g_last_vsync = vsync;
    if (file) fprintf(file, "%llu\n", static_cast<unsigned long long>(vsync)), fflush(file);
    for (auto* node = static_cast<const VkBaseInStructure*>(info->pNext); node; node = node->pNext) {
      if (node->sType != VK_STRUCTURE_TYPE_PRESENT_ID_KHR) continue;
      const uint64_t id = reinterpret_cast<const VkPresentIdKHR*>(node)->pPresentIds[0];
      if (!g_shown.empty() && id <= g_shown.rbegin()->first) fprintf(stderr, "VALIDATION: present id %llu goes back\n",
                                                                      static_cast<unsigned long long>(id));
      g_shown[id] = vsync;
    }
  }
  if (!next) next = PFN_vkQueuePresentKHR(g_gdpa(g_device, "vkQueuePresentKHR"));
  VkPresentInfoKHR plain = *info;
  plain.pNext = nullptr;
  return next(queue, &plain);
}

VKAPI_ATTR VkResult VKAPI_CALL WaitForPresentKHR(VkDevice, VkSwapchainKHR, uint64_t id, uint64_t timeout) {
  const uint64_t deadline = Now() + std::min<uint64_t>(timeout, 1000000000ull);
  for (;;) {
    uint64_t shown = UINT64_MAX;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      if (const auto it = g_shown.lower_bound(id); it != g_shown.end()) shown = it->second * kPeriod + kPhase;
    }
    const uint64_t now = Now();
    if (now >= shown) return VK_SUCCESS;
    if (now >= deadline) return VK_TIMEOUT;
    timespec ts{0, long(std::min<uint64_t>(shown - now, 500000))};
    nanosleep(&ts, nullptr);
  }
}

PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char* name) {
  if (!strcmp(name, "vkGetDeviceProcAddr")) return PFN_vkVoidFunction(GetDeviceProcAddr);
  if (!strcmp(name, "vkQueuePresentKHR")) return PFN_vkVoidFunction(QueuePresentKHR);
  if (!strcmp(name, "vkWaitForPresentKHR")) return PFN_vkVoidFunction(WaitForPresentKHR);
  return g_gdpa(device, name);
}

PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char* name) {
  if (!strcmp(name, "vkGetInstanceProcAddr")) return PFN_vkVoidFunction(GetInstanceProcAddr);
  if (!strcmp(name, "vkCreateInstance")) return PFN_vkVoidFunction(CreateInstance);
  if (!strcmp(name, "vkCreateDevice")) return PFN_vkVoidFunction(CreateDevice);
  if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return PFN_vkVoidFunction(EnumerateDeviceExtensionProperties);
  if (!strncmp(name, "vkGetPhysicalDeviceFeatures2", 28)) return PFN_vkVoidFunction(GetPhysicalDeviceFeatures2);
  if (!strcmp(name, "vkQueuePresentKHR")) return PFN_vkVoidFunction(QueuePresentKHR);
  if (!strcmp(name, "vkWaitForPresentKHR")) return PFN_vkVoidFunction(WaitForPresentKHR);
  return g_gipa(instance, name);
}

}  // namespace

extern "C" __attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* version) {
  version->loaderLayerInterfaceVersion = 2;
  version->pfnGetInstanceProcAddr = GetInstanceProcAddr;
  version->pfnGetDeviceProcAddr = GetDeviceProcAddr;
  version->pfnGetPhysicalDeviceProcAddr = nullptr;
  return VK_SUCCESS;
}
