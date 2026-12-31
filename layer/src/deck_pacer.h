// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace zfgl {

// Only the game's presenting thread observes this clock. The worker that
// delivers an extra frame is free to submit while the game sleeps.
class RealFrameClock {
 public:
  // (25 + 1.15) / (2 * (25 - 1.15)) < 0.55, the engine's motion bound.
  static constexpr uint64_t kEarly = 1150000;

  uint64_t Deadline(uint64_t now, double cap, uint64_t advance = 0) {
    const uint64_t period = cap > 0 ? uint64_t(1e9 / cap) : 0;
    if (period != period_) {
      period_ = period;
      next_ = borrowed_ = 0;
    }
    if (!period) return 0;
    // The game can return in less time than we advanced it. In that
    // case the next grid point is legitimately > one period away.
    const uint64_t max_wait = period + borrowed_;
    borrowed_ = 0;
    if (next_ > now && next_ - now <= max_wait) {
      const uint64_t deadline = next_;
      next_ += period;
      // Borrow only existing sleep. Never move the underlying clock.
      if (cap == 40 && advance && advance <= kEarly && deadline > now + advance) {
        borrowed_ = advance;
        return deadline - advance;
      }
      return deadline;
    }
    // Absorb small wake-up errors, but never repay a stall with a burst.
    const bool on_grid = next_ && next_ <= now && now - next_ < period / 2;
    next_ = (on_grid ? next_ : now) + period;
    return 0;
  }

 private:
  uint64_t period_ = 0, next_ = 0, borrowed_ = 0;
};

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

// Independent of the output clock. Only a persistent game-side wait is
// allowed to sacrifice a tick. A cost estimate alone stays in shadow mode
// until we have matching observations from real hardware.
class DeckBudget {
 public:
  void Wait(uint64_t ns) { wait_ = std::max(wait_, ns); }

  // Called once per real, before scheduling. Exclude the first interval after
  // the probe (it may still contain the previous queue). Two faster reals
  // are evidence of recovery, not proof that generation was the cause.
  bool Observe(uint64_t now, bool active) {
    if (!active || !last_ || now <= last_ || now - last_ > 100000000) {
      *this = {};
      if (active) last_ = now;
      return false;
    }
    const uint64_t dt = now - last_, wait = wait_;
    last_ = now;
    wait_ = 0;
    if (observe_) {
      if (--observe_ == 1) first_ = dt;
      if (!observe_) {
        const bool faster = std::max(first_, dt) + 3000000 < baseline_;
        if (faster) backoff_ = 3000000000ull;
        retry_ = now + backoff_;
        if (!faster) backoff_ = std::min<uint64_t>(backoff_ * 2, 60000000000ull);
        return faster;
      }
      return false;
    }
    if (now < retry_ || dt < 30500000 || dt > 35700000 || wait < dt / 5) {
      slow_ = 0;
      return false;
    }
    baseline_ = slow_ ? (3 * baseline_ + dt) / 4 : dt;
    if (slow_ < 6) ++slow_;
    return false;
  }

  // Only call for an otherwise valid real-first prediction, without backlog.
  bool Probe() {
    if (slow_ < 6) return false;
    slow_ = 0;
    observe_ = 3;
    return true;
  }

  // Residual from the return of the real to the *observed fence*. This
  // includes GPU work, so adding timestamps or the real driver wait again
  // would double count. Use the last ten samples and expire stale history.
  void Completed(uint64_t start, uint64_t done) {
    if (!start || done <= start || done - start > 100000000) return;
    if (!recent_ || done <= recent_ || done - recent_ > 1500000000) count_ = 0;
    recent_ = done;
    costs_[count_++ % costs_.size()] = done - start;
  }
  enum class Risk { kUnknown, kSafe, kLate };
  Risk Forecast(uint64_t start, uint64_t deadline) const {
    if (count_ < 4 || start < recent_ || start - recent_ > 1500000000) return Risk::kUnknown;
    const size_t n = std::min(count_, costs_.size());
    double sum = 0, squares = 0;
    for (size_t i = 0; i < n; ++i) {
      const double cost = double(costs_[i]);
      sum += cost;
      squares += cost * cost;
    }
    const double mean = sum / double(n);
    const double deviation = std::sqrt(std::max(0., squares / double(n) - mean * mean));
    return start + uint64_t(mean + deviation) + 250000 > deadline ? Risk::kLate : Risk::kSafe;
  }

 private:
  uint64_t wait_ = 0, last_ = 0, baseline_ = 0, first_ = 0, retry_ = 0, backoff_ = 3000000000ull;
  unsigned slow_ = 0, observe_ = 0;
  uint64_t recent_ = 0;
  std::array<uint64_t, 10> costs_{};
  size_t count_ = 0;
};

