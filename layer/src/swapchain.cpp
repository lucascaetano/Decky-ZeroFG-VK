// SPDX-License-Identifier: Apache-2.0
#include "swapchain.h"
#include "pipeline_cache.h"
#ifdef ZFGL_DUMP
#include "../tests/test_clock.h"
#endif

#include "overlay_text.h"

#include <pthread.h>

#include <algorithm>
#include <utility>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <initializer_list>

namespace zfgl {

namespace {

constexpr uint64_t kBreakNs = 250000000ull;  // a longer gap is a pause or a load: no pair across it
constexpr uint64_t kFenceNs = 2000000000ull;
constexpr uint64_t kAcquireNs = 2000000ull;  // a generated frame without an image by then is skipped
constexpr uint64_t kStatusNs = 1000000000ull;
constexpr uint32_t kReportsPerLogLine = 10;
// The most one submission counts for in the pacing. Real frames wait for that long, and the measure looks 64 frames back: a
// shader compiled in the middle of the game would hold everything after it.
constexpr uint64_t kSlowestNs = 70000000ull;
constexpr uint32_t kLateRun = 16;
constexpr uint64_t kProbeAgainNs = 20000000000ull;  // after a measuring that gave nothing, twice at most
constexpr uint64_t kProbeLateNs = 60000000000ull;   // the least between two because most frames are late; 4 times as long after each
constexpr double kKeepsUp = 0.8;  // a display that takes this part of the refresh in frames does run at about that refresh
constexpr uint32_t kRecent = 128;

}  // namespace

VkFormat UnormFormat(VkFormat format) {
  switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
      return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
      return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
      return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
    case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
      return format;
    default:
      return VK_FORMAT_UNDEFINED;
  }
}

// A surface can support A2R10G10B10 for presentation and raw copies, but not
// as a blit destination. On such drivers pass the packed words through the
// engine's native A2B10G10R10 format. Copies in BOTH directions preserve their
// bits, including the channel order as seen on screen. Never reinterpret just
// one side of the pair. Leave the normal path alone if blitting is supported.
static VkFormat EngineFormat(const Device& device, VkFormat format) {
  if (format != VK_FORMAT_A2R10G10B10_UNORM_PACK32) return format;
  VkFormatProperties properties{};
  device.instance->GetPhysicalDeviceFormatProperties(device.physical, format, &properties);
  if (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) return format;
  return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
}

// The second version of the extensions also has to be asked for swapchain by swapchain.
static Feedback SwapchainFeedback(Feedback device, VkSwapchainCreateFlagsKHR flags) {
  constexpr VkSwapchainCreateFlagsKHR kBoth =
      VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR;
  return device == Feedback::kGame2 && (flags & kBoth) != kBoth ? Feedback::kNone : device;
}

Swapchain::Swapchain(Device& device, VkSwapchainKHR handle, const VkSwapchainCreateInfoKHR& info, ConfigWatcher config)
    : device_(device),
      handle_(handle),
      extent_(info.imageExtent),
      unorm_format_(UnormFormat(info.imageFormat)),
      engine_format_(EngineFormat(device, unorm_format_)),
      feedback_(SwapchainFeedback(device.feedback, info.flags)),
      copy_output_(engine_format_ != info.imageFormat),
      config_(std::move(config)) {
  direct_storage_ = info.imageFormat == VK_FORMAT_R8G8B8A8_UNORM &&
                    !(info.flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) &&
                    (info.imageUsage & VK_IMAGE_USAGE_STORAGE_BIT);
  timing_.Init(device_, handle_, info.flags);
  uint32_t count = 0;
  device_.GetSwapchainImagesKHR(device_.handle, handle_, &count, nullptr);
  std::vector<VkImage> images(count);
  device_.GetSwapchainImagesKHR(device_.handle, handle_, &count, images.data());
  targets_.resize(count);
  for (uint32_t i = 0; i < count; ++i) targets_[i].image = images[i];
  overlay_ = std::make_unique<Overlay>(device_, extent_, unorm_format_,
                                       info.imageColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT, count);
}

Swapchain::~Swapchain() {
  StopThreads();
  DestroyResources();
#ifdef ZFGL_DUMP
  DestroyDumps();  // a game that never needed the engine
#endif
}

// ---- resources ------------------------------------------------------------------------------------------------------

void Swapchain::Fail(const std::string& reason) {
  failed_ = true;
  failed_compat_ = engine_compat_;
  reason_ = reason;
  Log("frame generation off for this swapchain: %s", reason.c_str());
}

bool Swapchain::CreateOwnedImage(VkImageUsageFlags usage, OwnedImage& out) {
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = engine_format_;
  info.extent = {extent_.width, extent_.height, 1};
  info.mipLevels = info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  if (device_.CreateImage(device_.handle, &info, nullptr, &out.image) != VK_SUCCESS) return false;
  VkMemoryRequirements needs{};
  device_.GetImageMemoryRequirements(device_.handle, out.image, &needs);
  uint32_t type = UINT32_MAX;
  for (uint32_t i = 0; i < device_.memory.memoryTypeCount; ++i) {
    if (!(needs.memoryTypeBits & (1u << i))) continue;
    if (type == UINT32_MAX) type = i;
    if (device_.memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
      type = i;
      break;
    }
  }
  VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocate.allocationSize = needs.size;
  allocate.memoryTypeIndex = type;
  if (type == UINT32_MAX || device_.AllocateMemory(device_.handle, &allocate, nullptr, &out.memory) != VK_SUCCESS ||
      device_.BindImageMemory(device_.handle, out.image, out.memory, 0) != VK_SUCCESS) {
    return false;
  }
  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = out.image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = engine_format_;
  view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  return device_.CreateImageView(device_.handle, &view, nullptr, &out.view) == VK_SUCCESS;
}

void Swapchain::DestroyOwnedImage(OwnedImage& image) {
  device_.DestroyImageView(device_.handle, image.view, nullptr);
  device_.DestroyImage(device_.handle, image.image, nullptr);
  device_.FreeMemory(device_.handle, image.memory, nullptr);
  image = {};
}

bool Swapchain::CreateResources(Queue& queue) {
  const VkDevice dev = device_.handle;
  queue_ = &queue;
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool.queueFamilyIndex = queue.family;
  if (device_.CreateCommandPool(dev, &pool, nullptr, &pool_) != VK_SUCCESS) return false;
  std::array<VkCommandBuffer, kSlots> buffers{};
  VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocate.commandPool = pool_;
  allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  static_assert(2 * kDeckSlots <= kSlots);
  allocate.commandBufferCount = deck_enabled_ ? 2 * slot_count_ : slot_count_;
  if (device_.AllocateCommandBuffers(dev, &allocate, buffers.data()) != VK_SUCCESS) return false;
  const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  for (uint32_t i = 0; i < slot_count_; ++i) {
    // Made below the loader: it has to be given the dispatch table the layers under this one look for.
    if (device_.set_loader_data(dev, buffers[i]) != VK_SUCCESS) return false;
    slots_[i].cmd = buffers[i];
    if (device_.CreateFence(dev, &fence, nullptr, &slots_[i].fence) != VK_SUCCESS) return false;
    if (deck_enabled_) {
      if (queue.timestamp_bits && device_.timestamp_ns > 0 && device_.CreateQueryPool &&
          device_.DestroyQueryPool && device_.CmdResetQueryPool && device_.CmdWriteTimestamp &&
          device_.GetQueryPoolResults) {
        VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        query.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query.queryCount = 4;
        if (device_.CreateQueryPool(dev, &query, nullptr, &slots_[i].timestamps) != VK_SUCCESS)
          slots_[i].timestamps = VK_NULL_HANDLE;
      }
      slots_[i].prediction = buffers[slot_count_ + i];
      if (device_.set_loader_data(dev, slots_[i].prediction) != VK_SUCCESS) return false;
    }
    const uint32_t generated = deck_enabled_ ? 1 : kMaxGenerated;
    for (uint32_t j = 0; j < generated; ++j) {
      if (device_.CreateSemaphore(dev, &semaphore, nullptr, &slots_[i].acquired[j]) != VK_SUCCESS) return false;
    }
  }
  for (TargetImage& target : targets_) {
    if (device_.CreateSemaphore(dev, &semaphore, nullptr, &target.present_ready) != VK_SUCCESS) return false;
    if (deck_enabled_ && !engine_compat_ && direct_storage_) {
      VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
      view.image = target.image;
      view.viewType = VK_IMAGE_VIEW_TYPE_2D;
      view.format = VK_FORMAT_R8G8B8A8_UNORM;
      view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      if (device_.CreateImageView(dev, &view, nullptr, &target.output_view) != VK_SUCCESS)
        target.output_view = VK_NULL_HANDLE;
    }
  }
  constexpr VkImageUsageFlags kUsage =
      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  for (uint32_t i = 0; i <= slot_count_; ++i) {
    if (!CreateOwnedImage(kUsage, history_[i])) return false;
  }
  if (!copy_output_) return true;
  // Direct storage output avoids a redundant blit on the packed fallback.
  const VkImageUsageFlags storage = engine_format_ != unorm_format_ ? VK_IMAGE_USAGE_STORAGE_BIT : 0;
  return CreateOwnedImage(kUsage | storage, staging_);
}

Swapchain::EngineBuild Swapchain::CreateEngine(bool compat, uint32_t contexts, bool deck, bool reduced_flow) const {
  zerofg::CreateInfo info;
  info.vulkan.instance = device_.instance->handle;
  info.vulkan.physical_device = device_.physical;
  info.vulkan.device = device_.handle;
  info.vulkan.get_instance_proc_addr = NextGetInstanceProcAddr;
  info.mode = zerofg::Mode::kReallyZero;
  info.enable_prediction = deck;
  const uint64_t begin = NowNs();
#ifdef ZFGL_DUMP
  if (std::getenv("ZEROFG_TEST_NO_PREDICTION")) info.enable_prediction = false;
  if (reduced_flow && std::getenv("ZEROFG_TEST_REFUSE_GRID")) return {};
#endif
  info.reduce_flow = reduced_flow;
  DeckCache cache;
  if (deck && !compat) info.deck_cache = cache.Open(device_);
  info.capabilities = device_.caps;
  info.frame_context_count = contexts;
  EngineBuild build;
  // ZeroFG's contract: when Auto fails to create or to size, one more try on the portable backend.
  for (const auto backend : {zerofg::Backend::kAuto, zerofg::Backend::kCompat}) {
    if (compat && backend == zerofg::Backend::kAuto) continue;
    info.backend = backend;
    info.deck_rgba = deck && direct_storage_ && backend == zerofg::Backend::kAuto;
    build.engine = zerofg::Interpolator::Create(info, &build.status);
    if (build.engine) build.status = build.engine->Resize(extent_.width, extent_.height, engine_format_, engine_format_);
    if (build.engine && build.status == zerofg::Status::kSuccess) {
      build.backend = backend == zerofg::Backend::kAuto ? "auto" : "compat";
      build.reduced_flow = reduced_flow;
      cache.Save();
      break;
    }
    build.engine.reset();
  }
  build.duration_ns = NowNs() - begin;
  return build;
}

