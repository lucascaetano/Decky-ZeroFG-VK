// SPDX-License-Identifier: Apache-2.0
// Test layer: gives the driver both versions of VK_KHR_present_id and VK_KHR_present_wait, over a FIFO display that exists only
// as arithmetic. It sits between the frame generation layer and the driver, and writes what the display showed to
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
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "test_clock.h"

namespace {

constexpr uint64_t kPhase = 5000000, kLatch = 3000000;  // the compositor's deadline before a vsync
// ZEROFG_FAKE_HZ: another refresh.
const uint64_t kPeriod = [] {
  const char* value = getenv("ZEROFG_FAKE_HZ");
  return value ? uint64_t(1e9 / atof(value)) : 16683350;
}();

PFN_vkGetInstanceProcAddr g_gipa;
PFN_vkGetDeviceProcAddr g_gdpa;
VkInstance g_instance;
VkDevice g_device;
const bool kGpuMargin = getenv("ZEROFG_FAKE_GPU_MARGIN") != nullptr;
const bool kGpuSpike = kGpuMargin || getenv("ZEROFG_FAKE_GPU_SPIKE") != nullptr;
float g_timestamp_ns = 0;
std::mutex g_mutex;
constexpr const char* kNames[] = {VK_KHR_PRESENT_ID_EXTENSION_NAME, VK_KHR_PRESENT_WAIT_EXTENSION_NAME,
                                  VK_KHR_PRESENT_ID_2_EXTENSION_NAME, VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME};

bool Simulated(const char* name) {
  return std::any_of(std::begin(kNames), std::end(kNames), [name](const char* n) { return !strcmp(n, name); });
}

std::map<uint64_t, uint64_t> g_shown;  // present id -> vsync
uint64_t g_last_vsync = 0;

uint64_t Now() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec)) / TestClockScale();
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
  list.erase(std::remove_if(list.begin(), list.end(), [](const auto& e) { return Simulated(e.extensionName); }), list.end());
  for (const char* name : kNames) {
    VkExtensionProperties& added = list.emplace_back();
    strcpy(added.extensionName, name);
    added.specVersion = 1;
  }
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
    } else if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR) {
      reinterpret_cast<VkPhysicalDevicePresentId2FeaturesKHR*>(node)->presentId2 = VK_TRUE;
    } else if (node->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR) {
      reinterpret_cast<VkPhysicalDevicePresentWait2FeaturesKHR*>(node)->presentWait2 = VK_TRUE;
    }
  }
}

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceCapabilities2KHR(VkPhysicalDevice physical,
                                                                        const VkPhysicalDeviceSurfaceInfo2KHR* info,
                                                                        VkSurfaceCapabilities2KHR* out) {
  const VkResult result = PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR(
      g_gipa(g_instance, "vkGetPhysicalDeviceSurfaceCapabilities2KHR"))(physical, info, out);
  for (auto* node = static_cast<VkBaseOutStructure*>(out->pNext); node; node = node->pNext) {
    if (node->sType == VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR) {
      reinterpret_cast<VkSurfaceCapabilitiesPresentId2KHR*>(node)->presentId2Supported = VK_TRUE;
    } else if (node->sType == VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_WAIT_2_KHR) {
      reinterpret_cast<VkSurfaceCapabilitiesPresentWait2KHR*>(node)->presentWait2Supported = VK_TRUE;
    }
  }
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                            const VkAllocationCallbacks* allocator, VkDevice* out) {
  auto* link = Link<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
  g_gdpa = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
  const auto create = PFN_vkCreateDevice(link->u.pLayerInfo->pfnNextGetInstanceProcAddr(g_instance, "vkCreateDevice"));
  link->u.pLayerInfo = link->u.pLayerInfo->pNext;
  // The driver ignores the feature structures of extensions it is not asked for.
  std::vector<const char*> names;
  for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
    if (!Simulated(info->ppEnabledExtensionNames[i])) names.push_back(info->ppEnabledExtensionNames[i]);
  }
  VkDeviceCreateInfo reduced = *info;
  reduced.enabledExtensionCount = uint32_t(names.size());
  reduced.ppEnabledExtensionNames = names.data();
  const VkResult result = create(physical, &reduced, allocator, out);
  g_device = *out;
  if (kGpuSpike && result == VK_SUCCESS) {
    VkPhysicalDeviceProperties properties{};
    PFN_vkGetPhysicalDeviceProperties(g_gipa(g_instance, "vkGetPhysicalDeviceProperties"))(physical, &properties);
    g_timestamp_ns = properties.limits.timestampPeriod;
  }
  return result;
}

