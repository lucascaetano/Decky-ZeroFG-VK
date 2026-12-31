// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace zfgl {

// Additional counters are separate from the stable schema-4 cadence payload.
struct DeckDetail {
  uint32_t drain = 0, fifo = 0, motion = 0, jitter = 0, cost = 0, probe = 0;
  uint32_t inline_late = 0, predictions = 0, prepare_us = 0, completion_us = 0;
  uint32_t real_extra = 0, extra_real = 0, real_extra_us = 0, extra_real_us = 0;
  uint32_t real_extra_long = 0, extra_real_long = 0;
};

// All counters describe completed decisions. A reserved image that crosses
// a status boundary is accounted for once, when presented or abandoned.
struct DeckWindow {
  DeckDetail detail;
  uint32_t planned = 0, attempted = 0, sent = 0, repeats = 0;
  uint32_t lost_image = 0, lost_queue = 0, lost_driver = 0, lost_history = 0, intentional = 0;
  uint32_t no_extra = 0, busy_reals = 0, gpu_reals = 0, warming = 0;
  uint32_t useful = 0, gaps = 0, over25 = 0, over33 = 0, run = 0;
  uint32_t gap_p95_us = 0, gap_p99_us = 0, max_gap_us = 0;
  uint32_t menu_ms = 0, busy_ms = 0, game_ms = 0, build_ms = 0;
  uint32_t first_extra_ms = 0, recovery_ms = 0, recoveries = 0;
  uint32_t two = 0, three = 0, four = 0, cold = 0;
  // Full grid continuous, full spaced, reduced continuous, reduced spaced.
  std::array<uint32_t, 4> gpu_count{}, gpu_mean_us{};

  enum class Outcome { kSent, kRepeat, kImage, kQueue, kDriver, kHistory, kIntentional };
  void Finish(Outcome result, bool acquired_or_attempted) {
    ++planned;
    attempted += acquired_or_attempted;
    switch (result) {
      case Outcome::kSent: ++sent; break;
      case Outcome::kRepeat: ++repeats; break;
      case Outcome::kImage: ++lost_image; break;
      case Outcome::kQueue: ++lost_queue; break;
      case Outcome::kDriver: ++lost_driver; break;
      case Outcome::kHistory: ++lost_history; break;
      case Outcome::kIntentional: ++intentional; break;
    }
  }
};

// Owned by the swapchain. No event log, readback or allocation per frame.
// One 0.25 ms bin per bucket up to 128 ms. Also keep the actual maximum.
class DeckCadence {
 public:
  DeckWindow window;
  void State(uint64_t now, bool menu, bool busy, bool gpu) {
    // Motion history expires at 100 ms, but those hitches must still
    // be visible in the cadence report. Exclude long suspensions only.
    if (frame_ && now > frame_ && now - frame_ <= 1000000000) {
      const auto dt = now - frame_;
      if (menu_) excluded_ += dt;
      else {
        game_ += dt;
        if (busy_) paused_ += dt;
      }
    } else {
      last_ = 0;
      streak_ = 0;
      recovering_ = busy_ = false;
    }
    if (menu || menu_) {
      last_ = 0;
      streak_ = 0;
      recovering_ = false;
    } else if (busy) {
      ++window.busy_reals;
      window.gpu_reals += gpu;
      recovering_ = false;
    } else if (busy_) {
      recovering_ = true;
      resumed_ = bucket_ = now;
      bucket_count_ = good_ = 0;
      first_ = true;
    }
    menu_ = menu;
    busy_ = busy;
    frame_ = now;
  }

  void Sent(uint64_t now, bool extra) {
    if (menu_) return;
    ++window.useful;
    if (last_ && now > last_) {
      const uint64_t dt = now - last_;
      const uint32_t us = uint32_t(std::min<uint64_t>(dt / 1000, 10000000));
      ++histogram_[std::min<size_t>(histogram_.size() - 1, (us + 249) / 250)];
      ++window.gaps;
      window.over25 += dt > 25000000;
      window.over33 += dt > 33333333;
      auto& d = window.detail;
      if (extra && !previous_extra_) {
        ++d.real_extra;
        d.real_extra_us += us;
        d.real_extra_long += dt > 25000000;
      } else if (!extra && previous_extra_) {
        ++d.extra_real;
        d.extra_real_us += us;
        d.extra_real_long += dt > 25000000;
      }
      window.max_gap_us = std::max(window.max_gap_us, us);
      streak_ = dt > 25000000 ? streak_ + 1 : 0;
      window.run = std::max(window.run, streak_);
    }
    previous_extra_ = extra;
    last_ = now;
    if (!recovering_ || now < resumed_) return;
    if (now - resumed_ > 10000000000ull) { recovering_ = false; return; }
    if (first_ && extra) {
      window.first_extra_ms = uint32_t((now - resumed_) / 1000000);
      first_ = false;
    }
    while (now >= bucket_ + 250000000) {
      bucket_ += 250000000;
      good_ = bucket_count_ >= 14 ? good_ + 1 : 0;
      bucket_count_ = 0;
      if (good_ == 3) {
        window.recovery_ms = uint32_t((bucket_ - resumed_) / 1000000);
        ++window.recoveries;
        recovering_ = false;
        return;
      }
    }
    ++bucket_count_;
  }

  void Work(uint64_t gpu, bool reduced, bool continuous) {
    if (!gpu || gpu > 1000000000ull) return;
    const size_t index = 2 * size_t(reduced) + !continuous;
    ++window.gpu_count[index];
    sums_[index] += gpu;
  }

  DeckWindow Take() {
    unsigned n = 0;
    for (unsigned i = 0; i < histogram_.size(); ++i) {
      if (!histogram_[i]) continue;
      n += histogram_[i];
      auto us = i + 1 == histogram_.size() ? window.max_gap_us : 250 * i;
      if (n * 100 >= window.gaps * 95 && !window.gap_p95_us) window.gap_p95_us = us;
      if (n * 100 >= window.gaps * 99) { window.gap_p99_us = us; break; }
    }
    window.menu_ms = uint32_t(excluded_ / 1000000);
    window.busy_ms = uint32_t(paused_ / 1000000);
    window.game_ms = uint32_t(game_ / 1000000);
    for (size_t i = 0; i < sums_.size(); ++i)
      if (window.gpu_count[i]) window.gpu_mean_us[i] = uint32_t(sums_[i] / window.gpu_count[i] / 1000);
    DeckWindow result = window;
    window = {};
    histogram_ = {};
    sums_ = {};
    excluded_ = game_ = paused_ = 0;
    return result;
  }

 private:
  bool previous_extra_ = false;
  std::array<uint32_t, 513> histogram_{};
  std::array<uint64_t, 4> sums_{};
  uint64_t last_ = 0, frame_ = 0, resumed_ = 0, bucket_ = 0;
  uint64_t excluded_ = 0, paused_ = 0, game_ = 0;
  bool menu_ = false, busy_ = false, recovering_ = false, first_ = false;
  unsigned streak_ = 0, bucket_count_ = 0, good_ = 0;
};

}  // namespace zfgl