bool Swapchain::ActivateEngine(EngineBuild build) {
  if (!build.engine) {
    DestroyResources();
    Fail("the ZeroFG engine refused this device or size (status " + std::to_string(int(build.status)) + ")");
    return false;
  }
  engine_ = std::move(build.engine);
  backend_ = build.backend;
  reduced_flow_ = build.reduced_flow;
  if (deck_enabled_) {
    std::lock_guard lock(pace_mutex_);
    cadence_.window.build_ms += uint32_t(build.duration_ns / 1000000);
    quality_ = {};
  }
  if (reduced_flow_) Log("deck: reduced motion grid active, output stays %ux%u", extent_.width, extent_.height);
  StartThreads();
  Log("ready: %ux%u format %d%s, %zu images, backend %s, vsync feedback %s, %.0f ms%s", extent_.width, extent_.height,
      int(unorm_format_), engine_format_ != unorm_format_ ? " (packed copy)" : copy_output_ ? " (sRGB)" : "",
      targets_.size(), backend_, observer_.joinable() ? "yes" : "no",
      double(NowNs() - prepare_start_ns_) * 1e-6, deck_enabled_ ? " (async)" : "");
  return true;
}

bool Swapchain::EnsureEngine(Queue& queue, const Settings& settings) {
  const uint32_t slots = settings.deck_60 ? kDeckSlots : kSlots;
  const bool matches = queue_ == &queue && engine_compat_ == settings.compat && slot_count_ == slots;
  if (engine_ && matches) return true;
  if (builder_.joinable()) {
    if (!prepared_ready_.load()) return false;
    builder_.join();
    if (matches) return ActivateEngine(std::move(prepared_));
    prepared_ = {};  // the user changed the profile or the game changed queue during compilation
  }
  if (failed_ && failed_compat_ == settings.compat && slot_count_ == slots) return false;
  Flush();
  StopThreads();
  DestroyResources();
  ForgetPair();
  failed_ = false;
  reason_.clear();
  engine_compat_ = settings.compat;
  slot_count_ = slots;
  context_count_ = settings.deck_60 ? kDeckSlots + 1 : kEngineContexts;
  next_slot_ = next_context_ = multiplier_ = 0;
  constexpr VkQueueFlags kNeeded = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
  if ((queue.flags & kNeeded) != kNeeded) {
    Fail("the game presents from a queue without graphics and compute");
    return false;
  }
  prepare_start_ns_ = NowNs();
  if (!CreateResources(queue)) {
    DestroyResources();
    Fail("could not create the Vulkan resources");
    return false;
  }
  if (!settings.deck_60) return ActivateEngine(CreateEngine(settings.compat, context_count_, false));
  BuildDeckEngine(false);
  return false;
}

// On a GPU pause Passthrough has already drained the old jobs. Build once
// during the cooldown, reusing the swapchain, queue and presentation threads.
// Keep forwarding real frames. Restore the original engine if allocation fails.
void Swapchain::BuildDeckEngine(bool reduced_flow) {
  prepared_ready_ = false;
  builder_ = std::thread([this, compat = engine_compat_, contexts = context_count_, reduced_flow,
                          prior = std::move(engine_), backend = backend_]() mutable {
    prepared_ = CreateEngine(compat, contexts, true, reduced_flow);
    if (prior && (!prepared_.engine || (prior->CanPredict() && !prepared_.engine->CanPredict()))) {
      Log("deck: could not reduce the motion grid, retaining the previous engine");
      prepared_ = {std::move(prior), zerofg::Status::kSuccess, backend, false};
    }
    prior.reset();
    prepared_ready_ = true;
  });
}

// Speculative in either direction. Keep serving the live engine, and
// change grids only between completed jobs. Retire the old grid off-thread.
void Swapchain::TryGrid(uint64_t now, bool restore, bool reduce, bool compatible) {
  if (restoration_.joinable()) {
    if (!restore_ready_.load()) return;
    const bool eligible = restoring_ && compatible && (preparing_small_ ? reduce : restore) &&
                          restored_.engine && restored_.engine->CanPredict();
    if (eligible) {
      {
        std::unique_lock lock(job_mutex_, std::try_to_lock);
        if (!lock || pending_) return;
      }
      for (const Slot& s : slots_)
        if (s.fence_owner == FenceOwner::kGame &&
            device_.WaitForFences(device_.handle, 1, &s.fence, VK_TRUE, 0) != VK_SUCCESS) return;
    }
    restoration_.join();
    if (!restoring_) return;
    restoring_ = false;
    {
      std::lock_guard lock(pace_mutex_);
      cadence_.window.build_ms += uint32_t(restored_.duration_ns / 1000000);
    }
    if (preparing_small_ && (!restored_.engine || !restored_.engine->CanPredict()))
      smaller_after_ns_ = now + 30000000000ull;
    const bool smaller = std::exchange(preparing_small_, false);
    auto old = std::move(restored_.engine);
    if (eligible && old) {
      engine_.swap(old);
      backend_ = restored_.backend;
      reduced_flow_ = tried_reduced_flow_ = smaller;
      next_context_ = 0;
      ForgetPair();
      std::lock_guard lock(pace_mutex_);
      quality_ = {};
      budget_ = {};
      if (smaller) Log("deck: reduced motion grid active, output stays %ux%u", extent_.width, extent_.height);
      else Log("deck: full motion grid restored");
    }
    if (old) {
      restore_ready_ = false;
      restoration_ = std::thread([this, old = std::move(old)]() mutable {
        old.reset();
        restore_ready_ = true;
      });
    }
    return;
  }
  if (!compatible || (!reduce && !restore)) return;
  if (now < (reduce ? smaller_after_ns_ : restore_after_ns_)) return;
  preparing_small_ = reduce;
  if (reduce) smaller_after_ns_ = now + 5000000000ull;
  else restore_after_ns_ = now + 60000000000ull;
  restoring_ = true;
  restore_ready_ = false;
  restoration_ = std::thread([this, compat = engine_compat_, contexts = context_count_, reduce] {
    restored_ = CreateEngine(compat, contexts, true, reduce);
    restore_ready_ = true;
  });
}

void Swapchain::DestroyResources() {
  if (restoration_.joinable()) restoration_.join();
  restored_ = {};
  restoring_ = preparing_small_ = false;
  smaller_after_ns_ = restore_after_ns_ = 0;
  if (builder_.joinable()) builder_.join();
  prepared_ = {};
  backend_ = "none";
  tried_reduced_flow_ = reduced_flow_ = false;
  const VkDevice dev = device_.handle;
  for (Slot& slot : slots_) {
    if (slot.fence_owner != FenceOwner::kNone) device_.WaitForFences(dev, 1, &slot.fence, VK_TRUE, kFenceNs);
  }
  if (queue_) {
    // The fences say nothing about the presents, which still hold their semaphores.
    std::lock_guard<std::mutex> lock(queue_->mutex);
    device_.QueueWaitIdle(queue_->handle);
  }
  engine_.reset();
#ifdef ZFGL_DUMP
  DestroyDumps();
#endif
  for (Slot& slot : slots_) {
    device_.DestroyFence(dev, slot.fence, nullptr);
    if (slot.timestamps) device_.DestroyQueryPool(dev, slot.timestamps, nullptr);
    for (const VkSemaphore s : slot.acquired) device_.DestroySemaphore(dev, s, nullptr);
    slot = {};
  }
  for (TargetImage& target : targets_) {
    if (target.output_view) device_.DestroyImageView(dev, target.output_view, nullptr);
    target.output_view = VK_NULL_HANDLE;
    device_.DestroySemaphore(dev, target.present_ready, nullptr);
    target.present_ready = VK_NULL_HANDLE;
  }
  for (OwnedImage& image : history_) DestroyOwnedImage(image);
  DestroyOwnedImage(staging_);
  device_.DestroyCommandPool(dev, pool_, nullptr);
  pool_ = VK_NULL_HANDLE;
  queue_ = nullptr;
}

// ---- the game's thread ----------------------------------------------------------------------------------------------

void Swapchain::ForgetPair() {
  have_previous_ = false;
  std::lock_guard<std::mutex> lock(pace_mutex_);
  pacer_.Reset();
  readiness_.Reset();
  delay_count_ = late_run_ = 0;
  drain_ = false;
}

void Swapchain::Retire() {
  Flush();
  StopThreads();
  retired_ = true;
}

void Swapchain::ApplyFpsCap(double cap) {
  if (const uint64_t deadline = real_clock_.Deadline(cap > 0 ? NowNs() : 0, cap, return_advance_ns_))
    SleepUntilNs(deadline);
}

