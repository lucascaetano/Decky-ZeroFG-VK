// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "auto_tuner.h"
#include "config.h"
#include "deck_pacer.h"
#include "device.h"
#include "deck_timing.h"
#include "overlay.h"
#include "refresh_probe.h"
#include "zerofg/inline_pacer.h"
#include "zerofg/zerofg.h"
#ifdef ZFGL_DUMP
#include "../tests/test_clock.h"
#endif

namespace zfgl {

// The UNORM format with the same texel layout, or VK_FORMAT_UNDEFINED when frame generation can't use the format.
VkFormat UnormFormat(VkFormat format);

template <typename T>
const T* FindInChain(const void* chain, VkStructureType type) {
  for (auto* node = static_cast<const VkBaseInStructure*>(chain); node; node = node->pNext) {
    if (node->sType == type) return reinterpret_cast<const T*>(node);
  }
  return nullptr;
}

// Frame generation for one swapchain of the game.
//
// The game's thread copies each real frame into a ring, records the pair's generated frames straight into extra swapchain
// images and returns. With prediction it hands the real image to the driver between the copy and synthesis submissions.
// The fence thread may send a single overdue fixed-cap prediction itself.
// Otherwise it forwards completed jobs to the present thread for delivery
// at the time DeckPacer or ZeroFG's InlinePacer planned. The two are apart because the pacer uses how long submissions take,
// and a thread that sleeps until one frame's time would see the next one's end too late.
class Swapchain {
 public:
  // Images added to what the game asks for: three generated frames (x4) and one real frame waiting for its turn.
  static constexpr uint32_t kExtraImages = 4;
  static constexpr uint32_t kDeckExtraImages = 2;  // one real and at most one synthetic

  Swapchain(Device& device, VkSwapchainKHR handle, const VkSwapchainCreateInfoKHR& info, ConfigWatcher config);
  ~Swapchain();
  Swapchain(const Swapchain&) = delete;
  Swapchain& operator=(const Swapchain&) = delete;

  VkResult Present(Queue& queue, const VkPresentInfoKHR& info);
  // Shows what is still queued and stops generating: the swapchain was replaced, or the game presents it another way.
  void Retire();
  void Flush() { WaitPending(0); }

  // vkAcquireNextImage*: `acquire(timeout)` calls the driver. While presents are queued it is polled, so that it never
  // overlaps a present on the same swapchain.
  template <typename Acquire>
  VkResult AcquireForGame(uint64_t timeout_ns, Acquire&& acquire);

  // vkWaitForPresent*KHR of the game: `wait(timeout)` calls the driver, once the present thread did the present with that number.
  template <typename Wait>
  VkResult WaitForGame(uint64_t id, uint64_t timeout_ns, Wait&& wait);

  std::mutex& swapchain_mutex() { return swapchain_mutex_; }

 private:
  static constexpr uint32_t kSlots = 4;
  static constexpr uint32_t kDeckSlots = 2;
  static constexpr uint32_t kHistory = kSlots + 1;
  static constexpr uint32_t kEngineContexts = 8;  // the engine's maximum: at most this many records in flight
  static constexpr uint32_t kMaxGenerated = 3;

