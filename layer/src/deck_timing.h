// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "device.h"
#ifdef ZFGL_DUMP
#include "../tests/test_clock.h"
#endif

namespace zfgl {

// Optional, swapchain-local observation of queue completion. No target times,
// waits or changes to pacing. Only the serial presenter touches the FIFO.
class DeckTiming {
 public:
  struct Request {
    uint64_t id = 0;
    VkPresentId2KHR identifier;
    VkPresentTimingInfoEXT query;
    VkPresentTimingsInfoEXT timings;
  };

  static bool Enable(const Device& device, VkSwapchainCreateInfoKHR& info) {
    if (!device.present_timing || !device.instance || !device.instance->GetPhysicalDeviceSurfaceCapabilities2KHR ||
        !device.SetSwapchainPresentTimingQueueSizeEXT || !device.GetSwapchainTimeDomainPropertiesEXT ||
        !device.GetPastPresentationTimingEXT || !info.surface ||
        (info.flags & (kFlags | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR))) return false;
    VkPhysicalDeviceSurfaceInfo2KHR surface{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR, nullptr, info.surface};
    VkPresentTimingSurfaceCapabilitiesEXT timing{VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT};
    VkSurfaceCapabilitiesPresentId2KHR id{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR, &timing};
    VkSurfaceCapabilities2KHR caps{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR, &id};
    if (device.instance->GetPhysicalDeviceSurfaceCapabilities2KHR(device.physical, &surface, &caps) != VK_SUCCESS ||
        !id.presentId2Supported || !timing.presentTimingSupported || !(timing.presentStageQueries & kQueue)) return false;
    info.flags |= kFlags;
    return true;
  }

  // Run once during construction, before handing this swapchain to any other thread.
  bool Init(const Device& device, VkSwapchainKHR swapchain, VkSwapchainCreateFlagsKHR flags) {
    if (!device.present_timing || (flags & kFlags) != kFlags || !device.GetSwapchainTimeDomainPropertiesEXT ||
        !device.SetSwapchainPresentTimingQueueSizeEXT || !device.GetPastPresentationTimingEXT) return false;
    // The layer's host timestamps use CLOCK_MONOTONIC. A local, raw or device
    // clock cannot be compared to these timestamps without calibration.
    std::array<VkTimeDomainKHR, 16> domains{};
    std::array<uint64_t, 16> ids{};
    VkSwapchainTimeDomainPropertiesEXT props{VK_STRUCTURE_TYPE_SWAPCHAIN_TIME_DOMAIN_PROPERTIES_EXT, nullptr,
                                             uint32_t(domains.size()), domains.data(), ids.data()};
    if (device.GetSwapchainTimeDomainPropertiesEXT(device.handle, swapchain, &props, &domain_counter_) != VK_SUCCESS ||
        props.timeDomainCount > domains.size()) return false;
    for (uint32_t i = 0; i < props.timeDomainCount; ++i) {
      if (domains[i] != VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR) continue;
      if (device.SetSwapchainPresentTimingQueueSizeEXT(device.handle, swapchain, 2 * kPending) != VK_SUCCESS)
        return false;
      domain_ = ids[i];
      device_ = &device;
      swapchain_ = swapchain;
      active_.store(true, std::memory_order_relaxed);
      return true;
    }
    return false;
  }

  bool Active() const { return active_.load(std::memory_order_relaxed); }

  // ID2 shares the ID namespace with present_id. Take exactly one value
  // from the layer's existing counter, never from a game-owned sequence.
  bool Attach(Request& request, const void*& chain, uint64_t& next_id) const {
    if (!Active() || chain || pending_ >= kPending || next_id == UINT64_MAX) return false;
    request.id = ++next_id;
    request.identifier = {VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR, nullptr, 1, &request.id};
    request.query = {VK_STRUCTURE_TYPE_PRESENT_TIMING_INFO_EXT, nullptr, 0, 0, domain_, kQueue, 0};
    request.timings = {VK_STRUCTURE_TYPE_PRESENT_TIMINGS_INFO_EXT, &request.identifier, 1, &request.query};
    chain = &request.timings;
    return true;
  }

  // At most one asynchronous query per submission, even when reports are late.
  // Bound outstanding requests below the allocated capacity: a full Vulkan
  // timing queue would cause vkQueuePresentKHR itself to fail.
  uint64_t Collect(const Request& request, VkResult result, uint64_t started, uint64_t ended, bool allow_poll = true) {
    if (!Active()) return 0;
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) return Disable();
    const bool poll = pending_ != 0;
    if (request.id) {
      if (pending_ >= kPending) return Disable();
      submitted_[(head_ + pending_++) % kPending] = {request.id, started};
    }
    if (!poll || !allow_poll) return 0;
    VkPastPresentationTimingInfoEXT info{VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_INFO_EXT, nullptr, 0, swapchain_};
    VkPresentStageTimeEXT stage{};
    VkPastPresentationTimingEXT report{VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_EXT};
    report.presentStageCount = 1;
    report.pPresentStages = &stage;
    VkPastPresentationTimingPropertiesEXT props{VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_PROPERTIES_EXT};
    props.presentationTimingCount = 1;
    props.pPresentationTimings = &report;
    const VkResult query = device_->GetPastPresentationTimingEXT(device_->handle, &info, &props);
    if ((query != VK_SUCCESS && query != VK_INCOMPLETE) || props.timeDomainsCounter != domain_counter_) return Disable();
    if (!props.presentationTimingCount) return 0;
    const auto oldest = submitted_[head_];
    if (!report.reportComplete || report.presentId != oldest.id || report.timeDomainId != domain_ ||
        report.timeDomain != VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR) return Disable();
    head_ = (head_ + 1) % kPending;
    --pending_;
    if (report.presentStageCount != 1 || stage.stage != kQueue) return 0;
#ifdef ZFGL_DUMP
    stage.time /= TestClockScale();
#endif
    if (stage.time <= oldest.started || stage.time > ended) return 0;
    return stage.time - oldest.started;
  }

 private:
  uint64_t Disable() {
    active_.store(false, std::memory_order_relaxed);
    return 0;
  }
  static constexpr VkSwapchainCreateFlagsKHR kFlags =
      VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT;
  static constexpr VkPresentStageFlagsEXT kQueue = VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT;
  static constexpr uint32_t kPending = 8;
  struct Entry { uint64_t id, started; };
  std::array<Entry, kPending> submitted_{};
  uint32_t head_ = 0, pending_ = 0;
  uint64_t domain_ = 0, domain_counter_ = 0;
  const Device* device_ = nullptr;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  std::atomic<bool> active_{false};
};

}  // namespace zfgl