VkResult Swapchain::Present(Queue& queue, const VkPresentInfoKHR& info) {
  const uint64_t arrived = NowNs();
#ifdef ZFGL_DUMP
  trace_issue_ns_ = arrived;
#endif
  Settings settings = config_.Poll(arrived);
  const bool wanted = !retired_ && !yielded_ && settings.enabled && last_result_.load() >= 0;
  const bool deck = wanted && settings.deck_60;
  const bool automatic = wanted && !deck && settings.automatic;
  const bool menu = deck && settings.menu_until_ns > arrived && settings.menu_until_ns - arrived <= 2000000000;
  const bool was_deck = deck_enabled_;
  if (deck != deck_enabled_ || menu != menu_) {
    // Only offer a recent sample from this swapchain on entry. Forget it
    // when focus returns, including repeated quick menu opens.
    if (!menu || deck != was_deck || arrived < gameplay_sample_ns_ ||
        arrived - gameplay_sample_ns_ > 1500000000ull) gameplay_sample_ns_ = 0;
    menu_ = menu;
    Flush();
    ForgetPair();
    deck_enabled_ = deck;
    play_ = {};
    if (deck != was_deck || !settings.deck_real_cap) real_clock_ = {};
    pair_skipped_ = 0;
    tuner_ = {};
    std::lock_guard<std::mutex> lock(pace_mutex_);
    if (deck != was_deck) cadence_ = {};
    deck_ = {};
    budget_ = {};
    sequence_ = {};
    quality_ = {};
    ClearDeckSamples();
    probe_.Stop();
    probed_for_ = -1;
    measured_hz_ = 0;
  }
  probing_ = false;
  bool reduce_flow = false, pace_fills = false, restore = false;
  bool compatible = false, prepare = false;
  if (menu) {
    std::lock_guard lock(pace_mutex_);
    cadence_.State(arrived, true, false, false);
    settings.multiplier = 1;
    // Steam focus suspends only generation. Keep the requested game
    // ceiling so opening the panel cannot cause a burst of real frames.
    settings.fps_cap = settings.deck_real_cap;
  } else if (deck) {
    // Follow Gamescope, without injecting random probe delays into the game. Start
    // natively and defer engine allocation until the game actually needs a fill.
    std::lock_guard<std::mutex> lock(pace_mutex_);
    // Try the extended range during warm-up. If the optional prediction
    // pipeline failed to build, preserve the original native cutoff.
    const bool matching = engine_ && queue_ == &queue && slot_count_ == kDeckSlots && settings.compat == engine_compat_;
    compatible = matching && !builder_.joinable();
    const bool real_first = settings.predict_30 && (!matching || engine_->CanPredict());
    sequence_.Begin(arrived);
    const auto mode = deck_.Observe(arrived, settings.refresh_hz, real_first, settings.deck_real_cap);
    cadence_.State(arrived, false, mode == DeckPacer::Mode::kBusy, deck_.pressure() == DeckPacer::Pressure::kGpu);
    if (mode == DeckPacer::Mode::kBusy) quality_.Pressure();
    restore = matching && reduced_flow_ && mode == DeckPacer::Mode::kFill && quality_.Ready();
    pace_fills = real_first && settings.refresh_hz >= 59 && settings.refresh_hz <= 60 &&
                 mode == DeckPacer::Mode::kFill;
    if (budget_.Observe(arrived, pace_fills)) ++samples_.recovery_hits;
    // ReallyZero already uses its coarsest grid above 1600 px. Never
    // trade detail for a late fence, unavailable image or compositor stall.
    const bool can_reduce = !tried_reduced_flow_ && extent_.width <= 1600 && compatible;
    reduce_flow = can_reduce && deck_.pressure() == DeckPacer::Pressure::kGpu &&
                  !restoration_.joinable() && arrived >= smaller_after_ns_;
    prepare = can_reduce && real_first && settings.refresh_hz >= 59 && settings.refresh_hz <= 60 &&
              ((mode == DeckPacer::Mode::kFill && quality_.PrepareSmall(arrived)) ||
               (preparing_small_ && deck_.pressure() == DeckPacer::Pressure::kGpu));
    settings.automatic = true;
    settings.multiplier = mode == DeckPacer::Mode::kFill ? 2 : 1;
    settings.fps_cap = settings.deck_real_cap ? settings.deck_real_cap : DeckPacer::Target(settings.refresh_hz);
  } else if (wanted && settings.Active()) {
    settings.refresh_hz = Refresh(settings, arrived);
    if (automatic) {
      // While the refresh is measured no frame is generated, and nothing is known about the modes.
      settings.multiplier = probing_ ? 2 : tuner_.mode().multiplier;
      settings.fps_cap = probing_ ? 0 : tuner_.mode().cap;
    }
  }
  if (prepare || restore || restoration_.joinable()) TryGrid(arrived, restore, prepare, compatible);
  const bool generate = wanted && settings.Active() && EnsureEngine(queue, settings);
  if (deck && builder_.joinable()) {
    settings.multiplier = 1;
    if (!menu) { std::lock_guard lock(pace_mutex_); ++cadence_.window.warming; }
  }
  const bool native = (deck || automatic) && !settings.Active();
  return_advance_ns_ = 0;
  if (generate && !deck) ApplyFpsCap(settings.fps_cap);
  const uint64_t now = deck ? arrived : NowNs();
  ++real_count_;
  const bool overlay = settings.enabled && settings.overlay && !retired_ && !yielded_ && last_result_.load() >= 0 &&
                       overlay_->Prepare(queue);
  const VkResult result = generate ? Generate(queue, info, settings, now, overlay) : Passthrough(queue, info, overlay);
  if (reduce_flow && !generate && result >= 0) {
    tried_reduced_flow_ = true;
    prepare_start_ns_ = NowNs();
    Log("deck: GPU overload, preparing a smaller motion grid");
    BuildDeckEngine(true);
  }
  // Limit a fast game *after* handing its current frame to the driver. The next
  // simulation step can sample newer input. Slow games keep their full real rate.
  if (deck && result >= 0 && (native || generate)) {
    // Free mode avoids double pacing. An explicit real cap must also
    // operate while filling, or the game will oscillate between rates.
    ApplyFpsCap(generate && pace_fills && !settings.deck_real_cap ? 0 : settings.fps_cap);
    layer_delays_.Add(NowNs() - arrived);
  }
  if (automatic && !probing_ && (generate || native) &&
      tuner_.Observe(now, double(settings.refresh_hz), std::exchange(pair_skipped_, 0), settings.saver)) {
    const AutoTuner::Mode& mode = tuner_.mode();
    if (mode.multiplier == 1) Log("auto: no generated frames, the game did %.1f fps", tuner_.fps());
    else Log("auto: %.4g fps x%u for %.4g Hz, the game did %.1f", mode.cap, mode.multiplier, double(settings.refresh_hz), tuner_.fps());
    play_ = {};
  }
  if (now - stats_since_ns_ >= kStatusNs) {
    // Right before this one writes its own status: what the file says is then from the other, which writes as often.
    const bool yield = BiggerWindowElsewhere(extent_.width, extent_.height);
    if (yield != yielded_) Log("%s", yield ? "left to the bigger window of the same game" : "no bigger window any more");
    yielded_ = yield;
    const bool unsupported = failed_ && wanted && settings.Active();
    ReportStatus(settings, now, generate ? "active" : unsupported ? "unsupported" : native ? "native" : "passthrough");
  }
  return result;
}

float Swapchain::Refresh(const Settings& settings, uint64_t now) {
  // Only the display can tell, and the engine starts the thread that listens to it.
  if (!observer_.joinable()) return settings.refresh_hz;
  std::lock_guard<std::mutex> lock(pace_mutex_);
  trimming_ = !settings.refresh_forced;
  if (settings.refresh_forced) return settings.refresh_hz;
  if (settings.refresh_hz != probed_for_) {
    probed_for_ = settings.refresh_hz;
    measured_hz_ = 0;
    probe_failures_ = 0;
    next_probe_ns_ = now;
    late_wait_ns_ = kProbeLateNs;
    trim_.Forget();
  }
  if (next_probe_ns_ && now >= next_probe_ns_ && !probe_.active()) {
    next_probe_ns_ = 0;
    probed_ns_ = now;
    probe_.Start(now);
  }
  if (probe_.Expired(now)) {
    probe_.Stop();
    if (++probe_failures_ < 2) next_probe_ns_ = now + kProbeAgainNs;
    Log("refresh: not measured, the display showed too few frames");
  }
  probing_ = probe_.active();
  return measured_hz_ > 0 ? measured_hz_ : settings.refresh_hz;
}

void Swapchain::ObserveProbe(uint64_t actual_ns) {
  std::vector<uint64_t> times;
  {
    std::lock_guard<std::mutex> lock(pace_mutex_);
    if (!probe_.Observe(actual_ns)) return;
    times = probe_.times();
  }
  const double hz = RefreshProbe::Solve(times);  // a few ms: not with the lock
  std::lock_guard<std::mutex> lock(pace_mutex_);
  if (!probe_.active()) return;
  probe_.Stop();
  recent_ = recent_late_ = 0;
  trim_.Reset();
  delay_count_ = late_run_ = 0;  // the delays were counted in the old refreshes
  if (hz > 0) {
    if (std::abs(hz - double(measured_hz_)) >= 0.01 * hz) {
      // The system's own number is closer, when it is about the same. The decimals come later.
      const bool agrees = std::abs(hz - double(probed_for_)) < 0.01 * hz;
      if (measured_hz_ > 0) late_wait_ns_ = kProbeLateNs;
      measured_hz_ = agrees ? probed_for_ : float(hz);
      trim_.Forget();
    }
    probe_failures_ = 0;
    Log("refresh: the display runs at %.2f Hz, the system says %.2f", hz, double(probed_for_));
  } else {
    if (++probe_failures_ < 2) next_probe_ns_ = actual_ns + kProbeAgainNs;
    Log("refresh: not measured, the display's times fit no rate");
  }
}

void Swapchain::ObserveTrim(uint64_t actual_ns) {
  std::vector<uint64_t> times;
  uint64_t period;
  {
    std::lock_guard<std::mutex> lock(pace_mutex_);
    period = pacer_.period_ns();
    if (!trimming_ || !period || probe_.active()) {
      trim_.Reset();
      return;
    }
    if (!trim_.Observe(actual_ns)) return;
    times = trim_.Take();
  }
  const double hz = 1e9 / double(period);
  const double found = RefreshTrim::Solve(times, hz);  // about a millisecond: not with the lock
  std::lock_guard<std::mutex> lock(pace_mutex_);
  if (!trimming_ || probe_.active() || pacer_.period_ns() != period) return;
  if (const double exact = trim_.Accept(found, hz)) {
    measured_hz_ = float(exact);
    Log("refresh: %.3f Hz, after %.3f", exact, hz);
  }
}

VkResult Swapchain::Passthrough(Queue& queue, const VkPresentInfoKHR& info, bool overlay) {
  return_advance_ns_ = 0;
  Flush();
  if (have_previous_) ForgetPair();
  ++shown_count_;
  // The swapchain was created for FIFO alone (layer.cpp): that is the only mode a present may name.
  static constexpr VkPresentModeKHR kFifo = VK_PRESENT_MODE_FIFO_KHR;
  auto* mode = const_cast<VkSwapchainPresentModeInfoEXT*>(FindInChain<VkSwapchainPresentModeInfoEXT>(
      info.pNext, VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODE_INFO_EXT));
  const VkPresentModeKHR* const wanted = mode ? mode->pPresentModes : nullptr;
  if (mode) mode->pPresentModes = &kFifo;
  VkPresentInfoKHR present = info;
  VkSemaphore drawn = VK_NULL_HANDLE;
  if (overlay) {
    const uint32_t index = info.pImageIndices[0];
    drawn = overlay_->Submit(queue, index, targets_[index].image, info.waitSemaphoreCount, info.pWaitSemaphores);
  }
  if (drawn) {
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &drawn;
#ifdef ZFGL_DUMP
    DumpPresented(queue, targets_[info.pImageIndices[0]].image);
#endif
  }
  VkResult result;
  uint64_t sent = 0;
  {
    std::scoped_lock lock(swapchain_mutex_, queue.mutex);
    if (deck_enabled_) sent = NowNs();
    result = device_.QueuePresentKHR(queue.handle, &present);
  }
  if (deck_enabled_ && result >= 0 && !menu_) {
    std::lock_guard lock(pace_mutex_);
    if (result == VK_SUCCESS) deck_.Bypass(sent, NowNs());
    cadence_.Sent(sent, false);
  }
#ifdef ZFGL_DUMP
  if (deck_enabled_) {
    Job direct;
    direct.issue_ns = trace_issue_ns_;
    WriteTrace(direct, {info.pImageIndices[0], 0, true}, sent, NowNs(), result);
  }
#endif
  if (mode) mode->pPresentModes = wanted;
  const VkResult prior = VkResult(last_result_.load());
  if (result >= 0 && prior < 0) {
    if (info.pResults) info.pResults[0] = prior;
    return prior;
  }
  return result;
}

