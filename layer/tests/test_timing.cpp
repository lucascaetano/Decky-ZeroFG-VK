// SPDX-License-Identifier: Apache-2.0
// Included by units.cpp. Exercise the optional present queue without a Vulkan driver.
#include "deck_timing.h"

static void TestDeckTiming() {
  using namespace zfgl;
  struct Fake {
    bool query = false, monotonic = false;
    uint32_t capacity = 0, reads = 0;
    uint64_t ready = 0, stamp = 0, counter = 7;
    VkResult status = VK_SUCCESS;
  };
  static Fake mock;
  mock = {};
  Device device;
  device.instance = std::make_shared<Instance>();
  device.instance->GetPhysicalDeviceSurfaceCapabilities2KHR =
      [](VkPhysicalDevice, const VkPhysicalDeviceSurfaceInfo2KHR*, VkSurfaceCapabilities2KHR* caps) {
        auto* ids = static_cast<VkSurfaceCapabilitiesPresentId2KHR*>(caps->pNext);
        auto* timing = static_cast<VkPresentTimingSurfaceCapabilitiesEXT*>(ids->pNext);
        ids->presentId2Supported = timing->presentTimingSupported = VK_TRUE;
        if (mock.query) timing->presentStageQueries = VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT;
        return VK_SUCCESS;
      };
  device.GetSwapchainTimeDomainPropertiesEXT =
      [](VkDevice, VkSwapchainKHR, VkSwapchainTimeDomainPropertiesEXT* props, uint64_t* counter) {
        props->timeDomainCount = 1;
        props->pTimeDomains[0] = mock.monotonic ? VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR : VK_TIME_DOMAIN_DEVICE_KHR;
        props->pTimeDomainIds[0] = 81;
        *counter = mock.counter;
        return VK_SUCCESS;
      };
  device.SetSwapchainPresentTimingQueueSizeEXT = [](VkDevice, VkSwapchainKHR, uint32_t size) {
    mock.capacity = size;
    return mock.status;
  };
  device.GetPastPresentationTimingEXT =
      [](VkDevice, const VkPastPresentationTimingInfoEXT* info, VkPastPresentationTimingPropertiesEXT* props) {
        ++mock.reads;
        EXPECT(!info->flags && props->presentationTimingCount == 1, "unexpected timing query");
        props->timeDomainsCounter = mock.counter;
        if (!mock.ready) props->presentationTimingCount = 0;
        else {
          auto& report = *props->pPresentationTimings;
          EXPECT(report.presentStageCount == 1, "wrong number of timing stages");
          report.presentId = mock.ready;
          report.timeDomain = VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR;
          report.timeDomainId = 81;
          report.reportComplete = VK_TRUE;
          report.pPresentStages[0] = {VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT, mock.stamp};
        }
        return mock.status;
      };

  VkSwapchainCreateInfoKHR create{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  create.surface = reinterpret_cast<VkSurfaceKHR>(uintptr_t(1));
  const auto chain_handle = reinterpret_cast<VkSwapchainKHR>(uintptr_t(2));
  DeckTiming timing;
  EXPECT(!DeckTiming::Enable(device, create) && !create.flags, "timing enabled without device support");
  device.present_timing = true;
  EXPECT(!DeckTiming::Enable(device, create) && !create.flags, "missing queue stage");
  mock.query = true;
  create.flags = VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR;
  EXPECT(!DeckTiming::Enable(device, create), "application IDs taken over");
  create.flags = 0;
  EXPECT(DeckTiming::Enable(device, create), "timing not offered");
  EXPECT(!timing.Init(device, chain_handle, create.flags) && !mock.capacity, "mixing device and host clocks");
  mock.monotonic = true;
  mock.status = VK_NOT_READY;
  EXPECT(!timing.Init(device, chain_handle, create.flags), "queue creation failure ignored");
  mock.status = VK_SUCCESS;
  EXPECT(timing.Init(device, chain_handle, create.flags), "timing initialization failed");
  uint64_t id = 100;
  auto submit = [&](uint64_t start) {
    DeckTiming::Request request;
    const void* chain = nullptr;
    if (timing.Attach(request, chain, id)) {
      EXPECT(chain == &request.timings && request.timings.pNext == &request.identifier &&
                 request.identifier.pPresentIds == &request.id && request.id == id &&
                 !request.query.targetTime && request.query.timeDomainId == 81,
             "timing changed target or mismatched ID");
    }
    return timing.Collect(request, VK_SUCCESS, start, start + 100);
  };
  for (unsigned i = 0; i < 40; ++i) EXPECT(!submit(1000 + 100 * i), "fabricated a delayed report");
  EXPECT(id > 100 && id - 100 < mock.capacity && mock.reads <= 40, "unbounded queue or polling");
  mock.ready = 101;
  mock.stamp = 1300;
  mock.status = VK_INCOMPLETE;
  EXPECT(submit(5000) == 300, "wrong queue duration for oldest present");
  mock.ready = 102;
  mock.stamp = 0;
  EXPECT(!submit(5100) && timing.Active(), "missing stage timestamp counted");
  ++mock.counter;
  EXPECT(!submit(5200) && !timing.Active(), "changed clock domain must disable timing");
  const auto last = id;
  EXPECT(!submit(5300) && id == last, "disabled timing consumed a present ID");
}
