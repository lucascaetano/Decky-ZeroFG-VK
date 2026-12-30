// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace zfgl {

// One reporting interval of real frames. Sampling and summarizing never allocate.
class FrameDelays {
 public:
  void Add(uint64_t elapsed) { values_[count_++ % values_.size()] = elapsed; }
  float TakeP95Ms() {
    const size_t n = std::min(count_, values_.size());
    count_ = 0;
    if (!n) return 0;
    const size_t at = (95 * n - 1) / 100;
    std::nth_element(values_.begin(), values_.begin() + at, values_.begin() + n);
    return float(double(values_[at]) * 1e-6);
  }

 private:
  std::array<uint64_t, 128> values_{};
  size_t count_ = 0;
};

// The Deck profile works in *driver submission* time. The output clock is independent of
// the panel clock (in particular, 60 fps on a 90 Hz OLED). Never manufacture more than one
// image from a pair or wait for an extra refresh just to fit a synthetic frame.
class DeckPacer {
 public:
  static constexpr double kTargetFps = 60.0;
  static constexpr uint64_t kStallNs = 100000000;
  static constexpr uint64_t kMaxPairNs = 50000000;
  static constexpr uint64_t kInitialCostNs = 4000000;

  static double Target(double hz) { return hz > 0 ? std::min(kTargetFps, hz) : kTargetFps; }

  // If handing off the real consistently takes 2 ms, scheduling the prediction
  // from entry yields alternating 14.7/18.7 ms gaps. Correct only the synthetic
  // deadline, never the real. Do not feed a blocking driver wait into the clock.
  static uint64_t PredictionDeadline(uint64_t issue, uint64_t sent, uint64_t due) {
    if (due <= issue || sent <= issue) return due;
    return due + std::min(sent - issue, (due - issue) / 4);
  }

  enum class Mode { kNative, kFill, kSlow, kBusy };
  enum class Pressure { kNone, kGpu, kDisplay, kImage, kQueue };

  Pressure pressure() const { return mode_ == Mode::kBusy ? pressure_ : Pressure::kNone; }
  const char* reason() const {
    switch (pressure()) {
      case Pressure::kGpu: return "gpu";
      case Pressure::kDisplay: return "display";
      case Pressure::kImage: return "image";
      case Pressure::kQueue: return "queue";
      default: return "";
    }
  }

  // Timestamp counters can wrap and need not have 64 valid bits. Values of
  // zero or implausible durations are not evidence of a cheap interpolation.
  static uint64_t WorkNs(uint64_t start, uint64_t end, uint32_t bits, double tick_ns) {
    if (!bits || bits > 64 || !(tick_ns > 0)) return 0;
    const uint64_t mask = UINT64_MAX >> (64 - bits);
    const double elapsed = double((end - start) & mask) * tick_ns;
    return elapsed >= 1 && elapsed <= 1e9 ? uint64_t(elapsed) : 0;
  }

  struct Plan {
    uint64_t generated_ns = 0;  // zero means no work for the interpolator
    uint64_t real_ns = 0;       // zero means forward as soon as the fence signals
    bool skipped = false;       // a needed frame was unsafe, not an intentionally empty slot
    float ahead = 0;            // nonzero: show the real first, predict this fraction of the last pair
  };

  Mode mode() const { return mode_; }
  bool predicting() const { return predicting_; }
  uint64_t period_ns() const { return period_; }