VkResult Swapchain::TryAcquire(VkSemaphore semaphore, uint32_t* index, bool wait) {
  const uint64_t deadline = NowNs() + kAcquireNs;
  for (;;) {
    VkResult result;
    {
      std::unique_lock<std::mutex> lock(swapchain_mutex_, std::defer_lock);
      if (wait) lock.lock();
      else if (!lock.try_lock()) return VK_NOT_READY;
      result = device_.AcquireNextImageKHR(device_.handle, handle_, 0, semaphore, VK_NULL_HANDLE, index);
    }
    if (!wait || (result != VK_NOT_READY && result != VK_TIMEOUT) || NowNs() >= deadline) return result;
    SleepUntilNs(NowNs() + 250000);
  }
}

zerofg::InlinePacer::Plan Swapchain::PlanPair(const Settings& settings, uint64_t now, uint64_t period, Job& job,
                                           bool& direct, bool& idle) {
  if (settings.deck_60) {
    bool single_real, single_fill;
    {
      std::lock_guard<std::mutex> lock(job_mutex_);
      idle = pending_ == 0;
      single_real = pending_ == 1 && !pending_fills_;
      single_fill = pending_ == 1 && pending_fills_ == 1;
    }
    std::lock_guard<std::mutex> lock(pace_mutex_);
    deck_.BeginPlan();
    const bool real_first = settings.predict_30 && engine_->CanPredict();
    auto times = deck_.Schedule(now, have_previous_, !idle, real_first, single_real, ShortQueueRequested());
    auto& detail = cadence_.window.detail;
    // A late prediction can still be in the presenter at the next real.
    // Preserve that order without putting a second CPU fence wait in front
    // of the real. Only a real-only decision with no planned hold qualifies.
    job.ordered_real = single_fill && real_first && settings.deck_real_cap &&
                       settings.refresh_hz >= 59 && settings.refresh_hz <= 60 &&
                       !times.direct && !times.generated_ns && times.real_ns <= now;
    if (job.ordered_real) times.real_ns = now;  // due on arrival, still subject to FIFO
    return_advance_ns_ = times.advance;
    if (times.ahead > 0 && idle && budget_.Probe()) {
      // Schedule has consumed this slot. Keep the immediate, fenced real
      // path and do not charge a deliberate probe to the fault counters.
      times = {0, now, true, 0, true};
      ++detail.probe;
      ++samples_.recovery_probes;
    }
    if (!have_previous_ || job.span_ns > DeckPacer::kMaxPairNs) {
      cadence_.window.Finish(DeckWindow::Outcome::kHistory, false);
    } else if (times.skipped) {
      const auto miss = deck_.LastMiss();
      switch (deck_.skip()) {
        case DeckPacer::Skip::kDrain: ++detail.drain; break;
        case DeckPacer::Skip::kFifo: ++detail.fifo; break;
        case DeckPacer::Skip::kMotion: ++detail.motion; break;
        case DeckPacer::Skip::kJitter: ++detail.jitter; break;
        case DeckPacer::Skip::kCost: ++detail.cost; break;
        default: break;
      }
      cadence_.window.Finish(miss == DeckPacer::Pressure::kQueue ? DeckWindow::Outcome::kQueue :
                             miss == DeckPacer::Pressure::kImage ? DeckWindow::Outcome::kImage :
                             miss == DeckPacer::Pressure::kDisplay ? DeckWindow::Outcome::kDriver :
                             DeckWindow::Outcome::kIntentional, false);
    } else if (!times.generated_ns) ++cadence_.window.no_extra;
    job.ahead = times.ahead;
    job.fixed_prediction = times.ahead > 0 && settings.deck_real_cap &&
                           settings.refresh_hz >= 59 && settings.refresh_hz <= 60;
    job.short_search = times.short_search && !reduced_flow_;
    job.stable = times.stable;
    job.search.requested = quality_.Iterations(job.short_search, times.stable, reduced_flow_);
    direct = times.direct;
    zerofg::InlinePacer::Plan plan;
    if (times.generated_ns) plan.outputs[plan.count++] = {times.generated_ns, 0.5f, false};
    plan.outputs[plan.count++] = {times.real_ns, 1.0f, true};
    plan.latency_ns = times.real_ns > now ? times.real_ns - now : 0;
    plan.skipped = times.skipped;
    return plan;
  }
  std::lock_guard<std::mutex> lock(pace_mutex_);
  if (!period && pacer_.period_ns()) pacer_ = zerofg::InlinePacer();  // the refresh became unknown
  if (period && !vsync_ns_) vsync_ns_ = now;
  pacer_.SetMultiplier(settings.multiplier);
  pacer_.ObserveVsync(period, vsync_ns_);
  auto plan = pacer_.PlanPair(now, now + readiness_.MarginNs(period), kMaxGenerated + 1);
  if (drain_ && plan.count > 1) {
    // A missed vsync left one more frame queued in the display than needed: give one generated frame up to win it back.
    for (uint32_t i = 1; i < plan.count; ++i) plan.outputs[i - 1] = plan.outputs[i];
    --plan.count;
    ++plan.skipped;
    drain_ = false;
  }
  return plan;
}