  struct OwnedImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
  };
  struct TargetImage {
    VkImageView output_view = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkSemaphore present_ready = VK_NULL_HANDLE;  // reused only once the image is acquired again
  };
  // Only the game thread changes this. The game checks the fence on reuse
  // for direct/ordered copies and cancelled predictions.
  enum class FenceOwner { kNone, kGame, kWorker };
  struct Slot {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBuffer prediction = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkQueryPool timestamps = VK_NULL_HANDLE;
    std::array<VkSemaphore, kMaxGenerated> acquired{};
    FenceOwner fence_owner = FenceOwner::kNone;
  };
  struct Output {
    uint32_t image = 0;
    uint64_t show_ns = 0;  // planned vsync (Deck: submission time), 0 = as soon as possible
    bool real = false;
    bool repeated = false, direct_rgba = false;
  };
  struct Job {
    Queue* queue = nullptr;
    VkFence fence = VK_NULL_HANDLE;
    VkQueryPool timestamps = VK_NULL_HANDLE;
    bool fills = false, reduced_flow = false, short_search = false;
    bool ordered_real = false;  // copy only, queued behind a single older fill
    zerofg::DeckSearch search;
    bool stable = false;
    uint64_t span_ns = 0;
    float ahead = 0;
    uint64_t issue_ns = 0, done_ns = 0;  // game present, observed fence (0 when handed directly to WSI)
    uint64_t prediction_start_ns = 0, prediction_submit_ns = 0;
    bool fixed_prediction = false;
    bool profile_stages = false;
    DeckBudget::Risk risk = DeckBudget::Risk::kUnknown;
    uint64_t period_ns = 0;
    bool deck_60 = false;
    uint64_t probe_delay_ns = 0;  // measuring the refresh: the wait before the frame is presented
    uint32_t count = 0;
    std::array<Output, kMaxGenerated + 1> outputs{};
    // What the game chained to its present, kept for the real frame.
    bool has_id = false, has_id2 = false, has_mode = false;
    uint64_t id = 0, id2 = 0;
    VkFence present_fence = VK_NULL_HANDLE;
    uint32_t dump_slot = 0;  // test builds: 1 + the slot whose first generated frame is dumped
  };
  struct Shown {
    uint64_t id = 0;
    uint64_t planned_ns = 0;  // 0 = shown to measure the refresh
    uint64_t issue_ns = 0, submitted_ns = 0;  // Deck only
  };
  struct EngineBuild {
    std::unique_ptr<zerofg::Interpolator> engine;
    zerofg::Status status = zerofg::Status::kUnsupported;
    const char* backend = "none";
    bool reduced_flow = false;
    uint64_t duration_ns = 0;
  };

  bool EnsureEngine(Queue& queue, const Settings& settings);
  bool CreateResources(Queue& queue);
  EngineBuild CreateEngine(bool compat, uint32_t contexts, bool deck, bool reduced_flow = false) const;
  void BuildDeckEngine(bool reduced_flow);
  bool ActivateEngine(EngineBuild build);
  void DestroyResources();
  bool CreateOwnedImage(VkImageUsageFlags usage, OwnedImage& out);
  void DestroyOwnedImage(OwnedImage& image);
  void Fail(const std::string& reason);

  VkResult Passthrough(Queue& queue, const VkPresentInfoKHR& info, bool overlay = false);
  VkResult Generate(Queue& queue, const VkPresentInfoKHR& info, const Settings& settings, uint64_t now, bool overlay);
  zerofg::InlinePacer::Plan PlanPair(const Settings& settings, uint64_t now, uint64_t period, Job& job,
                                    bool& direct, bool& idle);
  void RecordCopy(Slot& slot, VkImage game_image, bool overlay);
  void RecordOutputs(Slot& slot, Job& job, const std::array<float, kMaxGenerated>& phases, bool overlay);
  VkResult TryAcquire(VkSemaphore semaphore, uint32_t* index, bool wait);
  template <typename Acquire>
  VkResult AcquireTimed(uint64_t start, uint64_t timeout_ns, Acquire& acquire, uint64_t& overlap);
  void ApplyFpsCap(double cap);
  // The refresh to pace for: the user's, the measured one, or what the system says. Starts the measuring when it is due.
  float Refresh(const Settings& settings, uint64_t now);
  void ObserveProbe(uint64_t actual_ns);
  void ObserveTrim(uint64_t actual_ns);
  void ForgetPair();
  void ReportStatus(const Settings& settings, uint64_t now, const char* state);
  void ClearDeckSamples();  // pace_mutex_ held

  void StartThreads();
  void StopThreads();
  void FenceLoop();
  void PresentAndRetire(const Job& job);
  void PresentLoop();
  void ObserveLoop();
  VkResult WaitUntilShown(uint64_t id);
  uint64_t PresentJob(const Job& job);
  void WaitPending(uint32_t pending);
  void NoteResult(VkResult result);

  Device& device_;
  const VkSwapchainKHR handle_;
  const VkExtent2D extent_;
  const VkFormat unorm_format_;  // actual channel order of the game's pixels
  const VkFormat engine_format_;
  const Feedback feedback_;
  const bool copy_output_;  // sRGB or packed ten-bit output that the engine cannot blit to