  // Observe the game at entry to present, before any work or wait imposed by the layer.
  // A short moving window and separate entry/exit thresholds reject one-off spikes.
  Mode Observe(uint64_t now, double hz) {
    const uint64_t period = uint64_t(std::llround(1e9 / Target(hz)));
    if (!last_ || now <= last_ || now - last_ > kStallNs ||
        std::max(period, period_) - std::min(period, period_) > period / 100) {
      *this = DeckPacer{};
      period_ = period;
      last_ = now;
      return mode_;
    }
    period_ = period;
    const uint64_t elapsed = now - last_;
    last_ = now;
    sum_ -= intervals_[index_];
    sum_ += intervals_[index_] = std::min(elapsed, kMaxPairNs);
    index_ = (index_ + 1) % intervals_.size();
    count_ = std::min(count_ + 1, intervals_.size());
    if (count_ < intervals_.size()) return mode_;
    mean_ = sum_ / count_;

    // A lighter scene can reach the target during a GPU cooldown. There is
    // no work to throttle there, and the old cost no longer describes the
    // scene when its rate falls again. Never clear a queue/display fault here.
    if (now < retry_ && pressure_ == Pressure::kGpu && mean_ <= period_ * 102 / 100) {
      retry_ = 0;
      backoff_ = kRetryNs;
      return Change(Mode::kNative);
    }
    if (now < retry_) return Change(Mode::kBusy);
    if (mean_ > (mode_ == Mode::kSlow ? 40000000u : 43000000u)) return Change(Mode::kSlow);
    const bool filling = mode_ == Mode::kFill;
    const uint64_t threshold = period_ * (filling ? 102 : 106) / 100;
    // A single loading hitch can raise the mean. Require several slower frames to start.
    if (mean_ <= threshold || (!filling && std::count_if(intervals_.begin(), intervals_.end(),
        [threshold](uint64_t dt) { return dt > threshold; }) < 4)) return Change(Mode::kNative);
    return Change(Mode::kFill);
  }

  // Keep one evenly spaced output clock. At 40 fps the successive advances are one,
  // two, one, two ticks. At 30 fps they are two each. Beyond 2x, re-anchor instead of
  // accumulating a debt. Only the middle of a two-tick span is interpolated.
  Plan Schedule(uint64_t now, bool have_previous, bool backlog, bool allow_prediction = false,
                bool single_real_pending = false) {
    const uint64_t previous = issued_;
    issued_ = now;
    if (!have_previous || !previous || now <= previous || now - previous > kMaxPairNs) {
      cursor_ = now + period_;
      ResetPhase();
      return {};
    }

    // Only predict from a stable pair at about half the target. The wider exit
    // band keeps the order constant across normal frame-time noise. Never use
    // a 30 fps threshold at 40/50 Hz, or let alternating hitches fool the mean.
    const uint64_t span = now - previous;
    const auto usable = [](uint64_t dt) { return dt >= 26500000 && dt <= 40000000; };
    bool predict = false;
    if (allow_prediction && period_ <= 17000000 && usable(span)) {
      // Do not predict across a hitch. On the next good pair, base the order
      // on the seven or eight usable intervals only. One 62 ms frame at 30 fps
      // otherwise delays re-entry for another seven frames. The fill clock
      // below still sees the original mean, so this cannot add output ticks.
      uint64_t sum = 0;
      unsigned samples = 0;
      for (uint64_t dt : intervals_) {
        if (!usable(dt)) continue;
        sum += dt;
        ++samples;
      }
      if (samples >= 7) {
        const uint64_t typical = sum / samples;
        predict = typical >= (predicting_ ? 30750000u : 32000000u) &&
                  typical <= (predicting_ ? 36500000u : 35000000u);
      }
    }
    if (predicting_ && !predict) {
      // The preceding prediction already covered this interval. Show its
      // actual endpoint, then start interpolating the next pair.
      cursor_ = now + period_;
      ResetPhase();
      return {};
    }
    predicting_ = predict;

    // The expected surplus over one tick tells us when the next tick belongs to a
    // generated image. A little tolerance keeps 29.97/30 and 59.94/60 from oscillating.
    const uint64_t extra = std::clamp(mean_, period_, 2 * period_) - period_;
    const uint64_t next = cursor_ + period_;
    // Keep the decision independent of changes in GPU time. At a fractional
    // ratio even a small cost change could swap two fills for two empty slots.
    if (next + kTolerance >= now + extra) {
      cursor_ = std::min(next, now + period_);
      if (predict) return {};
      return {0, std::max(now, cursor_ + cost_ - advance_)};
    }
    // At 44 fps the preceding real-only copy can still be on the GPU when
    // the next pair arrives. The two slots allow that overlap in FIFO order.
    // A real-first present must never overtake even a single earlier job.
    if (backlog && (predict || !single_real_pending)) return Miss(now, Pressure::kQueue);
    // On the reduced grid, two slightly expensive but safely finished
    // interpolations can be followed by a real-only interval. Do not wait
    // or repay this tick later. The next completion must still pass all
    // safety checks or the normal three-strike pause applies.
    if (marginal_ >= 2 && !predict && !backlog && !drain_ && !blocked_ &&
        now > last_fill_ && now - last_fill_ < 2 * period_ && mean_ + kTolerance < 2 * period_) {
      marginal_ = 0;
      return Miss(now, Pressure::kNone);
    }
    if (drain_ || now - previous < period_ || now - previous > mean_ + period_ / 2) {
      drain_ = false;
      // An intentional gap, or jitter in the game, is not image starvation.
      return Miss(now, Pressure::kNone);
    }
    // Pull an expensive hold forward without moving the next tick forward with it.
    // Moving the clock as well would overfill it at 31-35 fps.
    cursor_ = std::max(next, now > kTolerance ? now - kTolerance : now) + period_;
    if (predict) {
      // Preserve the fractional fill accounting above. Never hold the real
      // for a predicted frame, or project more than 55% of the measured step.
      return {now + period_, now, false, std::clamp(float(period_) / float(span), 0.4f, 0.55f)};
    }
    // A warm-up spike can leave e.g. 40 -> 60 permanently half a tick behind.
    // Reclaim only slack shared by the last several interpolations. Adjust the
    // actual submissions, never the clock which decides how many images to make.
    slack_[slack_index_] = next > now + kTolerance ? next - now - kTolerance : 0;
    slack_index_ = (slack_index_ + 1) % slack_.size();
    advance_ = std::min(advance_ + 1000000, *std::min_element(slack_.begin(), slack_.end()));
    const uint64_t real = cost_ + std::min(cursor_ - advance_, now + period_ + period_ / 2);
    return {real - period_, real};
  }