VkResult Swapchain::Generate(Queue& queue, const VkPresentInfoKHR& info, const Settings& settings, uint64_t now,
                             bool overlay) {
  const VkDevice dev = device_.handle;
  if (multiplier_ != settings.multiplier) {
    // The slots in use depend on the multiplier: start the new one with none in flight.
    Flush();
    for (Slot& slot : slots_) {
      if (slot.fence_owner != FenceOwner::kNone) device_.WaitForFences(dev, 1, &slot.fence, VK_TRUE, kFenceNs);
    }
    multiplier_ = settings.multiplier;
    next_slot_ = 0;
  }
  if (have_previous_ && now - last_real_ns_ > kBreakNs) ForgetPair();
  const uint64_t span = last_real_ns_ && now > last_real_ns_ ? now - last_real_ns_ : 0;
  last_real_ns_ = now;

  const uint64_t period = settings.refresh_hz > 0 && !probing_ ? uint64_t(1e9 / double(settings.refresh_hz)) : 0;
  Job job;
  job.span_ns = span;
  bool direct = false, idle = false;
  auto plan = PlanPair(settings, now, period, job, direct, idle);
  latency_ns_ = plan.latency_ns;
  if (have_previous_ && !probing_) {
    skipped_count_ += plan.skipped;
    if (!settings.deck_60) pair_skipped_ += plan.skipped;
  } else {
    plan.outputs[0] = plan.outputs[plan.count - 1];
    plan.count = 1;
  }

  // A free slot: everything it used is presented and off the GPU.
  const uint32_t slots = std::min(slot_count_, context_count_ / (multiplier_ - 1));
  // PlanPair observed pending_ under job_mutex_. Only this thread can add jobs.
  const bool poll = idle && (direct || job.ahead > 0) && settings.refresh_hz >= 59 && settings.refresh_hz <= 60;
  if (!poll) WaitPending(slots - 1);
  Slot& slot = slots_[next_slot_];
  // FenceLoop waits or records an error before PresentLoop retires the job.
  // No such guarantee exists for a copy that bypassed both workers.
  const bool confirmed = poll && slot.fence_owner == FenceOwner::kWorker && last_result_.load() >= 0;
  if (slot.fence_owner != FenceOwner::kNone && !confirmed) {
    const auto ready = device_.WaitForFences(dev, 1, &slot.fence, VK_TRUE, poll ? 0 : kFenceNs);
    if (poll && ready == VK_TIMEOUT) {
      // Preserve the fence, index and all GPU resources. Forward the game
      // image with its original waits and rebuild history on the next pair.
      {
        std::lock_guard<std::mutex> lock(pace_mutex_);
        deck_.Miss(now, DeckPacer::Pressure::kQueue);
        if (plan.count > 1) cadence_.window.Finish(DeckWindow::Outcome::kQueue, false);
      }
      if (job.ahead > 0) ++skipped_count_;
      ++busy_slots_;
#ifdef ZFGL_DUMP
      Log("deck: bypassed busy slot %llu", static_cast<unsigned long long>(now));
#endif
      return Passthrough(queue, info);
    }
    if (ready != VK_SUCCESS) {
      if (settings.deck_60 && plan.count > 1) {
        std::lock_guard lock(pace_mutex_);
        cadence_.window.Finish(DeckWindow::Outcome::kQueue, false);
      }
      Fail("the GPU did not finish in time");
      retired_ = true;
      return Passthrough(queue, info);
    }
  }

  job.queue = &queue;
  job.fence = slot.fence;
  job.issue_ns = now;
  job.period_ns = period;
  job.deck_60 = settings.deck_60;
  if (probing_) {
    std::lock_guard<std::mutex> lock(pace_mutex_);
    job.probe_delay_ns = 1 + probe_.NextDelayNs();
  }
  const auto* id = FindInChain<VkPresentIdKHR>(info.pNext, VK_STRUCTURE_TYPE_PRESENT_ID_KHR);
  if (id && id->pPresentIds) {
    job.has_id = true;
    job.id = id->pPresentIds[0];
  }
  const auto* id2 = FindInChain<VkPresentId2KHR>(info.pNext, VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR);
  if (id2 && id2->pPresentIds) {
    job.has_id2 = true;
    job.id2 = id2->pPresentIds[0];
  }
  const auto* fence = FindInChain<VkSwapchainPresentFenceInfoEXT>(info.pNext, VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT);
  if (fence && fence->pFences) job.present_fence = fence->pFences[0];
  job.has_mode = FindInChain<VkSwapchainPresentModeInfoEXT>(
                     info.pNext, VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODE_INFO_EXT) != nullptr;

  const Output real{info.pImageIndices[0], plan.outputs[plan.count - 1].present_ns, true};
  const bool predict = job.ahead > 0 && plan.count == 2;
  const auto enqueue = [&](const VkSubmitInfo& submit, VkFence fence) {
    std::lock_guard<std::mutex> lock(queue.mutex);
    if (predict && job.fills && fence) job.prediction_submit_ns = NowNs();
    return device_.QueueSubmit(queue.handle, 1, &submit, fence);
  };
  const auto failed = [&](VkResult result) {
    if (settings.deck_60 && plan.count > 1 && (job.fills || (predict && !job.prediction_start_ns))) {
      std::lock_guard lock(pace_mutex_);
      cadence_.window.Finish(DeckWindow::Outcome::kDriver, job.fills);
    }
    Fail("the submission failed (" + std::to_string(int(result)) + ")");
    retired_ = true;
    if (info.pResults) info.pResults[0] = result;
    return result;
  };

  slot.fence_owner = FenceOwner::kNone;
  RecordCopy(slot, targets_[real.image].image, overlay);
  if (predict || direct) {
    // No acquisition, descriptor updates or motion estimation on the real
    // frame's critical path. The GPU semaphore still protects the history copy.
    device_.EndCommandBuffer(slot.cmd);
    stages_.resize(info.waitSemaphoreCount, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkSubmitInfo copy{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    copy.waitSemaphoreCount = info.waitSemaphoreCount;
    copy.pWaitSemaphores = info.pWaitSemaphores;
    copy.pWaitDstStageMask = stages_.data();
    copy.commandBufferCount = copy.signalSemaphoreCount = 1;
    copy.pCommandBuffers = &slot.cmd;
    copy.pSignalSemaphores = &targets_[real.image].present_ready;
    // A direct real-only handoff has no second submit. Fence the copy
    // itself so the slot cannot be reset while the GPU still uses it.
    const VkResult copied = enqueue(copy, direct ? slot.fence : VK_NULL_HANDLE);
    if (copied != VK_SUCCESS) return failed(copied);
#ifdef ZFGL_DUMP
    if (overlay) DumpPresented(queue, targets_[real.image].image);
#endif
    job.outputs[0] = real;
    job.count = 1;
    const uint64_t sent = PresentJob(job);
    const VkResult shown = VkResult(last_result_.load());
    if (direct) {
      slot.fence_owner = FenceOwner::kGame;
      next_slot_ = (next_slot_ + 1) % slots;
      have_previous_ = true;
      if (info.pResults) info.pResults[0] = shown;
      return shown;
    }
    if (shown < 0) {
      if (job.deck_60) {
        std::lock_guard lock(pace_mutex_);
        cadence_.window.Finish(DeckWindow::Outcome::kDriver, false);
      }
      // Destruction drains the copy. Do not acquire on a retired swapchain.
      if (info.pResults) info.pResults[0] = shown;
      return shown;
    }
    job.count = 0;
    job.has_id = job.has_id2 = false;
    job.present_fence = VK_NULL_HANDLE;
    plan.outputs[0].present_ns = DeckPacer::PredictionDeadline(now, sent, plan.outputs[0].present_ns);
  }

  std::array<float, kMaxGenerated> phases{};
  for (uint32_t i = 0; i + 1 < plan.count; ++i) {
    uint32_t image = 0;
    // Once acquired the image has to be presented. Abandon a stale prediction
    // before acquiring so a blocked driver cannot cost the next real a tick.
    if (predict) {
      job.prediction_start_ns = NowNs();
      std::unique_lock<std::mutex> lock(pace_mutex_, std::try_to_lock);
      if (lock.owns_lock()) {
        const uint64_t due = plan.outputs[i].present_ns;
        job.risk = budget_.Forecast(job.prediction_start_ns, due);
        if (settings.refresh_hz >= 59 && settings.refresh_hz <= 60 && due > job.prediction_start_ns) {
          const bool fixed40 = settings.deck_real_cap == 40;
          job.search.requested = quality_.Choose(job.short_search, job.stable, reduced_flow_,
                                                 job.span_ns, due - job.prediction_start_ns, job.prediction_start_ns,
                                                 fixed40);
#ifndef ZFGL_DECK12_PACING
          const bool pressure = quality_.PressureLikely(job.prediction_start_ns);
          job.search.allow_spaced = job.stable && (pressure || (fixed40 && job.search.requested == 3)) &&
                                    job.span_ns >= 16800000 &&
                                    job.span_ns <= 30500000 && !reduced_flow_;
#endif
        }
      }
    }
    const bool late = predict && NowNs() >= plan.outputs[i].present_ns;
    const VkResult result = late ? VK_NOT_READY : TryAcquire(slot.acquired[job.count], &image, !settings.deck_60);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
#ifdef ZFGL_DUMP
      if (predict) TraceCancelledPrediction(now, late);
#endif
      if (result < 0) NoteResult(result);
      skipped_count_ += plan.count - 1 - i;
      if (settings.deck_60) {
        std::lock_guard<std::mutex> lock(pace_mutex_);
        deck_.Miss(now, late ? DeckPacer::Pressure::kDisplay : DeckPacer::Pressure::kImage);
        cadence_.window.Finish(late || result < 0 ? DeckWindow::Outcome::kDriver :
                               DeckWindow::Outcome::kImage, !late);
        latency_ns_ = 0;
      }
      break;
    }
    // At the ends of the pair the planned phase can touch a real frame, which the engine does not take.
    phases[job.count] = std::clamp(plan.outputs[i].phase, 0.02f, 0.98f);
    job.outputs[job.count++] = {image, plan.outputs[i].present_ns, false};
  }
  const uint32_t generated = job.count;
  job.outputs[job.count++] = real;
  if (settings.deck_60 && plan.count > 1 && !generated) job.outputs[job.count - 1].show_ns = 0;
  job.fills = generated != 0;
  job.reduced_flow = reduced_flow_;
  if (job.fills) job.timestamps = slot.timestamps;
  job.profile_stages = predict && job.timestamps && (stage_counter_++ % 8 == 0);

  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  std::array<VkSemaphore, kMaxGenerated + 1> signals{};
  if (!predict || generated) {
    RecordOutputs(slot, job, phases, overlay);
    if (predict) --job.count;  // real was already handed to the driver
    const uint32_t game_waits = predict ? 0u : info.waitSemaphoreCount;
    waits_.resize(size_t(game_waits) + generated);
    if (game_waits) std::copy_n(info.pWaitSemaphores, game_waits, waits_.begin());
    std::copy_n(slot.acquired.begin(), generated, waits_.begin() + game_waits);
    stages_.resize(waits_.size(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    for (uint32_t i = 0; i < job.count; ++i) signals[i] = targets_[job.outputs[i].image].present_ready;
    submit.waitSemaphoreCount = uint32_t(waits_.size());
    submit.pWaitSemaphores = waits_.data();
    submit.pWaitDstStageMask = stages_.data();
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = predict ? &slot.prediction : &slot.cmd;
    submit.signalSemaphoreCount = job.count;
    submit.pSignalSemaphores = signals.data();
  } else {
    // The copy is in flight but needs no further work. An empty submit with
    // a fence retires it in queue order without ever presenting the real twice.
    job.count = 0;
  }
  const VkResult result = enqueue(submit, slot.fence);
  if (result != VK_SUCCESS) return failed(result);
  slot.fence_owner = job.count && !job.ordered_real ? FenceOwner::kWorker : FenceOwner::kGame;
  next_slot_ = (next_slot_ + 1) % slots;
  have_previous_ = true;
#ifdef ZFGL_DUMP
  if (overlay && !predict) DumpPresented(queue, targets_[real.image].image);
#endif
  if (job.count) {
    {
      std::lock_guard<std::mutex> lock(job_mutex_);
      submitted_.push_back(job);
      ++pending_;
      pending_fills_ += job.fills;
    }
    job_submitted_.notify_one();
  }

  // What the driver said about the presents since the last one, as if it said it now.
  const VkResult last = VkResult(last_result_.load());
  if (info.pResults) info.pResults[0] = last;
  return last;
}

// Leave the command buffer open. Interpolation appends to it, prediction
// submits the copy immediately and records its own commands after present.
void Swapchain::RecordCopy(Slot& slot, VkImage game_image, bool overlay) {
  const VkDevice dev = device_.handle;
  VkCommandBuffer cmd = slot.cmd;
  const uint64_t sequence = ++frame_;
  const uint32_t history_count = slot_count_ + 1;
  const OwnedImage& current = history_[sequence % history_count];

  constexpr VkPipelineStageFlags kAll = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, kTransfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
  const auto barriers = [&](VkPipelineStageFlags src, VkPipelineStageFlags dst,
                            std::initializer_list<VkImageMemoryBarrier> list) {
    device_.CmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, uint32_t(list.size()), list.begin());
  };
  VkImageCopy copy{};
  copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.extent = {extent_.width, extent_.height, 1};

  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  device_.ResetFences(dev, 1, &slot.fence);
  // Slot reuse is fenced. This pool has RESET_COMMAND_BUFFER_BIT, so
  // beginning the copy or prediction also resets the previous recording.
  device_.BeginCommandBuffer(cmd, &begin);

  barriers(kAll, kTransfer,
           {Barrier(game_image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
            Barrier(current.image, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)});
  device_.CmdCopyImage(cmd, game_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, current.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
  // The overlay goes on what is shown and never into the ring: the engine would take it for a part of the game.
  VkAccessFlags game_access = VK_ACCESS_TRANSFER_READ_BIT;
  VkImageLayout game_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  if (overlay) {
    barriers(kTransfer, kTransfer,
             {Barrier(game_image, game_access, VK_ACCESS_TRANSFER_WRITE_BIT, game_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)});
    game_access = VK_ACCESS_TRANSFER_WRITE_BIT;
    game_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    overlay_->Record(cmd, game_image, game_layout);
  }
  barriers(kTransfer, kAll,
           {Barrier(game_image, game_access, 0, game_layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR),
            Barrier(current.image, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)});
}

void Swapchain::RecordOutputs(Slot& slot, Job& job, const std::array<float, kMaxGenerated>& phases, bool overlay) {
  const uint64_t sequence = frame_;
  const uint32_t history_count = slot_count_ + 1;
  const OwnedImage& current = history_[sequence % history_count];
  const OwnedImage& previous = history_[(sequence - 1) % history_count];
  const VkCommandBuffer cmd = job.ahead > 0 ? slot.prediction : slot.cmd;
  if (job.ahead > 0) {
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    device_.BeginCommandBuffer(cmd, &begin);
  }
  constexpr VkPipelineStageFlags kAll = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, kTransfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
  const auto barriers = [&](VkPipelineStageFlags src, VkPipelineStageFlags dst,
                            std::initializer_list<VkImageMemoryBarrier> list) {
    device_.CmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, uint32_t(list.size()), list.begin());
  };
  VkImageCopy copy{};
  copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.extent = {extent_.width, extent_.height, 1};

  const auto describe = [&](const VkImage image, const VkImageView view, VkImageLayout layout, VkImageUsageFlags usage) {
    zerofg::Image out;
    out.image = image;
    out.view = view;
    out.layout = layout;
    out.format = engine_format_;
    out.width = extent_.width;
    out.height = extent_.height;
    out.usage = usage;
    return out;
  };
  constexpr VkImageLayout kRead = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kGeneral = VK_IMAGE_LAYOUT_GENERAL;
  zerofg::Image a = describe(previous.image, previous.view, kRead, VK_IMAGE_USAGE_SAMPLED_BIT);
  zerofg::Image b = describe(current.image, current.view, kRead, VK_IMAGE_USAGE_SAMPLED_BIT);
  a.sequence = sequence - 1;
  b.sequence = sequence;

  // The engine's own buffers and images pass from one frame's commands to the next one's.
  VkMemoryBarrier all{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT,
                      VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
  for (uint32_t i = 0; i + 1 < job.count; ++i) {
    device_.CmdPipelineBarrier(cmd, kAll, kAll, 0, 1, &all, 0, nullptr, 0, nullptr);
    // First timestamp after the game's semaphore and copy barrier. A pool
    // belongs to one slot and cannot be reused until its job retires.
    if (job.timestamps) {
      device_.CmdResetQueryPool(cmd, job.timestamps, 0, job.profile_stages ? 4 : 2);
      device_.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, job.timestamps, 0);
    }
    TargetImage& target = targets_[job.outputs[i].image];
    barriers(kAll, kAll, {Barrier(target.image, 0, VK_ACCESS_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, kGeneral)});
    const auto render = [&](const zerofg::Image& out) {
#ifdef ZFGL_DUMP
      if (job.ahead > 0 && std::getenv("ZEROFG_TEST_REPEAT")) return zerofg::Status::kUnsupported;
#endif
      if (job.ahead > 0)
        return engine_->Predict(cmd, next_context_, a, b, job.ahead, out, job.search,
                                job.profile_stages ? job.timestamps : VK_NULL_HANDLE, device_.CmdWriteTimestamp);
      return engine_->Interpolate(cmd, next_context_, a, b, phases[i], out);
    };
    zerofg::Status status;
    if (job.ahead > 0 && target.output_view && engine_->DirectPrediction()) {
      status = render(describe(target.image, target.output_view, kGeneral, VK_IMAGE_USAGE_STORAGE_BIT));
      job.outputs[i].direct_rgba = status == zerofg::Status::kSuccess;
    } else if (copy_output_) {
      barriers(kAll, kAll, {Barrier(staging_.image, 0, VK_ACCESS_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, kGeneral)});
      const VkImageUsageFlags usage = engine_format_ != unorm_format_ ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT;
      status = render(describe(staging_.image, staging_.view, kGeneral, usage));
    } else {
      // The engine blits into an image without storage usage: it asks for a view and does not use it.
      status = render(describe(target.image, current.view, kGeneral, VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    }
    next_context_ = (next_context_ + 1) % context_count_;
    const bool ok = status == zerofg::Status::kSuccess;
    job.outputs[i].repeated = !ok;
    if (!ok) {
      job.profile_stages = false;
      ++skipped_count_;
    }
    if (copy_output_ || !ok) {
      // The image is acquired and has to be shown: without a generated picture it repeats the real one.
      const VkImage source = ok ? staging_.image : current.image;
      const VkImageLayout layout = ok ? kGeneral : kRead;
      barriers(kAll, kTransfer,
               {Barrier(source, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, layout,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)});
      device_.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.image, kGeneral, 1, &copy);
      barriers(kTransfer, kAll,
               {Barrier(source, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        layout)});
    }
    if (overlay) {
      barriers(kAll, kTransfer,
               {Barrier(target.image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, kGeneral, kGeneral)});
      overlay_->Record(cmd, target.image, kGeneral);
    }
#ifdef ZFGL_DUMP
    if (i == 0 && recorded_files_ < kMaxFiles) {
      ++recorded_files_;
      const uint32_t index = uint32_t(&slot - slots_.data());
      if (job.ahead && std::getenv("ZEROFG_DUMP_PAIR")) {
        // The last captured prediction can be a second old after a pause.
        // Capture both members of this pair, even for the first frame back.
        barriers(kAll, kTransfer, {
            Barrier(current.image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, kRead, kGeneral),
            Barrier(previous.image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, kRead, kGeneral)});
        RecordDump(cmd, kSlots + 1 + index, current.image);
        RecordDump(cmd, 2 * kSlots + 1 + index, previous.image);
        barriers(kTransfer, kAll, {
            Barrier(current.image, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT, kGeneral, kRead),
            Barrier(previous.image, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT, kGeneral, kRead)});
      }
      RecordDump(cmd, index, target.image);
      job.dump_slot = index + 1;
    }
#endif
    barriers(kAll, kAll, {Barrier(target.image, VK_ACCESS_MEMORY_WRITE_BIT, 0, kGeneral, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)});
    if (job.timestamps) device_.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, job.timestamps, 1);
  }
  device_.EndCommandBuffer(cmd);
}

void Swapchain::LogPlay(const Settings& settings, const StatusInfo& status, double seconds, uint32_t real, uint32_t shown) {
  Play& p = play_;
  // The limit's decimals follow the refresh: that is still the same mode.
  if ((!settings.deck_60 && p.multiplier != settings.multiplier) ||
      std::abs(p.cap - settings.fps_cap) > 0.01 * settings.fps_cap) {
    p = {settings.multiplier, settings.fps_cap};
  }
  p.seconds += seconds;
  p.gpu_ms += double(status.gpu_ms);
  p.gpu_most_ms = std::max(p.gpu_most_ms, double(status.gpu_ms));
  p.latency_ms += double(status.latency_ms);
  p.max_submit_p95_ms = std::max(p.max_submit_p95_ms, double(status.submit_p95_ms));
  p.max_return_p95_ms = std::max(p.max_return_p95_ms, double(status.return_p95_ms));
  p.max_hold_p95_ms = std::max(p.max_hold_p95_ms, double(status.hold_p95_ms));
  p.max_display_p95_ms = std::max(p.max_display_p95_ms, double(status.display_p95_ms));
  p.max_generation_p95_ms = std::max(p.max_generation_p95_ms, double(status.generation_p95_ms));
  p.max_completion_p95_ms = std::max(p.max_completion_p95_ms, double(status.completion_p95_ms));
  p.real += real;
  p.shown += shown;
  p.skipped += status.skipped;
  p.fill_reports += !strcmp(status.deck_mode, "fill");
  p.predict_reports += !strcmp(status.deck_mode, "predict");
  p.busy_reports += !strcmp(status.deck_mode, "busy");
  p.slow_reports += !strcmp(status.deck_mode, "slow");
  if (++p.reports < kReportsPerLogLine) return;
  if (settings.deck_60) {
    Log("deck: target %.2f, %.1f -> %.1f fps, %u skipped, %u reports (%u fill, %u predict, %u busy, %u slow), "
        "max 1s p95: submit %.3f ms, driver return %.3f ms, post-fence %.3f ms, present wait %.3f ms, "
        "generation %.3f ms, completion %.3f ms (0 unavailable)",
        double(status.target_fps), p.real / p.seconds, p.shown / p.seconds, p.skipped, p.reports, p.fill_reports,
        p.predict_reports, p.busy_reports, p.slow_reports, p.max_submit_p95_ms, p.max_return_p95_ms, p.max_hold_p95_ms,
        p.max_display_p95_ms, p.max_generation_p95_ms, p.max_completion_p95_ms);
    p = {};
    return;
  }
  uint32_t on_time, late;
  {
    std::lock_guard<std::mutex> lock(pace_mutex_);
    on_time = std::exchange(on_time_, 0);
    late = std::exchange(late_, 0);
  }
  Log("play: x%u, limit %.4g: %.1f -> %.1f fps, GPU %.1f ms (most %.1f), delay %.1f ms, %u skipped, display: %u on time, %u late",
      settings.multiplier, settings.fps_cap, p.real / p.seconds, p.shown / p.seconds, p.gpu_ms / p.reports, p.gpu_most_ms,
      p.latency_ms / p.reports, p.skipped, on_time, late);
  p = {};
}

void Swapchain::ClearDeckSamples() {
  samples_ = {};
  direct_reals_ = predicted_frames_ = 0;
  submit_delays_ = return_delays_ = hold_delays_ = display_delays_ = {};
  generation_delays_ = completion_delays_ = layer_delays_ = {};
  busy_slots_ = 0;
}

void Swapchain::ReportStatus(const Settings& settings, uint64_t now, const char* state) {
  const bool active = !strcmp(state, "active");
  const uint32_t shown = shown_count_.exchange(0);
  const uint32_t real = real_count_, skipped = skipped_count_;
  real_count_ = skipped_count_ = 0;
  const uint64_t since = stats_since_ns_;
  stats_since_ns_ = now;
  if (!since || now - since > 10 * kStatusNs || yielded_) {
    gameplay_sample_ns_ = 0;
    play_ = {};
    if (deck_enabled_) {
      std::lock_guard<std::mutex> lock(pace_mutex_);
      ClearDeckSamples();
      cadence_.Take();
    }
    return;
  }
  const float seconds = float(double(now - since) * 1e-9);
  StatusInfo status;
  status.real_cap = settings.deck_60 ? settings.deck_real_cap : 0;
  status.state = state;
  if (!strcmp(state, "unsupported")) status.reason = reason_;
  status.width = extent_.width;
  status.height = extent_.height;
  status.multiplier = settings.multiplier;
  status.real_fps = float(real) / seconds;
  status.shown_fps = float(shown) / seconds;
  status.refresh_hz = settings.refresh_hz;
  status.fps_cap = float(settings.fps_cap);
  status.automatic = settings.automatic;
  status.backend = backend_;
  status.skipped = skipped;
  if (active || deck_enabled_) {
    std::lock_guard<std::mutex> lock(pace_mutex_);
    status.measured = !deck_enabled_ && !settings.refresh_forced && measured_hz_ > 0;
    if (active) {
      status.latency_ms = float(double(latency_ns_) * 1e-6);
      status.gpu_ms = float(double(readiness_.CompletionNs()) * 1e-6);
    }
    if (deck_enabled_) {
      status.target_fps = float(DeckPacer::Target(settings.refresh_hz));
      switch (deck_.mode()) {
        case DeckPacer::Mode::kNative: status.deck_mode = "native"; break;
        case DeckPacer::Mode::kFill:
          status.deck_mode = builder_.joinable() ? "warming" : deck_.predicting() ? "predict" : "fill";
          break;
        case DeckPacer::Mode::kSlow: status.deck_mode = "slow"; break;
        case DeckPacer::Mode::kBusy: status.deck_mode = "busy"; break;
      }
      status.submit_p95_ms = submit_delays_.TakeP95Ms();
      status.direct_reals = std::exchange(direct_reals_, 0);
      status.predicted_frames = std::exchange(predicted_frames_, 0);
      status.phase_locked = deck_.phase_locked();
      status.layer_p95_ms = layer_delays_.TakeP95Ms();
      status.busy_slots = std::exchange(busy_slots_, 0);
      status.return_p95_ms = return_delays_.TakeP95Ms();
      status.hold_p95_ms = hold_delays_.TakeP95Ms();
      status.display_p95_ms = display_delays_.TakeP95Ms();
      status.deck_pressure = deck_.reason();
      status.reduced_flow = reduced_flow_;
      status.generation_p95_ms = generation_delays_.TakeP95Ms();
      status.completion_p95_ms = completion_delays_.TakeP95Ms();
      status.acquire_poll_p95_ms = samples_.acquire_poll.TakeP95Ms();
      status.acquire_finite_p95_ms = samples_.acquire_finite.TakeP95Ms();
      status.acquire_infinite_p95_ms = samples_.acquire_infinite.TakeP95Ms();
      status.queue_lock_p95_ms = samples_.queue_lock.TakeP95Ms();
      status.synthetic_driver_p95_ms = samples_.synthetic_driver.TakeP95Ms();
      status.synthetic_late_p95_ms = samples_.synthetic_late.TakeP95Ms();
      status.pyramid_p95_ms = samples_.pyramid.TakeP95Ms();
      status.search_p95_ms = samples_.search.TakeP95Ms();
      status.compose_p95_ms = samples_.compose.TakeP95Ms();
      status.poll_samples = std::exchange(samples_.poll_samples, 0);
      status.finite_samples = std::exchange(samples_.finite_samples, 0);
      status.infinite_samples = std::exchange(samples_.infinite_samples, 0);
      status.queue_samples = std::exchange(samples_.queue_samples, 0);
      status.synthetic_samples = std::exchange(samples_.synthetic_samples, 0);
      status.stage_samples = std::exchange(samples_.stage_samples, 0);
      status.feedback_samples = std::exchange(samples_.feedback_samples, 0);
      status.recovery_probes = std::exchange(samples_.recovery_probes, 0);
      status.recovery_hits = std::exchange(samples_.recovery_hits, 0);
      status.budget_samples = std::exchange(samples_.budget_samples, 0);
      status.budget_risks = std::exchange(samples_.budget_risks, 0);
      status.budget_late = std::exchange(samples_.budget_late, 0);
      status.budget_hits = std::exchange(samples_.budget_hits, 0);
      status.repeated = std::exchange(samples_.repeated, 0);
      status.rgba = std::exchange(samples_.rgba, 0);
      status.medium = std::exchange(samples_.medium, 0);
      status.short_levels = std::exchange(samples_.short_levels, 0);
      status.timed = std::exchange(samples_.timed, 0);
      status.queue_end = samples_.queue_end.TakeP95Ms();
      status.repeat_driver = samples_.repeat_driver.TakeP95Ms();
      status.repeat_gpu = samples_.repeat_gpu.TakeP95Ms();
      status.menu = menu_;
      status.cadence = cadence_.Take();
      if (menu_ && gameplay_sample_ns_) {
        status.before_menu_real = gameplay_real_;
        status.before_menu_shown = gameplay_shown_;
      } else if (!menu_ && !status.cadence.menu_ms && status.cadence.game_ms >= 900 &&
                 status.cadence.game_ms <= 1100 && (active || !strcmp(state, "native"))) {
        gameplay_sample_ns_ = now;
        gameplay_real_ = status.real_fps;
        gameplay_shown_ = status.shown_fps;
      }
      status.late_pairs = std::exchange(samples_.next.late.pairs, 0);
      status.late_waits = std::exchange(samples_.next.late.waits, 0);
      status.late_submit = samples_.next.late.submit.TakeP95Ms();
      status.ontime_pairs = std::exchange(samples_.next.ontime.pairs, 0);
      status.ontime_waits = std::exchange(samples_.next.ontime.waits, 0);
      status.ontime_submit = samples_.next.ontime.submit.TakeP95Ms();
    }
  }
  if (*status.deck_pressure && status.deck_pressure != last_pressure_) {
    Log("deck: paused (%s), %.1f real fps, generation p95 %.2f ms (0 unavailable), completion p95 %.2f ms",
        status.deck_pressure, double(status.real_fps), double(status.generation_p95_ms), double(status.completion_p95_ms));
  }
  last_pressure_ = status.deck_pressure;
  WriteStatus(status);
  if (settings.overlay) overlay_->SetText(OverlayText(status, settings.overlay, settings.watts));
  if (active || (deck_enabled_ && !strcmp(state, "native"))) LogPlay(settings, status, double(seconds), real, shown);
  else play_ = {};
}

// ---- the threads ----------------------------------------------------------------------------------------------------

void Swapchain::StartThreads() {
  if (presenter_.joinable()) return;
  stop_ = stop_observer_ = false;
  fence_waiter_ = std::thread(&Swapchain::FenceLoop, this);
  presenter_ = std::thread(&Swapchain::PresentLoop, this);
  if (feedback_ != Feedback::kNone &&
      (feedback_ == Feedback::kGame2 ? device_.WaitForPresent2KHR != nullptr : device_.WaitForPresentKHR != nullptr)) {
    observer_ = std::thread(&Swapchain::ObserveLoop, this);
  }
}

void Swapchain::StopThreads() {
  if (presenter_.joinable()) {
    Flush();
    {
      std::lock_guard<std::mutex> lock(job_mutex_);
      stop_ = true;
    }
    job_submitted_.notify_all();
    job_ready_.notify_all();
    fence_waiter_.join();
    presenter_.join();
  }
  if (observer_.joinable()) {
    {
      std::lock_guard<std::mutex> lock(shown_mutex_);
      stop_observer_ = true;
      shown_.clear();
    }
    shown_ready_.notify_all();
    observer_.join();
  }
}

void Swapchain::WaitPending(uint32_t pending) {
  std::unique_lock<std::mutex> lock(job_mutex_);
  job_done_.wait(lock, [&] { return pending_ <= pending; });
}

void Swapchain::NoteResult(VkResult result) {
  if (result == VK_SUCCESS) return;  // a suboptimal swapchain stays so, and an error is final
  int seen = last_result_.load();
  while (seen >= 0 && seen != int(result) && !last_result_.compare_exchange_weak(seen, int(result))) {
  }
  if (result < 0 && seen >= 0) Log("the display returned %d", int(result));
}

void Swapchain::FenceLoop() {
  pthread_setname_np(pthread_self(), "zerofg-fence");
  const auto wait = [&](VkFence fence) {
    VkResult result;
    do {
      result = device_.WaitForFences(device_.handle, 1, &fence, VK_TRUE, kFenceNs);
    } while (result == VK_TIMEOUT);
    return result;
  };
  const auto release = [&](const Job& ready) {
    {
      std::lock_guard<std::mutex> lock(job_mutex_);
      ready_.push_back(ready);
    }
    job_ready_.notify_one();
  };
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(job_mutex_);
      job_submitted_.wait(lock, [this] { return stop_ || !submitted_.empty(); });
      if (submitted_.empty()) return;
      job = submitted_.front();
      submitted_.pop_front();
    }
    if (job.ordered_real) {
      // The previous job has reached ready_ or retired. PresentLoop is FIFO.
      // As for a direct real, the copy submission already waits on the game
      // and signals this image's present_ready. The game owns the slot fence.
      release(job);
      continue;
    }
    // Before the present, and with no lock held: a present that waited for the GPU with the queue locked could deadlock with a
    // game whose next submission is what the GPU is waiting for.
    // A cold shader compile can last longer than a timeout. Never read back or
    // present an unfinished job. Retire failed jobs in order so slot reuse stays safe.
    const VkResult result = wait(job.fence);
    if (result != VK_SUCCESS) {
      NoteResult(result);
      if (job.deck_60 && job.fills) {
        std::lock_guard lock(pace_mutex_);
        cadence_.window.Finish(DeckWindow::Outcome::kQueue, true);
      }
      job.count = 0;
    } else {
      job.done_ns = NowNs();
      uint64_t gpu_ns = 0, pyramid = 0, search = 0, compose = 0;
      if (job.timestamps) {
        uint64_t times[4]{};
        const uint32_t count = job.profile_stages ? 4u : 2u;
        if (device_.GetQueryPoolResults(device_.handle, job.timestamps, 0, count, sizeof(times), times,
                                        sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
          auto elapsed = [&](unsigned a, unsigned b) {
            uint64_t ns = DeckPacer::WorkNs(times[a], times[b], job.queue->timestamp_bits, device_.timestamp_ns);
#ifdef ZFGL_DUMP
            ns /= TestClockScale();
#endif
            return ns;
          };
          gpu_ns = elapsed(0, 1);
          if (job.profile_stages) {
            pyramid = elapsed(0, 2);
            search = elapsed(2, 3);
            compose = elapsed(3, 1);
          }
        }
      }
      std::lock_guard<std::mutex> lock(pace_mutex_);
      const bool repeated = job.deck_60 && job.fills && job.outputs[0].repeated;
      if (repeated && gpu_ns) samples_.repeat_gpu.Add(gpu_ns);
      if (!repeated) readiness_.ObserveCompleted(job.issue_ns, std::min(job.done_ns, job.issue_ns + kSlowestNs));
      if (job.deck_60 && job.fills && !repeated) {
        if (gpu_ns) generation_delays_.Add(gpu_ns);
        if (pyramid && search && compose && pyramid + search + compose <= gpu_ns + 3) {
          samples_.pyramid.Add(pyramid);
          samples_.search.Add(search);
          samples_.compose.Add(compose);
          ++samples_.stage_samples;
        }
        if (job.prediction_start_ns) {
          if (job.prediction_submit_ns >= job.prediction_start_ns && job.done_ns >= job.prediction_submit_ns &&
              job.done_ns - job.prediction_start_ns <= 1000000000) {
            auto& detail = cadence_.window.detail;
            ++detail.predictions;
            detail.prepare_us += uint32_t((job.prediction_submit_ns - job.prediction_start_ns) / 1000);
            detail.completion_us += uint32_t((job.done_ns - job.prediction_submit_ns) / 1000);
          }
          budget_.Completed(job.prediction_start_ns, job.done_ns);
          sequence_.Done(job.issue_ns, job.done_ns > job.outputs[0].show_ns);
          const bool continuous = job.search.continuous;
          cadence_.Work(gpu_ns, job.reduced_flow, continuous);
          quality_.Sample(gpu_ns, job.done_ns - job.issue_ns, job.reduced_flow, job.done_ns,
                          job.done_ns - job.prediction_start_ns);
          if (job.risk != DeckBudget::Risk::kUnknown) {
            const bool risk = job.risk == DeckBudget::Risk::kLate;
            const bool late = job.done_ns > job.outputs[0].show_ns;
            ++samples_.budget_samples;
            samples_.budget_risks += risk;
            samples_.budget_late += late;
            samples_.budget_hits += risk && late;
          }
        }
        completion_delays_.Add(job.done_ns - job.issue_ns);
        deck_.Complete(job.issue_ns, job.done_ns, gpu_ns, job.reduced_flow);
      }
    }
    // For an overdue prediction, avoid waking a second worker. The fence
    // succeeded and the real has already been presented. Being the only
    // pending job rules out any older ready or presenting work. New jobs
    // must pass through this thread, so cannot overtake this one.
    if (job.fixed_prediction && job.count == 1 && !job.outputs[0].real &&
        job.done_ns >= job.outputs[0].show_ns && !job.probe_delay_ns) {
      bool alone;
      {
        std::lock_guard lock(job_mutex_);
        alone = pending_ == 1;
      }
      if (alone) {
        {
          std::lock_guard lock(pace_mutex_);
          ++cadence_.window.detail.inline_late;
        }
        PresentAndRetire(job);
        continue;
      }
    }
    release(job);
  }
}

void Swapchain::PresentLoop() {
  pthread_setname_np(pthread_self(), "zerofg-present");
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(job_mutex_);
      job_ready_.wait(lock, [this] { return stop_ || !ready_.empty(); });
      if (ready_.empty()) return;
      job = ready_.front();
      ready_.pop_front();
    }
    PresentAndRetire(job);
  }
}