constexpr VkSwapchainCreateFlagsKHR kWait2 = VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR;
bool g_swapchain_wait2 = false, g_lost = false;

VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* info,
                                                  const VkAllocationCallbacks* allocator, VkSwapchainKHR* out) {
  g_swapchain_wait2 = (info->flags & kWait2) == kWait2;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_shown.clear();
    g_lost = false;
  }
  VkSwapchainCreateInfoKHR plain = *info;
  plain.flags &= ~kWait2;
  return PFN_vkCreateSwapchainKHR(g_gdpa(device, "vkCreateSwapchainKHR"))(device, &plain, allocator, out);
}

// Emulate an engine with outstanding work when the CPU submits a frame.
// Delay completion *notification* only, independently of the duration of
// the actual GPU commands. Do not sleep in vkQueueSubmit or under a lock.
static std::map<VkFence, uint64_t> g_notify;
static const bool kBlock = getenv("ZEROFG_FAKE_BLOCK") != nullptr;
static const bool kBusySlot = getenv("ZEROFG_FAKE_BUSY_SLOT") != nullptr;
static const bool kAcquire = getenv("ZEROFG_FAKE_ACQUIRE") != nullptr;
static bool g_probe_started = false, g_probe_active = false;
static bool g_refuse_extra = false;
// Report three expensive passes, then return the actual timestamps again
// or emulate a reduced grid that still takes 18 ms per interpolation.
// This tests live recovery and the output of the reduced grid independently
// of whether a particular test GPU is fast enough to trigger it naturally.
VKAPI_ATTR VkResult VKAPI_CALL GetQueryPoolResults(VkDevice device, VkQueryPool pool, uint32_t first, uint32_t count,
                                                  size_t length, void* data, VkDeviceSize stride, VkQueryResultFlags flags) {
  auto next = PFN_vkGetQueryPoolResults(g_gdpa(device, "vkGetQueryPoolResults"));
  const VkResult result = next(device, pool, first, count, length, data, stride, flags);
  if (result == VK_SUCCESS && g_timestamp_ns > 0 && flags == VK_QUERY_RESULT_64_BIT &&
      first == 0 && (count == 2 || count == 4) && stride == 8 && length >= count * stride) {
    std::lock_guard<std::mutex> lock(g_mutex);
    static int spikes = 0;
    if (spikes < 3 || kGpuMargin) {
      auto* times = static_cast<uint64_t*>(data);
      const double duration = spikes < 3 ? 22000000.0 : 18000000.0;
      times[1] = times[0] + uint64_t(duration * double(TestClockScale()) / double(g_timestamp_ns));
      // The fake spike replaces the total. Do not attribute it to composition.
      if (count == 4) times[2] = times[3] = times[0];
      ++spikes;
    }
  }
  return result;
}