  // No free image: forget the abandoned slot as well as the hold on the real frame.
  Plan Miss(uint64_t now, Pressure cause = Pressure::kImage) {
    cursor_ = now;
    ResetPhase();
    // A swapchain with no spare image should not keep paying for history copies.
    if (cause != Pressure::kNone && ++unavailable_ >= 6) Pause(now, cause);
    return {0, 0, true};
  }

  // A FIFO that holds an extra frame can still report a perfect 60 fps. Wait for
  // persistent evidence beyond one tick plus compositor slack, then skip one fill.
  // Back off if a platform has an irreducible presentation delay.
  void Presented(uint64_t sent, uint64_t shown) {
    if (mode_ != Mode::kFill || shown <= sent || drain_ || shown < check_queue_) return;
    if (shown - sent <= period_ + 4000000) {
      queued_ = 0;
      drain_backoff_ = kRetryNs / 2;
    } else if (++queued_ >= 3) {
      queued_ = 0;
      drain_ = true;
      check_queue_ = shown + drain_backoff_;
      drain_backoff_ = std::min(8 * kRetryNs, 2 * drain_backoff_);
    }
  }

  // Presentation can block in a compositor or external limiter even when GPU
  // completion is fast and present_wait is unavailable. Time real jobs through
  // the driver return. Three breaches of the two-tick budget warrant a pause.
  void Returned(uint64_t issue, uint64_t returned) {
    if (mode_ != Mode::kFill || returned <= issue || returned < retry_) return;
    if (returned - issue <= 2 * period_ + 4000000) blocked_ = 0;
    else if (++blocked_ >= 3) Pause(returned, Pressure::kDisplay);
  }