void Swapchain::PresentAndRetire(const Job& job) {
  if (job.count) PresentJob(job);
  {
    std::lock_guard<std::mutex> lock(job_mutex_);
    if (!job.count && (job.has_id || job.has_id2)) game_id_failed_ = job.has_id2 ? job.id2 : job.id;
    --pending_;
    pending_fills_ -= job.fills;
  }
  job_done_.notify_all();
}

uint64_t Swapchain::PresentJob(const Job& job) {
  uint64_t real_sent = 0;
#ifdef ZFGL_DUMP
  if (job.dump_slot) WriteDump(job.dump_slot - 1, job.ahead > 0);
#endif
  for (uint32_t i = 0; i < job.count; ++i) {
    const Output& output = job.outputs[i];
    if (job.deck_60) {
      if (output.show_ns > NowNs()) SleepUntilNs(output.show_ns);
    } else if (output.show_ns && job.period_ns) {
      // Just after the vsync before the planned one: the compositor picks it up for the planned one.
      SleepUntilNs(output.show_ns - job.period_ns + job.period_ns / 8);
    }
    if (job.probe_delay_ns) SleepUntilNs(job.done_ns + job.probe_delay_ns);
    const void* chain = nullptr;
    uint64_t id = output.real && job.has_id ? job.id : 0;
    DeckTiming::Request timing;
    if (job.deck_60 && !job.has_id && !job.has_id2) timing_.Attach(timing, chain, layer_present_id_);
    if (timing.id) id = timing.id;
    else if (feedback_ == Feedback::kLayer) id = ++layer_present_id_;
    VkPresentIdKHR present_id{VK_STRUCTURE_TYPE_PRESENT_ID_KHR, nullptr, 1, &id};
    if (id && !timing.id) chain = &present_id;
    VkPresentId2KHR present_id2{VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR, chain, 1, &job.id2};
    if (output.real && job.has_id2) chain = &present_id2;
    VkSwapchainPresentFenceInfoEXT present_fence{VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT, chain, 1,
                                                 &job.present_fence};
    if (output.real && job.present_fence) chain = &present_fence;
    const VkPresentModeKHR fifo = VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainPresentModeInfoEXT present_mode{VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODE_INFO_EXT, chain, 1, &fifo};
    if (job.has_mode) chain = &present_mode;

    VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, chain};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &targets_[output.image].present_ready;
    info.swapchainCount = 1;
    info.pSwapchains = &handle_;
    info.pImageIndices = &output.image;
    const uint64_t queued = job.deck_60 ? NowNs() : 0;
    uint64_t started, ended, queue_end = 0;
    VkResult result;
    {
      std::unique_lock swap_lock(swapchain_mutex_, std::defer_lock);
      std::unique_lock queue_lock(job.queue->mutex, std::defer_lock);
      std::lock(swap_lock, queue_lock);
      started = NowNs();
      result = device_.QueuePresentKHR(job.queue->handle, &info);
      ended = NowNs();
      queue_lock.unlock();
      // vkGetPastPresentationTimingEXT also requires exclusive host
      // access to the swapchain. It never needs to keep the queue locked.
      if (job.deck_60 && timing_.Active()) {
        std::unique_lock observer(timing_query_, std::try_to_lock);
        queue_end = timing_.Collect(timing, result, started, ended, observer.owns_lock());
      }
    }
    if (output.real) real_sent = started;
    NoteResult(result);
    if (output.real && (job.has_id || job.has_id2)) {
      std::lock_guard<std::mutex> lock(job_mutex_);
      (result < 0 ? game_id_failed_ : game_id_done_) = job.has_id2 ? job.id2 : job.id;
    }
#ifdef ZFGL_DUMP
    WriteTrace(job, output, started, ended, result);
#endif
    if (result < 0) {
      if (job.deck_60 && !output.real) {
        std::lock_guard lock(pace_mutex_);
        cadence_.window.Finish(DeckWindow::Outcome::kDriver, true);
      }
      continue;
    }
    ++shown_count_;
    ++presented_;
    if (job.deck_60) {
      std::lock_guard<std::mutex> lock(pace_mutex_);
      deck_.Submitted(started);
      if (!output.real) cadence_.window.Finish(output.repeated ? DeckWindow::Outcome::kRepeat :
                                               DeckWindow::Outcome::kSent, true);
      if (!output.repeated) cadence_.Sent(started, !output.real);
      samples_.queue_lock.Add(started - queued);
      ++samples_.queue_samples;
      if (queue_end) { samples_.queue_end.Add(queue_end); ++samples_.timed; }
      if (output.repeated) {
        ++samples_.repeated;
        samples_.repeat_driver.Add(ended - started);
      } else if (!output.real) {
        samples_.synthetic_driver.Add(ended - started);
        samples_.synthetic_late.Add(output.show_ns && started > output.show_ns ? started - output.show_ns : 0);
        ++samples_.synthetic_samples;
      }
      if (output.real) {
        if (!job.done_ns) ++direct_reals_;
        submit_delays_.Add(started - job.issue_ns);
        return_delays_.Add(ended - job.issue_ns);
        // Include the zero holds too. Comparing p95s from different
        // populations overstates holding on fractional real-first runs.
        hold_delays_.Add(job.done_ns ? started - job.done_ns : 0);
        deck_.Returned(job.issue_ns, ended, job.ordered_real);
        sequence_.Sent(job.issue_ns, started, samples_.next);
      } else if (job.ahead > 0 && !output.repeated) {
        samples_.rgba += output.direct_rgba;
        samples_.medium += job.search.requested == 3;
        samples_.short_levels += job.search.requested == 2;
        cadence_.window.two += job.search.recorded == 2;
        cadence_.window.three += job.search.recorded == 3;
        cadence_.window.four += job.search.recorded == 4;
        cadence_.window.cold += !job.search.continuous;
        ++predicted_frames_;
      }
    }
    if (feedback_ == Feedback::kGame2) id = output.real && job.has_id2 ? job.id2 : 0;
    if (feedback_ != Feedback::kNone && output.real && id && (output.show_ns || job.probe_delay_ns || job.deck_60)) {
      {
        std::lock_guard<std::mutex> lock(shown_mutex_);
        if (shown_.size() < 8) shown_.push_back({id, output.show_ns, job.deck_60 ? job.issue_ns : 0, started});
      }
      shown_ready_.notify_one();
    }
  }
  return real_sent;
}