static const uint64_t kTail = [] {
  const char* value = getenv("ZEROFG_FAKE_FENCE_MS");
  return value ? uint64_t(std::clamp(atoi(value), 0, 60)) * 1000000 : 0;
}();
static const bool kTailBurst = getenv("ZEROFG_FAKE_FENCE_BURST") != nullptr;

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo* info, VkFence fence) {
  if (fence) {
    std::lock_guard<std::mutex> lock(g_mutex);
    // Every 23rd layer submission finishes just after the next 30 fps
    // arrival. Leave the game's own TRANSFER wait and all GPU times alone.
    static unsigned layer_submits = 0;
    const bool burst = kTailBurst && count == 1 && info->waitSemaphoreCount &&
                       info->pWaitDstStageMask[0] == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT &&
                       ++layer_submits % 23 == 0;
    g_notify[fence] = Now() + kTail + (burst ? 9000000 : 0);
  }
  return PFN_vkQueueSubmit(g_gdpa(g_device, "vkQueueSubmit"))(queue, count, info, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL WaitForFences(VkDevice device, uint32_t count, const VkFence* fences,
                                             VkBool32 all, uint64_t timeout) {
  const VkResult result = PFN_vkWaitForFences(g_gdpa(device, "vkWaitForFences"))(device, count, fences, all, timeout);
  if (kBusySlot && timeout == 0 && count == 1 && result == VK_SUCCESS) {
    // Only simulate a busy submitted slot after warm-up. Never mask driver
    // errors or disturb the game's and worker's blocking waits.
    std::lock_guard<std::mutex> lock(g_mutex);
    static unsigned polls = 0;
    // A successful blocking wait below removes the submission. The layer
    // must not poll it again after the presentation worker has retired it.
    if (!g_notify.count(*fences)) {
      fprintf(stderr, "VALIDATION: redundant poll of a completed worker fence\n");
    } else if (++polls == 36) {
      fprintf(stderr, "TEST: injected busy slot\n");
      return VK_TIMEOUT;
    }
  }
  if (result != VK_SUCCESS || count != 1 || timeout < 1000000000ull) return result;
  uint64_t deadline = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (auto it = g_notify.find(*fences); it != g_notify.end()) {
      deadline = it->second;
      g_notify.erase(it);
    }
  }
  const uint64_t now = Now();
  if (deadline > now) {
    timespec ts{0, long((deadline - now) * TestClockScale())};
    nanosleep(&ts, nullptr);
  }
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout,
                                                  VkSemaphore semaphore, VkFence fence, uint32_t* index) {
  if (timeout == 0) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_probe_active) {
      fprintf(stderr, "VALIDATION: concurrent acquire entered the driver during present\n");
      return VK_NOT_READY;
    }
    if (g_refuse_extra) {
      g_refuse_extra = false;
      return VK_NOT_READY;
    }
  }
  return PFN_vkAcquireNextImageKHR(g_gdpa(device, "vkAcquireNextImageKHR"))(device, swapchain, timeout, semaphore, fence, index);
}

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) {
  static PFN_vkQueuePresentKHR next;
  static FILE* const file = [] {
    const char* folder = getenv("ZEROFG_DUMP");
    return folder ? fopen((std::string(folder) + "/display.csv").c_str(), "w") : nullptr;
  }();
  // ZEROFG_FAKE_LOST=N: from the Nth present on the swapchain is out of date, until the game makes another.
  static const int lost_at = [] {
    const char* value = getenv("ZEROFG_FAKE_LOST");
    return value ? atoi(value) : 0;
  }();
  static int presents = 0;
  bool delayed = false, probe = false;
  bool lost;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (++presents == lost_at) g_lost = true;
    lost = g_lost;
  }
  if (!lost) {
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t vsync = std::max((Now() + kLatch - kPhase) / kPeriod + 1, g_last_vsync + 1);
    g_last_vsync = vsync;
    if (file) fprintf(file, "%llu\n", static_cast<unsigned long long>(vsync)), fflush(file);
    bool has_id = false;
    for (auto* node = static_cast<const VkBaseInStructure*>(info->pNext); node; node = node->pNext) {
      // The two versions' structures have the same fields.
      if (node->sType != VK_STRUCTURE_TYPE_PRESENT_ID_KHR && node->sType != VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR) continue;
      const uint64_t id = reinterpret_cast<const VkPresentIdKHR*>(node)->pPresentIds[0];
      has_id = true;
      if (kBlock && (id == 60 || id == 120)) delayed = true;
      if (kBlock && (id == 90 || id == 150)) g_refuse_extra = true;
      if (!g_shown.empty() && id <= g_shown.rbegin()->first) fprintf(stderr, "VALIDATION: present id %llu goes back\n",
                                                                      static_cast<unsigned long long>(id));
      g_shown[id] = vsync;
    }
    // The test game numbers all real presents. Hold a synthetic present
    // after warm-up, inside the layer's swapchain lock but outside g_mutex.
    if (kAcquire && !has_id && !g_probe_started && !g_shown.empty() && g_shown.rbegin()->first >= 60)
      probe = g_probe_started = g_probe_active = true;
  }
  if (!next) next = PFN_vkQueuePresentKHR(g_gdpa(g_device, "vkQueuePresentKHR"));
  VkPresentInfoKHR plain = *info;
  plain.pNext = nullptr;
  const VkResult result = next(queue, &plain);  // also when lost: a refused present still uses its semaphores
  if (probe) {
    // Synchronize through run.py's private temporary directory. Only the
    // watchdog uses wall time. Passing requires both calls before release.
    if (FILE* marker = fopen("acquire-held", "w")) fclose(marker);
    const uint64_t limit = Now() + 250000000;
    FILE* ack = nullptr;
    while (!(ack = fopen("acquire-checked", "r")) && Now() < limit) {
      timespec ts{0, 100000};
      nanosleep(&ts, nullptr);
    }
    if (ack) fclose(ack);
    else fprintf(stderr, "VALIDATION: game acquire blocked behind a synthetic present\n");
    std::lock_guard<std::mutex> lock(g_mutex);
    g_probe_active = false;
  }
  if (delayed) {
    // The compositor accepted the real but the CPU returns past the next tick.
    timespec ts{0, long(22000000 * TestClockScale())};
    nanosleep(&ts, nullptr);
  }
  return lost ? VK_ERROR_OUT_OF_DATE_KHR : result;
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