// No wall-clock waits influence the search level. Only completed timestamp
// queries can request a cheaper search or prove sustained GPU headroom.
class DeckQuality {
 public:
  uint32_t Iterations(bool near30, bool stable, bool reduced) const {
    return reduced ? 4 : near30 ? 2 : stable && medium_ ? 3 : 4;
  }
  // Measured per swapchain (game session, format, extent, device). This is
  // the time left AFTER presenting the real. No work on the critical path.
  uint32_t Choose(bool near30, bool stable, bool reduced, uint64_t span, uint64_t left, uint64_t now,
                  bool fixed40 = false) const {
    const uint32_t base = Iterations(near30, stable, reduced);
#ifndef ZFGL_DECK12_PACING
    if (reduced || near30 || !stable || !span || !left) return base;
    // Two steps require continuity (confirmed again inside the engine).
    // A spaced pair can only move from four to three.
    if (PressureLikely(now) && recent_ + 500000 >= left)
      return span >= 25640000 && span <= 30500000 ? 2 : 3;
    // Fractional fills can have only 12-13 ms. Two GPU-heavy passes
    // and a measured residual close to that deadline justify one less
    // fine iteration. Never infer GPU pressure from a CPU wake alone.
    if (fixed40 && span >= 22000000 && span <= 28000000 && left <= 14000000 &&
        last_cost_ && now >= last_cost_ && now - last_cost_ <= 250000000 &&
        std::popcount(tight_mask_) >= 2 && recent_ + 1500000 >= left)
      return 3;
    return base;
#else
    (void)span;
    (void)left;
    (void)now;
    (void)fixed40;
    return base;
#endif
  }
  bool PressureLikely(uint64_t now) const {
    return recent_ && last_cost_ && now >= last_cost_ && now - last_cost_ <= 500000000 &&
           std::popcount(hot_mask_) >= 2;
  }
  bool PrepareSmall(uint64_t now) const {
#ifdef ZFGL_DECK12_PACING
    (void)now;
    return false;
#else
    return last_cost_ && now >= last_cost_ && now - last_cost_ < 250000000 &&
           std::popcount(grid_mask_) >= 2;
#endif
  }
  void Sample(uint64_t gpu, uint64_t elapsed, bool reduced, uint64_t now = 0, uint64_t cost = 0) {
    if (!gpu) return;
    if (reduced) {
      if (gpu > 6000000 || elapsed > 13500000) spare_ = 0;
      else if (spare_ < 240) ++spare_;
      return;
    }
    // Ignore missing timestamps, stale estimates and isolated CPU stalls.
    if (now && last_cost_ && (now <= last_cost_ || now - last_cost_ > 500000000)) {
      hot_mask_ = grid_mask_ = tight_mask_ = 0;
      recent_ = 0;
    }
    last_cost_ = now;
    tight_mask_ = ((tight_mask_ << 1) | unsigned(gpu >= 10000000 && gpu <= cost && cost <= 50000000)) & 7;
    hot_mask_ = ((hot_mask_ << 1) | unsigned(gpu >= 11500000)) & 7;
    grid_mask_ = ((grid_mask_ << 1) | unsigned(gpu >= 16000000 && gpu < 19500000 && gpu <= elapsed &&
                                           elapsed < 30000000)) & 7;
    if (cost && cost <= 50000000) recent_ = recent_ ? (2 * recent_ + cost) / 3 : cost;
    if (gpu >= 11500000) {
      good_ = 0;
      if (hot_ < 5) ++hot_;
      if (hot_ == 5) medium_ = true;
    } else {
      hot_ = 0;
      if (gpu > 8000000) good_ = 0;
      else if (++good_ >= 48) { medium_ = false; good_ = 0; }
    }
  }
  bool Ready() const { return spare_ == 240; }
  void Pressure() { spare_ = 0; }
 private:
  uint64_t recent_ = 0, last_cost_ = 0;
  unsigned hot_mask_ = 0, grid_mask_ = 0, tight_mask_ = 0;
  bool medium_ = false;
  unsigned spare_ = 0, hot_ = 0, good_ = 0;
};

// Match adjacent real frames by issue timestamp, even if the game called
// Acquire or Present before the preceding prediction's fence was observed.
class DeckSequence {
 public:
  struct Group {
    uint32_t pairs = 0, waits = 0;
    FrameDelays submit;
  };
  struct Results { Group late, ontime; };
  void Begin(uint64_t now) {
    items_[cursor_++ % items_.size()] = {now, last_};
    last_ = now;
  }
  void Acquire(uint64_t start, uint64_t elapsed) {
    if (auto* e = Find(last_); e && start >= last_ && !e->acquired) {
      e->wait = elapsed;
      e->acquired = true;
    }
  }
  void Done(uint64_t issue, bool late) {
    if (auto* e = Find(issue)) { e->completed = true; e->late = late; }
  }
  void Sent(uint64_t issue, uint64_t sent, Results& results) {
    auto* now = Find(issue);
    auto* prev = now ? Find(now->prev) : nullptr;
    if (!prev || !prev->completed || !prev->acquired || issue-prev->issue > 50000000 || sent < issue) return;
    Group& g = prev->late ? results.late : results.ontime;
    ++g.pairs;
    g.waits += prev->wait >= 2000000;
    g.submit.Add(sent - issue);
    prev->completed = false;
  }
 private:
  struct Item {
    uint64_t issue = 0, prev = 0, wait = 0;
    bool acquired = false, completed = false, late = false;
  };
  Item* Find(uint64_t issue) {
    if (issue) for (auto& item : items_) if (item.issue == issue) return &item;
    return nullptr;
  }
  std::array<Item, 6> items_{};
  uint64_t last_ = 0;
  unsigned cursor_ = 0;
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

  // Reason of the last rejected slot, for accounting only.
  Pressure LastMiss() const { return last_miss_; }
  enum class Skip { kNone, kDrain, kFifo, kMotion, kJitter, kCost };
  Skip skip() const { return skip_; }
  void BeginPlan() { last_miss_ = Pressure::kNone; skip_ = Skip::kNone; }
  // A transient queue stall can clear well before the one-second cooldown.
  // Only count successful, fast passthroughs after Flush drained all work.
  void Bypass(uint64_t sent, uint64_t returned) {
    if (!cap_ || mode_ != Mode::kBusy || pressure_ != Pressure::kQueue ||
        !queue_probe_ || sent < queue_probe_ || returned < sent || returned >= retry_) return;
    const auto dt = Recent(1);
    if (dt < 23000000 || dt > 35500000 || returned - sent > 2000000 ||
        std::abs(int64_t(dt) - int64_t(Recent(2))) > 2500000) {
      clear_ = 0;
      return;
    }
    if (++clear_ == 5) {
      retry_ = returned;
      queue_probe_ = 0;
      // Until thirty healthy completions, retain the increased backoff.
    }
  }
  struct Plan {
    uint64_t generated_ns = 0;  // zero means no work for the interpolator
    uint64_t real_ns = 0;       // zero means forward as soon as the fence signals
    bool skipped = false;       // a needed frame was unsafe, not an intentionally empty slot
    float ahead = 0;            // nonzero: show the real first, predict this fraction of the last pair
    bool direct = false;        // real only: signal the copy and present it without a host wait
    bool short_search = false;  // limit fine refinement on consecutive 30 -> 60 pairs
    bool stable = false;
    uint64_t advance = 0;       // optional early return on a real-only 40 fps slot
  };

  Mode mode() const { return mode_; }
  bool predicting() const { return predicting_; }
  uint64_t period_ns() const { return period_; }
  bool phase_locked() const { return phase_.matches == 4; }
  uint64_t display_lead_ns() const { return phase_.lead; }