  // The fence includes the game, driver queue and CPU wake-up. Only the GPU
  // timestamps isolate the work of the generator. If they are unavailable
  // keep the conservative budget. Independently bound end-to-end backlog.
  void Complete(uint64_t issue, uint64_t done, uint64_t gpu_ns = 0, bool reduced_interpolation = false) {
    if (mode_ != Mode::kFill || done <= issue || issue < retry_) return;
    unavailable_ = 0;
    const uint64_t elapsed = done - issue;
    const uint64_t work = gpu_ns ? gpu_ns : elapsed;
    cost_ = (3 * cost_ + std::min(work, period_ / 2)) / 4;
    const bool stuck = elapsed >= 2 * period_ + 4000000;
    // Isolated interpolations can cost slightly over a display tick and
    // still finish well before the next game frame. Use the reduced grid
    // before allowing this at denser rates. Never extend a prediction.
    const uint64_t latest = intervals_[(index_ + intervals_.size() - 1) % intervals_.size()];
    const bool room = gpu_ns && gpu_ns <= elapsed && !predicting_ && !blocked_ &&
        work < 5 * period_ / 4 && elapsed + 2000000 < std::min(mean_, latest);
    const bool reduced_room = reduced_interpolation && room && mean_ + kTolerance < 2 * period_;
    // Two delayed display confirmations on a marginal reduced pass call
    // for an earlier drain, not a second GPU cooldown for the same frames.
    // Blocking presents and late GPU completion retain their own limits.
    if (reduced_room && work >= period_ && queued_ >= 2) {
      queued_ = 0;
      drain_ = true;
    }
    const bool spare = (reduced_room || (room && !drain_ && !queued_ && mean_ <= 3 * period_ / 2)) &&
        last_fill_ && issue > last_fill_ && issue - last_fill_ >= 2 * period_;
    last_fill_ = issue;
    if (!stuck && (work < period_ || spare)) {
      slow_ = expensive_ = marginal_ = 0;
      if (++good_ >= 30) backoff_ = kRetryNs;
      return;
    }
    good_ = 0;
    // Require three measured overruns for a quality change. A mixture of
    // late notifications and one costly pass only warrants draining the queue.
    expensive_ = gpu_ns >= period_ ? expensive_ + 1 : 0;
    marginal_ = reduced_room && !stuck ? marginal_ + 1 : 0;
    if (++slow_ >= 3) {
      // For a small but persistent GPU overrun, keep the real-only pause
      // short enough to notice a scene change. Stalls keep the full backoff.
      if (expensive_ >= 3 && !stuck && !drain_ && !queued_ && !blocked_ &&
          gpu_ns <= elapsed && work < 5 * period_ / 4) backoff_ = std::min(backoff_, 2 * kRetryNs);
      Pause(done, expensive_ >= 3 ? Pressure::kGpu : Pressure::kQueue);
    }
  }

 private:
  void Pause(uint64_t now, Pressure cause) {
    if (now < retry_) return;
    pressure_ = cause;
    retry_ = now + backoff_;
    backoff_ = std::min(8 * kRetryNs, 2 * backoff_);
    slow_ = expensive_ = marginal_ = good_ = blocked_ = unavailable_ = 0;
  }

  void ResetPhase() {
    advance_ = 0;
    predicting_ = false;
    slack_.fill(0);
  }

  Mode Change(Mode next) {
    if (next != mode_) {
      mode_ = next;
      issued_ = cursor_ = last_fill_ = 0;
      ResetPhase();
      drain_ = false;
      queued_ = blocked_ = slow_ = expensive_ = marginal_ = unavailable_ = 0;
    }
    return mode_;
  }

  static constexpr uint64_t kRetryNs = 1000000000;
  static constexpr uint64_t kTolerance = 750000;
  Mode mode_ = Mode::kNative;
  Pressure pressure_ = Pressure::kNone;
  std::array<uint64_t, 8> intervals_{};
  size_t index_ = 0, count_ = 0;
  uint64_t last_ = 0, sum_ = 0, mean_ = 0, period_ = 0;
  uint64_t issued_ = 0, cursor_ = 0, last_fill_ = 0, cost_ = kInitialCostNs;
  std::array<uint64_t, 6> slack_{};
  size_t slack_index_ = 0;
  uint64_t advance_ = 0;
  uint64_t retry_ = 0, backoff_ = kRetryNs;
  uint32_t slow_ = 0, expensive_ = 0, marginal_ = 0, good_ = 0, blocked_ = 0, unavailable_ = 0;
  uint64_t check_queue_ = 0, drain_backoff_ = kRetryNs / 2;
  uint32_t queued_ = 0;
  bool drain_ = false, predicting_ = false;
};

}  // namespace zfgl