VKAPI_ATTR VkResult VKAPI_CALL WaitForPresent2KHR(VkDevice device, VkSwapchainKHR swapchain, const VkPresentWait2InfoKHR* info) {
  if (!g_swapchain_wait2) fprintf(stderr, "VALIDATION: vkWaitForPresent2KHR on a swapchain made without its flags\n");
  return WaitForPresentKHR(device, swapchain, info->presentId, info->timeout);
}

PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char* name) {
  if (kGpuSpike && !strcmp(name, "vkGetQueryPoolResults")) return PFN_vkVoidFunction(GetQueryPoolResults);
  if ((kBlock || kAcquire) && !strcmp(name, "vkAcquireNextImageKHR")) return PFN_vkVoidFunction(AcquireNextImageKHR);
  if ((kTail || kBusySlot) && !strcmp(name, "vkQueueSubmit")) return PFN_vkVoidFunction(QueueSubmit);
  if ((kTail || kBusySlot) && !strcmp(name, "vkWaitForFences")) return PFN_vkVoidFunction(WaitForFences);
  if (!strcmp(name, "vkGetDeviceProcAddr")) return PFN_vkVoidFunction(GetDeviceProcAddr);
  if (!strcmp(name, "vkQueuePresentKHR")) return PFN_vkVoidFunction(QueuePresentKHR);
  if (!strcmp(name, "vkWaitForPresentKHR")) return PFN_vkVoidFunction(WaitForPresentKHR);
  if (!strcmp(name, "vkWaitForPresent2KHR")) return PFN_vkVoidFunction(WaitForPresent2KHR);
  if (!strcmp(name, "vkCreateSwapchainKHR")) return PFN_vkVoidFunction(CreateSwapchainKHR);
  return g_gdpa(device, name);
}

PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char* name) {
  if (kGpuSpike && !strcmp(name, "vkGetQueryPoolResults")) return PFN_vkVoidFunction(GetQueryPoolResults);
  if ((kBlock || kAcquire) && !strcmp(name, "vkAcquireNextImageKHR")) return PFN_vkVoidFunction(AcquireNextImageKHR);
  if ((kTail || kBusySlot) && !strcmp(name, "vkQueueSubmit")) return PFN_vkVoidFunction(QueueSubmit);
  if ((kTail || kBusySlot) && !strcmp(name, "vkWaitForFences")) return PFN_vkVoidFunction(WaitForFences);
  if (!strcmp(name, "vkGetInstanceProcAddr")) return PFN_vkVoidFunction(GetInstanceProcAddr);
  if (!strcmp(name, "vkCreateInstance")) return PFN_vkVoidFunction(CreateInstance);
  if (!strcmp(name, "vkCreateDevice")) return PFN_vkVoidFunction(CreateDevice);
  if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return PFN_vkVoidFunction(EnumerateDeviceExtensionProperties);
  if (!strncmp(name, "vkGetPhysicalDeviceFeatures2", 28)) return PFN_vkVoidFunction(GetPhysicalDeviceFeatures2);
  if (!strcmp(name, "vkQueuePresentKHR")) return PFN_vkVoidFunction(QueuePresentKHR);
  if (!strcmp(name, "vkWaitForPresentKHR")) return PFN_vkVoidFunction(WaitForPresentKHR);
  if (!strcmp(name, "vkWaitForPresent2KHR")) return PFN_vkVoidFunction(WaitForPresent2KHR);
  if (!strcmp(name, "vkCreateSwapchainKHR")) return PFN_vkVoidFunction(CreateSwapchainKHR);
  if (!strcmp(name, "vkGetPhysicalDeviceSurfaceCapabilities2KHR")) {
    return PFN_vkVoidFunction(GetPhysicalDeviceSurfaceCapabilities2KHR);
  }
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