VkResult Swapchain::WaitUntilShown(uint64_t id) {
  std::lock_guard observer(timing_query_);
  constexpr uint64_t kTimeoutNs = 100000000;
  if (feedback_ != Feedback::kGame2) return device_.WaitForPresentKHR(device_.handle, handle_, id, kTimeoutNs);
  const VkPresentWait2InfoKHR info{VK_STRUCTURE_TYPE_PRESENT_WAIT_2_INFO_KHR, nullptr, id, kTimeoutNs};
  return device_.WaitForPresent2KHR(device_.handle, handle_, &info);
}

// Learns from the display when real frames were really shown: the phase of its vsync, and whether a frame queued up.
void Swapchain::ObserveLoop() {
  pthread_setname_np(pthread_self(), "zerofg-vsync");
  for (;;) {
    Shown shown;
    {
      std::unique_lock<std::mutex> lock(shown_mutex_);
      shown_ready_.wait(lock, [this] { return stop_observer_ || !shown_.empty(); });
      if (stop_observer_) return;
      shown = shown_.front();
      shown_.pop_front();
    }
    if (WaitUntilShown(shown.id) != VK_SUCCESS) continue;
    const uint64_t actual = NowNs();
    if (shown.issue_ns) {
      // Phase correction only applies when the panel and output clocks match.
      std::lock_guard<std::mutex> lock(pace_mutex_);
      display_delays_.Add(actual - shown.issue_ns);
      ++samples_.feedback_samples;
      deck_.Presented(shown.submitted_ns, actual);
      continue;
    }
    if (!shown.planned_ns) {
      ObserveProbe(actual);
      continue;
    }
    ObserveTrim(actual);
    std::lock_guard<std::mutex> lock(pace_mutex_);
    const uint64_t period = pacer_.period_ns();
    if (!period || !vsync_ns_) continue;
    const double cycles = double(int64_t(actual - vsync_ns_)) / double(period);
    const double error = (cycles - std::round(cycles)) * double(period);
    vsync_ns_ = uint64_t(int64_t(actual) - int64_t(error) + int64_t(error / 8));

    if (std::abs(error) > double(period) / 4) {
      // The phase is still being found: what was planned on the old one says nothing about a queue.
      delay_count_ = late_run_ = 0;
      continue;
    }

    // The constant part of the delay is the compositor's. A run of frames a refresh above the least one seen is a queue.
    const int64_t delay = int64_t(actual) - int64_t(shown.planned_ns);
    delays_[delay_count_++ % delays_.size()] = delay;
    const size_t samples = std::min<size_t>(delay_count_, delays_.size());
    const int64_t least = *std::min_element(delays_.begin(), delays_.begin() + ptrdiff_t(samples));
    const bool late = delay - least > int64_t(period) * 3 / 4;
    ++(late ? late_ : on_time_);
    if (!recent_) {
      recent_since_ns_ = actual;
      recent_presented_ = presented_.load();
    }
    recent_late_ += late;
    if (++recent_ >= kRecent) {
      // Mostly late: perhaps the display runs slower than it did. Measuring costs a second without generated frames.
      const double took = double(presented_.load() - recent_presented_) * double(period) / double(actual - recent_since_ns_);
      if (recent_late_ > kRecent / 2 && took < kKeepsUp && actual > probed_ns_ + late_wait_ns_ && !probe_.active()) {
        next_probe_ns_ = actual;
        late_wait_ns_ *= 4;
      }
      recent_ = recent_late_ = 0;
    }
    late_run_ = late ? late_run_ + 1 : 0;
    if (late_run_ >= kLateRun) {
      late_run_ = 0;
      drain_ = true;
    }
  }
}

}  // namespace zfgl