  ConfigWatcher config_;
  DeckTiming timing_;
  std::mutex timing_query_;
  bool direct_storage_ = false, menu_ = false;
  uint64_t gameplay_sample_ns_ = 0;
  float gameplay_real_ = 0, gameplay_shown_ = 0;
  void TryGrid(uint64_t now, bool restore, bool reduce, bool compatible);
  std::thread restoration_;
  EngineBuild restored_;
  std::atomic<bool> restore_ready_{false};
  bool restoring_ = false, preparing_small_ = false;
  uint64_t smaller_after_ns_ = 0;
  uint64_t restore_after_ns_ = 0;
  bool retired_ = false, failed_ = false, failed_compat_ = false, engine_compat_ = false;
  bool tried_reduced_flow_ = false, reduced_flow_ = false;
  uint32_t slot_count_ = kSlots, context_count_ = kEngineContexts;
  std::string reason_;
  std::string last_pressure_;
  const char* backend_ = "none";

  Queue* queue_ = nullptr;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  std::array<Slot, kSlots> slots_{};
  std::array<OwnedImage, kHistory> history_{};
  OwnedImage staging_;
  std::vector<TargetImage> targets_;
  // Game thread scratch space. QueueSubmit consumes both arrays before returning.
  std::vector<VkSemaphore> waits_;
  std::vector<VkPipelineStageFlags> stages_;
  std::unique_ptr<zerofg::Interpolator> engine_;
  // The builder only creates private engine objects. No presenting, command buffers
  // shared with the game or access to the live engine until the game thread joins it.
  std::thread builder_;
  EngineBuild prepared_;
  std::atomic<bool> prepared_ready_{false};
  uint64_t prepare_start_ns_ = 0;
  std::unique_ptr<Overlay> overlay_;
  uint32_t next_slot_ = 0, next_context_ = 0, multiplier_ = 0;
  uint64_t frame_ = 0;  // real frames copied into the ring; also the engine's sequence
  bool have_previous_ = false;
  uint64_t last_real_ns_ = 0;
  RealFrameClock real_clock_;
  uint64_t return_advance_ns_ = 0;

  std::mutex swapchain_mutex_;  // every use of handle_; taken before a queue's lock
  std::atomic<int> last_result_{VK_SUCCESS};

  std::mutex job_mutex_;
  std::condition_variable job_submitted_, job_ready_, job_done_;
  std::deque<Job> submitted_, ready_;
  uint32_t pending_ = 0;  // jobs in either, or being presented
  uint32_t pending_fills_ = 0;
  uint64_t game_id_done_ = 0, game_id_failed_ = 0;  // the game's last present numbers that the display took, and refused
  bool stop_ = false;
  std::thread fence_waiter_, presenter_;

  std::mutex shown_mutex_;
  std::condition_variable shown_ready_;
  std::deque<Shown> shown_;
  bool stop_observer_ = false;
  std::thread observer_;
  uint64_t layer_present_id_ = 0;  // FIFO presenter, sole overdue job, or game thread when idle