  // Observe the game at entry to present, before any work or wait imposed by the layer.
  // A short moving window and separate entry/exit thresholds reject one-off spikes.
  Mode Observe(uint64_t now, double hz, bool real_first = false, unsigned cap = 0) {
    const uint64_t period = uint64_t(std::llround(1e9 / Target(hz)));
    const uint64_t panel = hz > kTargetFps ? uint64_t(std::llround(1e9 / hz)) : period;
    const unsigned fixed = real_first && hz >= 59 && hz <= 60 && (cap == 30 || cap == 40) ? cap : 0;
    if (!last_ || now <= last_ || now - last_ > kStallNs ||
        std::max(period, period_) - std::min(period, period_) > period / 100) {
      *this = DeckPacer{};
      period_ = period;
      panel_ = panel;
      cap_ = fixed;
      last_ = now;
      return mode_;
    }
    if (fixed != cap_) {
      queue_probe_ = 0;
      clear_ = 0;
      steady_drains_ = 0;
      leaving_cap_ = cap_ && !fixed && real_first ? 8 : 0;
      cap_ = fixed;
      fixed_samples_ = alternating_ = 0;
      // The old ratio no longer predicts fill slots. Keep the actual
      // FIFO occupancy, display feedback and all pressure cooldowns.
      cursor_ = now;
    } else if (fixed && fixed_samples_ < 8) ++fixed_samples_;
    if (phase_.anchor && now > phase_.anchor + 4 * period) phase_ = {now};
    if (panel != panel_) {
      phase_ = {now};
      panel_ = panel;
      fifo_free_ = 0;
    }
    period_ = period;
    const uint64_t elapsed = now - last_;
    last_ = now;
    RecordTicks(elapsed, real_first && panel_ == period_ && period_ <= 17000000);
    const uint64_t base = phase_times_[phase_index_];
    phase_times_[phase_index_] = now;
    phase_index_ = (phase_index_ + 1) % phase_times_.size();
    if (base) {
      phase_sum_ -= phase_spans_[index_];
      phase_sum_ += phase_spans_[index_] = now - base;
      phase_samples_ = std::min(phase_samples_ + 1, phase_spans_.size());
    }
    sum_ -= intervals_[index_];
    sum_ += intervals_[index_] = std::min(elapsed, kMaxPairNs);
    index_ = (index_ + 1) % intervals_.size();
    count_ = std::min(count_ + 1, intervals_.size());
    if (count_ < intervals_.size()) return mode_;
    mean_ = sum_ / count_;

    // A lighter scene can reach the target during a GPU cooldown. There is
    // no work to throttle there, and the old cost no longer describes the
    // scene when its rate falls again. Never clear a queue/display fault here.
    const bool dynamic = real_first && period_ <= 17000000;
    const uint64_t native_limit = period_ * (dynamic ? 1009 : 1020) / 1000;
    if (now < retry_ && pressure_ == Pressure::kGpu && mean_ <= native_limit &&
        (!dynamic || (base && now - base <= native_limit * phase_times_.size()))) {
      retry_ = 0;
      backoff_ = kRetryNs;
      return Change(Mode::kNative);
    }
#ifndef ZFGL_DECK12_PACING
    // One early retry after a mild transient at 60 Hz. Require real
    // arrivals at a playable cadence. A recurring overload keeps backoff.
    if (probe_left_ && now < retry_) {
      if (!dynamic || panel_ != period_ || elapsed > 36000000 || elapsed < 13500000) probe_left_ = 0;
      else if (--probe_left_ == 0) {
        probe_until_ = retry_;
        retry_ = now;
      }
    } else probe_left_ = 0;
#endif
    if (now < retry_) return Change(Mode::kBusy);
    if (leaving_cap_) {
      --leaving_cap_;
      // A fast game can double its submission rate immediately when
      // uncapped. Do not spend the old eight-sample mean on more fills.
      if (elapsed < period_ * 9 / 10 || (mode_ == Mode::kNative && elapsed <= native_limit))
        return Change(Mode::kNative);
    }
    // After several loading frames, the eight-sample mean can stay slow
    // even after a stable 30/40 cadence returns. Rebuild history from scratch.
    const bool recovered = fixed && mode_ == Mode::kSlow && fixed_samples_ >= 3 &&
                           Recent(1) >= 23500000 && Recent(1) <= 35000000 &&
                           std::abs(int64_t(Recent(1)) - int64_t(Recent(2))) <= 1500000 &&
                           std::abs(int64_t(Recent(1)) - int64_t(Recent(3))) <= 1500000;
    if (!recovered && mean_ > (mode_ == Mode::kSlow ? 40000000u : 43000000u)) return Change(Mode::kSlow);
    const bool filling = mode_ == Mode::kFill;
    // At 59 fps there is just one spare tick per second. Leave a dead band
    // at the panel rate so clock rounding alone cannot activate the engine.
    const uint64_t threshold = filling ? native_limit : period_ * (dynamic ? 101 : 106) / 100;
    // Near 59 fps a single wake-up error can hide all of the accumulated
    // drift. Average up to eight overlapping 24-frame spans. Keep the fast
    // response for an exact native clock or a larger drop in game rate.
    if (dynamic && mean_ < period_ * 105 / 100) {
      const bool on_grid = std::all_of(intervals_.begin(), intervals_.end(),
          [threshold](uint64_t dt) { return dt <= threshold; });
      if (on_grid || !base || phase_sum_ <= threshold * phase_times_.size() * phase_samples_)
        return Change(Mode::kNative);
      if (filling) return mode_;
    }
    // A single loading hitch can raise the mean. Require several slower frames to start.
    if (mean_ <= threshold || (!filling && !MixedTicks() && std::count_if(intervals_.begin(), intervals_.end(),
        [threshold](uint64_t dt) { return dt > threshold; }) < 4)) return Change(Mode::kNative);
    return Change(Mode::kFill);
  }

