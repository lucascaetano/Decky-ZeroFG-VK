// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace zfgl {

// Automatic mode: picks how many frames the game renders and how many are shown for each.
//
// Every mode fills the screen evenly, from the one with the most real frames (none generated) to the one that asks least of the
// game. A mode the game does not hold is left for one it does. Whether a better one would hold can't be known from a capped
// game, as the GPU slows its clocks when there is little to do: it is tried, briefly, and after each failure more rarely.
class AutoTuner {
 public:
  struct Mode {
    double cap = 0;           // limit on the game's frames, 0 = none
    uint32_t multiplier = 2;  // 1 = nothing is generated
  };

  static constexpr uint64_t kWindowNs = 1000000000ull;
  static constexpr uint64_t kSettleNs = 300000000ull;     // left out after a change
  static constexpr uint64_t kStallNs = 100000000ull;      // a longer gap is a load or a pause, and says nothing
  static constexpr uint64_t kFirstWaitNs = 10000000000ull, kMostWaitNs = 600000000000ull;
  // For the mode without generated frames. Its trials are the ones that show, as the frames on the screen halve, and a game that
  // is far from the refresh now is far from it in a while.
  static constexpr uint64_t kNativeWaitNs = 60000000000ull;
  static constexpr uint64_t kProvenNs = 120000000000ull;  // a mode held for this long starts afresh when it fails
  static constexpr uint32_t kBadWindows = 2, kGoodWindows = 3;
  static constexpr double kHeld = 0.95, kHeldNative = 0.97, kMostSkipped = 0.5;
  static constexpr double kLeastFps = 23.5;

  static std::vector<Mode> Modes(double refresh_hz, bool saver = false) {
    std::vector<Mode> modes = {{0, 1}, {refresh_hz / 2, 2}};
    for (uint32_t n = 3; n <= 4 && refresh_hz / n >= kLeastFps; ++n) modes.push_back({refresh_hz / n, n});
    // For the battery only the last one that fills the screen, however much more the game could do.
    if (saver) {
      modes = {modes.back()};
      if (modes[0].multiplier > 2) modes.push_back({modes[0].cap, 2});
      return modes;
    }
    // Three generated frames take their GPU time too: the same limit with one, for a game that is slower than that.
    if (modes.back().multiplier == 4) modes.push_back({refresh_hz / 4, 2});
    return modes;
  }

  const Mode& mode() const { return modes_[level_]; }
  double fps() const { return fps_; }  // the game's, in the last window

  // One real frame, presented at `now` (after the wait for the limit), with the generated frames its pair had to leave out.
  // Gives true when mode() changed.
  bool Observe(uint64_t now, double refresh_hz, uint32_t skipped, bool saver = false) {
    if (refresh_hz <= 0) refresh_hz = 60;
    if (saver != saver_) {
      saver_ = saver;
      refresh_hz_ = 0;
    }
    if (refresh_hz != refresh_hz_) {
      const bool decimals = std::abs(refresh_hz - refresh_hz_) < 0.01 * refresh_hz;
      const size_t before = modes_.size();
      refresh_hz_ = refresh_hz;
      modes_ = Modes(refresh_hz, saver);
      if (decimals && modes_.size() == before) return Observe(now, refresh_hz, skipped);  // the same modes, better measured
      tries_.assign(modes_.size(), {now + kFirstWaitNs, kFirstWaitNs});
      if (!saver) tries_[0].wait_ns = kNativeWaitNs;
      Enter(saver ? 0 : 1, now, false);
      last_ns_ = now;
      return true;
    }
    const uint64_t interval = now > last_ns_ ? now - last_ns_ : 0;
    last_ns_ = now;
    if (now < settled_ns_ || interval > kStallNs) return false;
    window_ns_ += interval;
    ++frames_;
    skipped_ += skipped;
    if (window_ns_ < kWindowNs) return false;

    fps_ = double(frames_) * 1e9 / double(window_ns_);
    const Mode& mode = modes_[level_];
    const bool native = mode.multiplier == 1;
    const double wanted = native ? refresh_hz_ * kHeldNative : mode.cap * kHeld;
    const bool full = !native && skipped_ > kMostSkipped * double(frames_) * (mode.multiplier - 1);
    const bool held = fps_ >= wanted && !full;
    ClearWindow();

    if (held) {
      bad_ = 0;
      if (trial_) {
        if (++good_ < kGoodWindows) return false;
        trial_ = false;
        // It holds, but the next one up has to wait for its turn: one step at a time.
        if (level_) tries_[level_ - 1].next_ns = std::max(tries_[level_ - 1].next_ns, now + kFirstWaitNs);
      }
      if (now - entered_ns_ > kProvenNs) tries_[level_].wait_ns = native ? kNativeWaitNs : kFirstWaitNs;
      if (!level_ || now < tries_[level_ - 1].next_ns) return false;
      Enter(level_ - 1, now, true);
      return true;
    }
    if (level_ + 1 == modes_.size() || (!trial_ && ++bad_ < kBadWindows)) return false;
    Try& failed = tries_[level_];
    failed.next_ns = now + failed.wait_ns;
    failed.wait_ns = std::min(failed.wait_ns * 2, kMostWaitNs);
    size_t next = level_ + 1;
    if (!trial_) {
      while (next + 1 < modes_.size() && modes_[next].cap > fps_ * 1.02) ++next;
      // One mode at a time on the way back too.
      for (size_t i = level_ + 1; i < next; ++i) tries_[i].next_ns = now + kFirstWaitNs;
    }
    Enter(next, now, false);
    return true;
  }

 private:
  struct Try {
    uint64_t next_ns = 0, wait_ns = kFirstWaitNs;
  };

  void Enter(size_t level, uint64_t now, bool trial) {
    level_ = level;
    trial_ = trial;
    entered_ns_ = now;
    settled_ns_ = now + kSettleNs;
    good_ = bad_ = 0;
    ClearWindow();
  }
  void ClearWindow() {
    window_ns_ = 0;
    frames_ = skipped_ = 0;
  }

  double refresh_hz_ = 0, fps_ = 0;
  std::vector<Mode> modes_ = Modes(60);
  std::vector<Try> tries_;
  size_t level_ = 1;
  bool trial_ = false, saver_ = false;
  uint32_t good_ = 0, bad_ = 0, frames_ = 0, skipped_ = 0;
  uint64_t last_ns_ = 0, entered_ns_ = 0, settled_ns_ = 0, window_ns_ = 0;
};

}  // namespace zfgl