  std::mutex pace_mutex_;
  DeckPacer deck_;
  DeckBudget budget_;
  DeckQuality quality_;
  DeckCadence cadence_;  // pace_mutex_, survives ordinary status boundaries
  DeckSequence sequence_;
  unsigned stage_counter_ = 0;  // game thread
  struct Samples {
    FrameDelays acquire_poll, acquire_finite, acquire_infinite;
    FrameDelays queue_lock, synthetic_driver, synthetic_late;
    FrameDelays pyramid, search, compose;
    uint32_t poll_samples = 0, finite_samples = 0, infinite_samples = 0;
    uint32_t queue_samples = 0, synthetic_samples = 0, stage_samples = 0;
    uint32_t feedback_samples = 0, recovery_probes = 0, recovery_hits = 0;
    uint32_t budget_samples = 0, budget_risks = 0, budget_late = 0;
    uint32_t budget_hits = 0;
    DeckSequence::Results next;
    FrameDelays queue_end, repeat_driver, repeat_gpu;
    uint32_t repeated = 0, rgba = 0, medium = 0, short_levels = 0, timed = 0;
  } samples_;  // pace_mutex_
  FrameDelays submit_delays_, return_delays_, hold_delays_, display_delays_;
  uint32_t direct_reals_ = 0, predicted_frames_ = 0;
  FrameDelays generation_delays_, completion_delays_;
  // Written and consumed by the game present thread only.
  FrameDelays layer_delays_;
  uint32_t busy_slots_ = 0;
  zerofg::InlinePacer pacer_;
  zerofg::InlineReadiness readiness_;
  uint64_t vsync_ns_ = 0;  // an instant on the panel's vsync grid
  std::array<int64_t, 128> delays_{};
  uint32_t delay_count_ = 0, late_run_ = 0;
  bool drain_ = false;
  uint32_t on_time_ = 0, late_ = 0;  // what the display said of the real frames, for the log
  RefreshProbe probe_;
  RefreshTrim trim_;
  bool trimming_ = false;  // off while the user forces a refresh
  float probed_for_ = -1.0f, measured_hz_ = 0.0f;  // the system's word when the measuring started, and the result
  uint64_t next_probe_ns_ = 0, probed_ns_ = 0, late_wait_ns_ = 0;
  uint32_t probe_failures_ = 0, recent_ = 0, recent_late_ = 0, recent_presented_ = 0;
  uint64_t recent_since_ns_ = 0;

  // Game thread only.
  AutoTuner tuner_;
  bool yielded_ = false, probing_ = false, deck_enabled_ = false;

  std::atomic<uint32_t> shown_count_{0}, presented_{0};  // since the last status, and in all
  uint32_t real_count_ = 0, skipped_count_ = 0;
  uint64_t stats_since_ns_ = 0, latency_ns_ = 0;
  uint32_t pair_skipped_ = 0;  // of the last pair, for the automatic mode
  // Adds up a few status reports into one line of the log.
  struct Play {
    uint32_t multiplier = 0;
    double cap = 0;
    double seconds = 0, gpu_ms = 0, gpu_most_ms = 0, latency_ms = 0;
    double max_submit_p95_ms = 0, max_return_p95_ms = 0, max_hold_p95_ms = 0, max_display_p95_ms = 0;
    double max_generation_p95_ms = 0, max_completion_p95_ms = 0;
    uint32_t reports = 0, real = 0, shown = 0, skipped = 0;
    uint32_t fill_reports = 0, predict_reports = 0, busy_reports = 0, slow_reports = 0;
  } play_;
  void LogPlay(const Settings& settings, const StatusInfo& status, double seconds, uint32_t real, uint32_t shown);

#ifdef ZFGL_DUMP
  struct DumpBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* data = nullptr;
  };
  // Per-slot output, overlay, and both actual inputs to a prediction.
  std::array<DumpBuffer, 3 * kSlots + 1> dumps_{};
  static constexpr uint32_t kMaxFiles = 48;
  uint32_t recorded_files_ = 0, dump_files_ = 0, presented_files_ = 0;
  void RecordDump(VkCommandBuffer cmd, uint32_t slot, VkImage image);
  void WriteDump(uint32_t slot, bool prediction);
  void DumpPresented(Queue& queue, VkImage image);
  void WriteImage(const std::string& path, uint32_t slot);
  void DestroyDumps();
  uint64_t trace_issue_ns_ = 0;
  void WriteTrace(const Job& job, const Output& output, uint64_t started, uint64_t ended, VkResult result);
  void TraceCancelledPrediction(uint64_t issue, bool late);
#endif
};