  // Keep one evenly spaced output clock. At 40 fps the successive advances are one,
  // two, one, two ticks. At 30 fps they are two each. Beyond 2x, re-anchor instead of
  // accumulating a debt. Only the middle of a two-tick span is interpolated.
  Plan Schedule(uint64_t now, bool have_previous, bool backlog, bool allow_prediction = false,
                bool single_real_pending = false, bool short_queue = false) {
    const uint64_t previous = issued_;
    issued_ = now;
    const bool dynamic = allow_prediction && period_ <= 17000000;
    // Stay real-first down to 25 fps on a fixed profile. An interpolation
    // would also defer the real until the end of a potentially long queue.
    // The per-pair Usable() guard still rejects any input over 40 ms.
    const bool fixed = dynamic && cap_ && fixed_samples_ >= 3;
    const uint64_t slow_limit = fixed ? 40000000u : predicting_ ? 36500000u : 35000000u;
    const bool prefer_real = dynamic && mean_ <= slow_limit;
    if (!have_previous || !previous || now <= previous || now - previous > kMaxPairNs) {
      alternating_ = 0;
      cursor_ = now + period_;
      ResetPhase();
      if (prefer_real && !backlog) return {0, now, false, 0, true};
      return {};
    }

    // At 30..59 fps there may be many real-only intervals between predictions.
    // Maintain the same order throughout. Keep interpolation at lower refresh
    // rates, for slow games, and when repeated hitches spoil the motion history.
    const uint64_t span = now - previous;
    bool safe_motion = false;
    if (dynamic && Usable(span)) {
      // Do not predict across a hitch. On the next good pair, base the order
      // on the seven or eight usable intervals only. One 62 ms frame at 30 fps
      // otherwise delays re-entry for another seven frames. The fill clock
      // below still sees the original mean, so this cannot add output ticks.
      uint64_t sum = 0;
      unsigned samples = 0;
      for (uint64_t dt : intervals_) {
        if (!Usable(dt)) continue;
        sum += dt;
        ++samples;
      }
      safe_motion = samples >= 7 && sum / samples <= slow_limit;
      // A long load followed by a fast catch-up can poison two of
      // eight samples. Rebuild on two fresh pairs, never across the gap.
      if (!safe_motion && fixed && samples >= 4 && samples < 7 && !blocked_ && !backlog &&
          span >= 23000000 && span <= slow_limit && Recent(2) >= 23000000 && Recent(2) <= slow_limit &&
          std::abs(int64_t(span) - int64_t(Recent(2))) <= 2500000)
        safe_motion = true;
    }
    // A bad motion sample disqualifies the prediction, not the real.
    // Switching to interpolation on every short/long pair could reintroduce
    // a full tick of holding at 55..59 fps even when no extra was needed.
    if (!dynamic || panel_ != period_) alternating_ = 0;
    const bool alternating = dynamic && panel_ == period_ && Alternating(span) &&
                             !backlog && !blocked_ && last_return_ && last_return_ <= 4500000;
    const bool room = alternating && span < 17000000 &&
        std::max(now, fifo_free_) + 2 * period_ <= now + 2 * mean_ - span + 2000000;
    if (room) safe_motion = true;
    bool predict = safe_motion || prefer_real;
    // A previous real-only copy can overlap a fractional interpolation in
    // queue order. Never hand off a new real ahead of that earlier copy.
    if (backlog && single_real_pending && mean_ + kTolerance < 2 * period_) predict = false;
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
    uint64_t ticks = predict && safe_motion ? TickForecast() : 0;
    if (!ticks && alternating) ticks = room ? 2 * period_ : period_;
    // Lock only on observed cadence. At 35 fps the 40 fps profile
    // still needs 25 predictions per second, not one every other real.
    const bool capped = fixed && predict && safe_motion && !ticks && panel_ == period_;
    const bool twice = capped && cap_ == 30 && span >= 30000000 && mean_ + kTolerance >= 2 * period_ &&
                       Recent(2) >= 30000000 && Recent(3) >= 30000000;
    const bool fractional = capped && cap_ == 40 && mean_ >= 24500000 && mean_ <= 25500000 &&
                            Near40(span) && Near40(Recent(2)) && Near40(Recent(3));
    const uint64_t forecast = ticks ? ticks : twice ? 2 * period_ : fractional ? 25000000 :
                              (predict && safe_motion ? Forecast() : mean_);
    const uint64_t extra = std::clamp(forecast, period_, 2 * period_) - period_;
    uint64_t next = cursor_ + period_;
    bool align = predict && phase_locked() && mean_ + kTolerance < 2 * period_;
    bool hitch = span > mean_ + period_ / 2;
#ifndef ZFGL_DECK12_PACING
    if (align && safe_motion && panel_ == period_) {
      // A single jump is not a new cadence yet. Do not slew the fill clock
      // towards the previous cadence on that sample.
      if (std::abs(int64_t(span) - int64_t(Recent(2))) > 4000000) align = false;
      // After a sharp slowdown the eight-frame mean can still describe
      // the faster scene for several frames. Avoid repeatedly losing a
      // confirmed display clock on otherwise usable 30..59 fps pairs.
      // Keep the backlog, drain and next-real FIFO checks below.
      if (hitch && span <= 36000000 && std::all_of(intervals_.begin(), intervals_.end(), Usable) &&
          (span > Recent(2) + 4000000 || span > Recent(3) + 4000000 || span > Recent(4) + 4000000))
        hitch = false;
    }
#endif
    if (ticks || twice) {
      // The current real occupies the first tick. Reserve only the second
      // when the next interval has room. Never pay back a missed slot.
      next = now;
      hitch = false;
    } else if (align) {
      next = phase_.Align(next, period_);
    }
    // Keep the decision independent of changes in GPU time. At a fractional
    // ratio even a small cost change could swap two fills for two empty slots.
    if (next + kTolerance >= now + extra) {
      cursor_ = std::min(next, now + period_);
      // No extra tick is due. Real-only slots use the same low-latency
      // handoff as pairs, but cannot overtake a previously submitted job.
      if (predict) {
        if (backlog) return {};
        const bool early = fractional && phase_locked() && !drain_ && !blocked_ && !queued_ && last_return_ &&
                           last_return_ <= 4500000 && fifo_free_ <= now + period_;
        return {0, now, false, 0, true, false, false, early ? RealFrameClock::kEarly : 0};
      }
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
    if (marginal_ >= 2 && !backlog && !drain_ && !blocked_ &&
        now > last_fill_ && now - last_fill_ < 2 * period_ && mean_ + kTolerance < 2 * period_) {
      marginal_ = 0;
      skip_ = Skip::kCost;
      return Miss(now, Pressure::kNone, predict);
    }
    // A queued frame used up the slot. Consume it once instead of
    // resetting the clock and immediately refilling it on the next pair.
    if (drain_ && predict) {
      skip_ = Skip::kDrain;
      drain_ = false;
      cursor_ = std::max(next, now > kTolerance ? now - kTolerance : now) + period_;
      return {0, now, true, 0, true};
    }
    if (drain_ || (!predict && span < period_) || hitch) {
      skip_ = drain_ ? Skip::kDrain : Skip::kJitter;
      drain_ = false;
      // An intentional gap, or jitter in the game, is not image starvation.
      return Miss(now, Pressure::kNone, predict);
    }
    // Pull an expensive hold forward without moving the next tick forward with it.
    // Moving the clock as well would overfill it at 31-35 fps.
    cursor_ = std::max(next, now > kTolerance ? now - kTolerance : now) + period_;
    if (predict) {
      if (!safe_motion) {
        skip_ = Skip::kMotion;
        return {0, now, true, 0, true};
      }
      // Split only the selected gap. A full tick at 59 fps would leave
      // just 0.28 ms for the next real. Match the motion horizon to the
      // shorter delay instead of extrapolating almost a whole frame.
      // Suppress alternating wake-up jitter. Blend one neighbouring input
      // interval only when it is similar, never across a hitch or a cut.
      const uint64_t prior = intervals_[(index_ + intervals_.size() - 2) % intervals_.size()];
      const bool steady = Usable(prior) && std::max(prior, span) - std::min(prior, span) <= 2500000;
      const uint64_t motion = std::min(period_, steady ? (span + prior) / 4 : span / 2);
      uint64_t delay = motion;
      if (fixed && ticks == 2 * period_) {
        // The confirmed long gap follows the *short* input. Move the
        // send into that gap without extrapolating twice as far.
        delay = period_;
      } else if (twice && steady && span <= 35500000 && prior <= 35500000) {
        const int64_t drift = int64_t(span + prior + Recent(3) + Recent(4)) - 8 * int64_t(period_);
        delay = period_ - std::clamp<int64_t>(drift / 2, 0, 900000);
      } else if (fractional) {
        // Two legs occupy 50 ms. Split only the leg with an extra.
        delay = (50000000 - span) / 2;
      }
      // A burst can leave the FIFO several refreshes behind even with
      // instant GPU completion. Reserve the real first, then check whether
      // an extra would push the next real beyond a full refresh of debt.
      // Consume this clock slot either way. Never repay a dropped prediction.
      const uint64_t after_real = std::max(now, fifo_free_) + panel_;
      const uint64_t next_input = now + std::clamp(forecast, period_, 2 * period_);
      uint64_t margin = panel_ == period_ && mean_ > period_ + 2000000 && !phase_locked() ? 1000000 : 2000000;
      // The second real of a 3:2 pair may have entered while the first
      // prediction was still being retired. Its ordered handoff can shift
      // the FIFO estimate across the following pair boundary. Absorb at
      // most 1/4 tick in total, only for a short, observed handoff and a
      // locked display. Never move the real clock or forgive a drain.
      if (fractional && phase_locked() && !blocked_ && ordered_issue_ == previous &&
          last_return_ && last_return_ <= 4500000)
        margin = std::min(period_ / 4, margin + last_return_);
      // A launch request alone proves nothing. Only absorb sub-ms drift
      // with three regular 30 fps arrivals, fast returns and locked feedback.
      // Keep the actual FIFO debt and never borrow on consecutive frames.
      if (short_queue && twice && phase_locked() && !blocked_ && !queued_ &&
          last_return_ && last_return_ <= 1500000 && now >= margin_retry_ &&
          span <= 34500000 && Recent(2) <= 34500000 && Recent(3) <= 34500000 &&
          after_real > next_input + margin && after_real <= next_input + margin + kTolerance) {
        margin += kTolerance;
        margin_retry_ = now + 8 * period_;
      }
      if (std::max(after_real, now + delay) > next_input + margin) {
        skip_ = Skip::kFifo;
        return {0, now, true, 0, true};
      }
      // When the game needs nearly every other tick, the prediction shares
      // the GPU with the next real frame. Require three near-30 intervals,
      // including a steady pair. Never shorten a search across a hitch.
      const auto near_30 = [](uint64_t dt) { return dt >= 30000000 && dt <= 36000000; };
      const bool continuous = panel_ == period_ && period_ <= 17000000 &&
                              steady && near_30(span) && near_30(prior) && near_30(Recent(3));
      // A small late wake changes the submit time, not the displacement
      // between the two real images. Keep the midpoint for a measured
      // uniform cadence. At 40 with phase feedback the two legs can be
      // deliberately unequal, so preserve their actual motion horizon.
      const auto uniform = [this, span, prior](uint64_t target) {
        const auto near = [target](uint64_t dt) {
          return dt + kTolerance >= target && dt <= target + kTolerance;
        };
        return near(span) && near(prior) && near(Recent(3));
      };
      const bool midpoint = (twice && uniform(2 * period_)) ||
                            (fractional && !phase_locked() && uniform(25000000));
      const uint64_t horizon = (fixed && ticks) || twice ? motion : delay;
      const float ahead = midpoint ? 0.5f : std::min(0.55f, float(horizon) / float(span));
      return {now + delay, now, false, ahead, false, continuous,
              panel_ == period_ && steady && Usable(Recent(3))};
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
  Plan Miss(uint64_t now, Pressure cause = Pressure::kImage, bool direct = false) {
    cursor_ = now;
    ResetPhase();
    predicting_ = direct;
    // A swapchain with no spare image should not keep paying for history copies.
    last_miss_ = cause;
    if (cause != Pressure::kNone) {
      ++unavailable_;
      if (cause != streak_cause_) { streak_cause_ = cause; streak_ = 0; }
      ++streak_;
#ifdef ZFGL_DECK12_PACING
      if (unavailable_ >= 6) Pause(now, cause);
#else
      // Mixed failures remain bounded. A single missing image mixed with
      // a slow present is not six consecutive misses of the same cause.
      if (streak_ >= 6 || unavailable_ >= 8) Pause(now, streak_ >= 6 ? cause : Pressure::kQueue);
#endif
    }
    return {0, direct ? now : 0, true, 0, direct};
  }

  // Earliest available FIFO slot, even without VK_KHR_present_wait.
  // This is a bound from actual sends, not an observed scanout time.
  void Submitted(uint64_t sent) {
    if (mode_ == Mode::kFill && panel_) {
      // Include debt already in flight before a burst of three reals.
      // Bound the recovery even if the compositor discards old frames.
      fifo_free_ = std::min(std::max(sent, fifo_free_) + panel_, sent + 6 * panel_);
    }
  }

  // A FIFO that holds an extra frame can still report a perfect 60 fps. Wait for
  // persistent evidence beyond one tick plus compositor slack, then skip one fill.
  // Back off if a platform has an irreducible presentation delay.
  void Presented(uint64_t sent, uint64_t shown) {
    if (mode_ != Mode::kFill || shown <= sent || (predicting_ && sent < phase_.since)) return;
    if (predicting_ && panel_ == period_ && shown - sent < 3 * period_)
      phase_.Sample(sent, shown, period_);
    if (drain_ || shown < check_queue_) return;
    const uint64_t slack = phase_locked() ? phase_.lead + kTolerance : 4000000;
    const bool late = shown - sent > period_ + slack;
    // At 40 fps an extra frame can obstruct every other real. Count
    // three overruns in six only with a stable fractional 60 Hz cadence.
    const bool window = phase_locked() && mean_ + kTolerance < 2 * period_;
    phase_.overruns = window ? ((phase_.overruns << 1) | unsigned(late)) & 63u : 0;
    if (!late) {
      queued_ = 0;
      // A lone fast confirmation after a drain does not prove that the
      // compositor's baseline latency dropped. Require a stable recovery.
      if (cap_ != 30 || !phase_locked()) steady_drains_ = 0;
      else steady_drains_ = std::min(4u, steady_drains_ + 1);
      if (!steady_drains_ || steady_drains_ >= 4) drain_backoff_ = kRetryNs / 2;
    } else if (++queued_ >= 3 || std::popcount(phase_.overruns) >= 3) {
      steady_drains_ = 0;
      phase_.overruns = 0;
      // On persistent overruns allow for a longer compositor pipeline.
      if (phase_locked()) {
        phase_.raised = true;
        phase_.lead = std::min<uint64_t>(phase_.lead + 1000000, 9500000);
      }
      queued_ = 0;
      drain_ = true;
      check_queue_ = shown + drain_backoff_;
      drain_backoff_ = std::min(8 * kRetryNs, 2 * drain_backoff_);
    } else steady_drains_ = 0;
  }

  // Presentation can block in a compositor or external limiter even when GPU
  // completion is fast and present_wait is unavailable. Time real jobs through
  // the driver return. Three breaches of the two-tick budget warrant a pause.
  void Returned(uint64_t issue, uint64_t returned, bool ordered = false) {
    if (mode_ != Mode::kFill || returned <= issue || returned < retry_) return;
    last_return_ = returned - issue;
    ordered_issue_ = ordered ? issue : 0;
    if (returned - issue <= 2 * period_ + 4000000) blocked_ = 0;
    else if (++blocked_ >= 3) Pause(returned, Pressure::kDisplay);
  }

  // The fence includes the game, driver queue and CPU wake-up. Only the GPU
  // timestamps isolate the work of the generator. If they are unavailable
  // keep the conservative budget. Independently bound end-to-end backlog.
  void Complete(uint64_t issue, uint64_t done, uint64_t gpu_ns = 0, bool reduced_flow = false) {
    if (mode_ != Mode::kFill || done <= issue || issue < retry_) return;
    streak_ = unavailable_ = 0;
    const uint64_t elapsed = done - issue;
    const uint64_t work = gpu_ns ? gpu_ns : elapsed;
    cost_ = (3 * cost_ + std::min(work, period_ / 2)) / 4;
    const bool stuck = elapsed >= 2 * period_ + 4000000;
    // Isolated interpolations can cost slightly over a display tick and
    // still finish well before the next game frame. Require real headroom
    // and keep the stricter one-tick budget for continuous 30 -> 60.
    const uint64_t latest = intervals_[(index_ + intervals_.size() - 1) % intervals_.size()];
    const bool fractional = mean_ + kTolerance < 2 * period_;
    const bool room = gpu_ns && gpu_ns <= elapsed && (!predicting_ || fractional) && !blocked_ &&
        work < 5 * period_ / 4 && elapsed + 2000000 < std::min(mean_, latest);
    const bool reduced_room = reduced_flow && room && fractional;
    // Two delayed display confirmations on a marginal reduced pass call
    // for an earlier drain, not a second GPU cooldown for the same frames.
    // Blocking presents and late GPU completion retain their own limits.
    if (reduced_room && work >= period_ && queued_ >= 2) {
      queued_ = 0;
      drain_ = true;
    }
    const uint64_t isolated_limit = 3 * period_ / 2 + (cap_ == 40 ? 250000 : 0);
    const bool spare = (reduced_room || (room && !drain_ && !queued_ && mean_ <= isolated_limit)) &&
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
      const bool mild = predicting_ && panel_ == period_ && expensive_ >= 3 &&
                        !stuck && !drain_ && !queued_ && !blocked_ && gpu_ns <= elapsed &&
                        gpu_ns < period_ * 117 / 100 && elapsed + 2500000 < std::min(mean_, latest);
      Pause(done, expensive_ >= 3 ? Pressure::kGpu : Pressure::kQueue, mild);
    }
  }

 private:
  // A present_wait completion includes wake-up jitter. Learn the phase only
  // from a run of confirmations on the output grid. Keep the game thread
  // independent of feedback, including when the compositor stops reporting.
  struct DisplayPhase {
    static constexpr uint64_t kDefaultLead = 4500000;
    uint64_t since = 0;
    uint64_t anchor = 0;
    uint64_t lead = kDefaultLead;  // allowance for render, copy and compositor
    uint64_t best = kDefaultLead;
    bool raised = false;
    unsigned matches = 0;
    unsigned overruns = 0;

    void Sample(uint64_t sent, uint64_t shown, uint64_t period) {
      if (shown <= anchor) return;
      const uint64_t delta = shown - anchor;
      const uint64_t ticks = (delta + period / 2) / period;
      const int64_t error = int64_t(delta) - int64_t(ticks * period);
      if (anchor && ticks >= 1 && ticks <= 4 && std::abs(error) <= 1200000) {
        matches = std::min(matches + 1, 4u);
        anchor = uint64_t(int64_t(shown) - 3 * error / 4);
        // A short send-to-display interval bounds compositor work from above.
        // Require two distinct fast confirmations on the locked clock. Keep
        // 1.25 ms of headroom and never undo a queue-pressure correction.
        if (matches == 4 && !raised) {
          const uint64_t sample = std::max<uint64_t>(2500000, shown - sent + 1250000);
          lead = std::min(lead, std::max(sample, best));
          best = std::min(best, sample);
        }
      } else {
        anchor = shown;
        matches = overruns = 0;
        if (!raised) best = lead = kDefaultLead;
      }
    }

    // Align the fill decision with the nearest latch, including its tolerance.
    // Slew by at most 0.4 ms per input. Never change the real's deadline.
    uint64_t Align(uint64_t next, uint64_t period) const {
      const uint64_t phase = (anchor % period + period - lead - kTolerance) % period;
      const uint64_t wrapped = (phase + period + period / 2 - next % period) % period;
      const int64_t error = int64_t(wrapped) - int64_t(period / 2);
      return uint64_t(int64_t(next) + std::clamp<int64_t>(error, -400000, 400000));
    }
  } phase_;

  uint64_t Recent(size_t age) const {
    return intervals_[(index_ + intervals_.size() - age) % intervals_.size()];
  }

  static bool Near40(uint64_t dt) { return dt >= 22000000 && dt <= 28000000; }

  // Least-squares slope of the last eight usable intervals. Centred
  // indices doubled are -7,-5,...,+7. Dividing by 84 recovers ns/frame.
  // The next interval is 4.5 steps beyond their midpoint. This changes
  // the fill decision only, never the handoff time of a real frame.
  uint64_t Forecast() const {
    static_assert(std::tuple_size_v<decltype(intervals_)> == 8);
    if (panel_ == period_ && std::all_of(intervals_.begin(), intervals_.end(), Usable)) {
      // Fit only uninterrupted ramps. For a step with no feedback keep
      // the conservative three-frame estimate until the old samples expire.
      for (int i = 1; i < 8; ++i) {
        if (std::abs(int64_t(Recent(i)) - int64_t(Recent(i + 1))) <= 4000000) continue;
        if (!phase_locked()) return ShortForecast();
#ifndef ZFGL_DECK12_PACING
        // Reserve less work immediately on a speedup. For a slowdown,
        // expand the budget by at most one step until a second interval
        // confirms it. This never changes the real frame's deadline.
        if (i == 1) return std::min(Recent(1), mean_ + 4000000);
#endif
        uint64_t sum = 0;
        for (int k = 1; k <= i; ++k) sum += Recent(k);
        return sum / i;
      }
      int64_t weighted = 0;
      for (int i = 1; i <= 4; ++i)
        weighted += (9 - 2 * i) * (int64_t(Recent(i)) - int64_t(Recent(9 - i)));
      const int64_t slope = weighted / 84;
      if (std::abs(slope) <= 150000) {
        // Around a steady cadence a late wake often shortens the next
        // interval. Only compensate a small reversal around the mean.
        const int64_t error = int64_t(Recent(1)) - int64_t(mean_);
        const int64_t prev = int64_t(Recent(2)) - int64_t(mean_);
        if ((error < 0) != (prev < 0) && std::abs(error) >= 400000 && std::abs(error) <= 1500000)
          return uint64_t(int64_t(mean_) - error / 2);
        return mean_;
      }
      // Without display feedback add work conservatively on a slowdown.
      const int64_t delta = slope * (slope > 0 && !phase_locked() ? 3 : 9) / 2;
      return uint64_t(int64_t(mean_) + std::clamp<int64_t>(delta, -4000000, 4000000));
    }
    return ShortForecast();
  }

  uint64_t ShortForecast() const {
    if (!Usable(Recent(2)) || !Usable(Recent(3))) return mean_;
    const uint64_t fast = (Recent(1) + Recent(2) + Recent(3)) / 3;
    const int64_t change = int64_t(fast) - int64_t(mean_);
    if (std::abs(change) <= 900000) return mean_;
    const int64_t correction = phase_locked() || panel_ < period_ ? 3 * change / 2 : std::min<int64_t>(2 * change, 0);
    return uint64_t(int64_t(mean_) + std::clamp<int64_t>(correction, -4000000, 4000000));
  }

  // A game running at a fraction of the panel rate can arrive at
  // alternating one- and two-refresh intervals. Keep two 64-bit windows
  // in a bit mask. An off-grid interval immediately invalidates this clock.
  void RecordTicks(uint64_t elapsed, bool enabled) {
    const bool two = elapsed > period_ + period_ / 2;
    const uint64_t expected = (1 + unsigned(two)) * period_;
    if (!enabled || !Usable(elapsed) ||
        std::max(expected, elapsed) - std::min(expected, elapsed) > 2400000) {
      older_ticks_ = tick_history_ = tick_count_ = 0;
      return;
    }
    older_ticks_ = older_ticks_ << 1 | (tick_history_ >> 63);
    tick_history_ = tick_history_ << 1 | uint64_t(two);
    tick_count_ = std::min(128u, tick_count_ + 1);
  }

  bool MixedTicks() const {
    if (tick_count_ < 8) return false;
    const int slow = std::popcount(tick_history_ & 255u);
    // A 14/35 ms cadence resembles one/two ticks individually but drifts
    // by 4 ms every eight frames. Do not run a faster clock than the panel.
    const uint64_t expected = (8 + slow) * period_;
    return slow <= 6 && std::max(sum_, expected) - std::min(sum_, expected) <= 2400000 &&
           (slow >= 2 || (tick_count_ >= 10 && slow && std::popcount(tick_history_ & 1023u) >= 2));
  }

  // Find an earlier sequence ending in the same pattern. Only predict
  // a slot after at least four matching intervals of both lengths.
  uint64_t TickForecast() const {
    if (!MixedTicks()) return 0;
    unsigned best = 3;
    uint64_t forecast = 0;
    for (unsigned shift = 2; shift < 64 && shift + best < tick_count_ && best < 64; ++shift) {
      const uint64_t diff = tick_history_ ^ ((tick_history_ >> shift) | (older_ticks_ << (64 - shift)));
      const unsigned match = std::min(tick_count_ - shift, unsigned(std::countr_zero(diff)));
      if (match <= best) continue;
      const uint64_t mask = UINT64_MAX >> (64 - match);
      if (!(tick_history_ & mask) || !(~tick_history_ & mask)) continue;
      best = match;
      forecast = ((tick_history_ >> (shift - 1)) & 1) ? 2 * period_ : period_;
    }
    return forecast;
  }

  // A game can alternate off the panel grid, e.g. 13/37 ms. In that
  // case there is room AFTER the short arrival, not the long one.
  // Count consecutive transitions and reject a single catch-up burst.
  bool Alternating(uint64_t span) {
    const auto fast = [](uint64_t dt) { return dt >= 10000000 && dt < 17000000; };
    const auto slow = [](uint64_t dt) { return dt >= 33000000 && dt <= 42500000; };
    const auto prior = Recent(2);
    const bool matched = span == Recent(1) &&
        ((fast(span) && slow(prior)) || (slow(span) && fast(prior)));
    alternating_ = matched ? std::min(40u, alternating_ + 1) : 0;
    if (alternating_ < 40 || mean_ < 24750000 || mean_ > 27000000) return false;
    for (size_t i = 1; i <= intervals_.size(); i += 2) {
      if (std::abs(int64_t(Recent(i) + Recent(i + 1)) - int64_t(2 * mean_)) > 3500000) return false;
    }
    return true;
  }

  static bool Usable(uint64_t dt) { return dt >= 13500000 && dt <= 40000000; }

  void Pause(uint64_t now, Pressure cause, bool mild = false) {
    if (now < retry_) return;
    clear_ = 0;
    queue_probe_ = cause == Pressure::kQueue && cap_ && backoff_ == kRetryNs &&
                   !blocked_ && !expensive_ ? now + 150000000 : 0;
    pressure_ = cause;
    retry_ = now + backoff_;
    backoff_ = std::min(8 * kRetryNs, 2 * backoff_);
    probe_left_ = 0;
#ifndef ZFGL_DECK12_PACING
    if (mild && probe_until_ >= now + 500000000) {
      // Repeated pressure on a failed probe: finish the original cooldown.
      // Never shorten a hard failure or a queue/display pause.
      retry_ = probe_until_;
    } else if (mild && now >= next_probe_) {
      // A probe is not a full cooldown. Charge the normal first pause
      // only if it fails. Otherwise a one-second spike can cost two.
      backoff_ = retry_ - now;
      // Skip one fill for a small overrun, up to three for a larger one.
      probe_left_ = mean_ >= 30000000 ? 2 : 4;
      next_probe_ = now + 3000000000ull;
    }
    probe_until_ = 0;
#else
    (void)mild;
#endif
    streak_ = 0;
    slow_ = expensive_ = marginal_ = good_ = blocked_ = unavailable_ = 0;
  }

  void ResetPhase() {
    phase_ = {last_};
    steady_drains_ = 0;
    advance_ = 0;
    predicting_ = false;
    slack_.fill(0);
  }

  Mode Change(Mode next) {
    if (next != mode_) {
      mode_ = next;
      alternating_ = 0;
      issued_ = cursor_ = last_fill_ = fifo_free_ = last_return_ = 0;
      ResetPhase();
      drain_ = false;
      streak_ = 0;
      queued_ = blocked_ = slow_ = expensive_ = marginal_ = unavailable_ = 0;
    }
    return mode_;
  }

  static constexpr uint64_t kRetryNs = 1000000000;
  static constexpr uint64_t kTolerance = 750000;
  Skip skip_ = Skip::kNone;
  uint64_t queue_probe_ = 0, margin_retry_ = 0;
  unsigned clear_ = 0, steady_drains_ = 0;
  unsigned cap_ = 0, fixed_samples_ = 0, leaving_cap_ = 0;
  Mode mode_ = Mode::kNative;
  Pressure pressure_ = Pressure::kNone;
  std::array<uint64_t, 8> intervals_{};
  size_t index_ = 0, count_ = 0;
  uint64_t older_ticks_ = 0, tick_history_ = 0;
  unsigned tick_count_ = 0, alternating_ = 0;
  uint64_t last_ = 0, sum_ = 0, mean_ = 0, period_ = 0;
  uint64_t issued_ = 0, ordered_issue_ = 0, cursor_ = 0, last_fill_ = 0, cost_ = kInitialCostNs;
  uint64_t panel_ = 0, fifo_free_ = 0, last_return_ = 0;
  std::array<uint64_t, 6> slack_{};
  size_t slack_index_ = 0;
  uint64_t advance_ = 0;
  unsigned probe_left_ = 0, streak_ = 0;
  Pressure last_miss_ = Pressure::kNone, streak_cause_ = Pressure::kNone;
  uint64_t next_probe_ = 0, probe_until_ = 0;
  uint64_t retry_ = 0, backoff_ = kRetryNs;
  uint32_t slow_ = 0, expensive_ = 0, marginal_ = 0, good_ = 0, blocked_ = 0, unavailable_ = 0;
  uint64_t check_queue_ = 0, drain_backoff_ = kRetryNs / 2;
  uint32_t queued_ = 0;
  std::array<uint64_t, 24> phase_times_{};
  decltype(intervals_) phase_spans_{};
  uint64_t phase_sum_ = 0;
  size_t phase_samples_ = 0;
  size_t phase_index_ = 0;
  bool drain_ = false, predicting_ = false;
};

}  // namespace zfgl