template <typename Acquire>
VkResult Swapchain::AcquireForGame(uint64_t timeout_ns, Acquire&& acquire) {
  const uint64_t start = NowNs();
  uint64_t overlap = 0;
  const VkResult result = AcquireTimed(start, timeout_ns, acquire, overlap);
  const uint64_t elapsed = NowNs() - start;
  // Never extend a finite timeout or poll waiting for instrumentation.
  std::unique_lock<std::mutex> lock(pace_mutex_, std::try_to_lock);
  if (lock.owns_lock()) {
    if (!timeout_ns) {
      samples_.acquire_poll.Add(elapsed);
      ++samples_.poll_samples;
    } else if (timeout_ns == UINT64_MAX) {
      samples_.acquire_infinite.Add(elapsed);
      ++samples_.infinite_samples;
    } else {
      samples_.acquire_finite.Add(elapsed);
      ++samples_.finite_samples;
    }
    if (timeout_ns && (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)) {
      budget_.Wait(std::min(elapsed, overlap));
      sequence_.Acquire(start, elapsed);
    }
  }
  return result;
}

template <typename Acquire>
VkResult Swapchain::AcquireTimed(uint64_t start, uint64_t timeout_ns, Acquire& acquire, uint64_t& overlap) {
  std::unique_lock<std::mutex> jobs(job_mutex_);
  // Do not count a subsequent blocking driver call after all jobs retired.
  if (pending_fills_) overlap = UINT64_MAX;
  for (;;) {
    const uint32_t pending = pending_;
    jobs.unlock();
    if (!pending && overlap) overlap = NowNs() - start;
    // An asynchronous present can invalidate the swapchain after the game has
    // returned from present. Let it recreate before a potentially infinite acquire.
    const VkResult prior = VkResult(last_result_.load());
    if (prior < 0) return prior;
    // Only the game's present queues jobs, and it can't run during the game's acquire: idle stays idle.
    if (!pending) {
      if (timeout_ns == UINT64_MAX || !timeout_ns) return acquire(timeout_ns);
      const uint64_t waited = NowNs() - start;
      // Even a tiny finite timeout gets a chance to take an available image.
      const VkResult result = acquire(waited < timeout_ns ? timeout_ns - waited : 0);
      return result == VK_NOT_READY ? VK_TIMEOUT : result;
    }
    {
      // A synthetic present can hold the swapchain inside the driver. Never
      // spend a finite acquisition budget waiting for that mutex.
      std::unique_lock<std::mutex> chain(swapchain_mutex_, std::defer_lock);
      if (timeout_ns == UINT64_MAX) chain.lock();
      else chain.try_lock();
      if (chain.owns_lock()) {
        const VkResult result = acquire(0);
        if (result != VK_NOT_READY && result != VK_TIMEOUT) return result;
      }
    }
    if (timeout_ns == 0) return VK_NOT_READY;
    jobs.lock();
    const uint64_t waited = NowNs() - start;
    if (waited >= timeout_ns) return VK_TIMEOUT;
    // A presentation retiring can free the game immediately. The display
    // can also release an image without notifying us, so keep polling.
    uint64_t interval = std::min<uint64_t>(200000, timeout_ns - waited);
#ifdef ZFGL_DUMP
    interval *= TestClockScale();
#endif
    job_done_.wait_for(jobs, std::chrono::nanoseconds(interval), [&] { return pending_ < pending; });
    if (timeout_ns != UINT64_MAX && NowNs() - start >= timeout_ns) return VK_TIMEOUT;
  }
}

template <typename Wait>
VkResult Swapchain::WaitForGame(uint64_t id, uint64_t timeout_ns, Wait&& wait) {
  const uint64_t start = NowNs();
  {
    std::unique_lock<std::mutex> lock(job_mutex_);
    const auto ready = [&] { return pending_ == 0 || game_id_done_ >= id || game_id_failed_ >= id; };
    // Beyond an hour the sum could overflow, and a game that waits that long waits for ever.
    if (timeout_ns > 3600000000000ull) job_done_.wait(lock, ready);
    else if (!job_done_.wait_for(lock, std::chrono::nanoseconds(timeout_ns), ready)) return VK_TIMEOUT;
    // The game was told that this present went well. It will never be shown, and the driver never heard of its number.
    if (game_id_done_ < id && game_id_failed_ >= id) return VK_ERROR_OUT_OF_DATE_KHR;
  }
  const uint64_t waited = NowNs() - start;
  return wait(timeout_ns == UINT64_MAX ? UINT64_MAX : (timeout_ns > waited ? timeout_ns - waited : 0));
}

}  // namespace zfgl
