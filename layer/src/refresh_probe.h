// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace zfgl {

// Finds the display's refresh from the times at which it showed frames, for when the system does not say it or says it wrong.
//
// A frame is always shown on a vsync, so the times fall on the grid of the refresh. They also fall on the grids of its multiples:
// the answer is the slowest rate that fits. For that the frames must not follow a grid of their own, such as a game's 30 fps:
// while this runs, the host presents each frame after a random wait of up to kMostDelayNs.
class RefreshProbe {
 public:
  static constexpr size_t kSamples = 40;
  static constexpr uint64_t kWindowNs = 3000000000ull;  // older times are dropped: over a long one, a small error adds up
  static constexpr uint64_t kGiveUpNs = 6000000000ull;
  static constexpr uint64_t kMostDelayNs = 20000000ull;
  static constexpr double kFit = 0.7;  // 1 = all on the grid; random times give about 1 / sqrt(kSamples)
  static constexpr double kNearBest = 0.93;

  void Start(uint64_t now) {
    start_ns_ = now;
    times_.clear();
    active_ = true;
  }
  void Stop() { active_ = false; }
  bool active() const { return active_; }
  bool Expired(uint64_t now) const { return active_ && now > start_ns_ + kGiveUpNs; }

  uint64_t NextDelayNs() {
    random_ = random_ * 6364136223846793005ull + 1442695040888963407ull;
    return (random_ >> 33) % kMostDelayNs;
  }

  // Gives true once there are enough times to call Solve() with.
  bool Observe(uint64_t shown_ns) {
    if (!active_) return false;
    if (!times_.empty() && shown_ns <= times_.back()) return false;
    times_.push_back(shown_ns);
    const auto fresh = std::find_if(times_.begin(), times_.end(), [&](uint64_t t) { return t + kWindowNs >= shown_ns; });
    times_.erase(times_.begin(), fresh);
    return times_.size() >= kSamples;
  }
  const std::vector<uint64_t>& times() const { return times_; }

  // The refresh in Hz, or 0 when the times fit none.
  static double Solve(const std::vector<uint64_t>& times) {
    constexpr double kLeast = 24, kStep = 0.1;
    std::vector<double> fits(2260);  // to 250 Hz
    for (size_t i = 0; i < fits.size(); ++i) fits[i] = Fit(times, kLeast + double(i) * kStep);
    const double best = *std::max_element(fits.begin(), fits.end());
    if (best < kFit) return 0;
    // A slow game adds fainter peaks on both sides of the refresh, its own rate apart: only a fit about as good as the best counts.
    size_t at = 0;
    while (fits[at] < best * kNearBest) ++at;
    while (at + 1 < fits.size() && fits[at + 1] > fits[at]) ++at;
    const double found = kLeast + double(at) * kStep;
    // Panels run at whole rates, or a thousandth below them. The pacing follows the rest.
    return std::abs(found - std::round(found)) <= 0.35 ? std::round(found) : found;
  }

  static double Fit(const std::vector<uint64_t>& times, double hz) {
    double x = 0, y = 0;
    for (const uint64_t t : times) {
      const double angle = double(t - times.front()) * 1e-9 * hz * 6.283185307179586;
      x += std::cos(angle);
      y += std::sin(angle);
    }
    return times.empty() ? 0 : std::hypot(x, y) / double(times.size());
  }

 private:
  bool active_ = false;
  uint64_t start_ns_ = 0, random_ = 0x9e3779b97f4a7c15ull;
  std::vector<uint64_t> times_;
};

// Finds the decimals of a refresh that is already about right, from the times at which the display showed frames while playing.
// Over several seconds the grid that fits them is narrow, and times read late, as when the system is busy, do not move it.
class RefreshTrim {
 public:
  static constexpr uint64_t kStretchNs = 8000000000ull;
  static constexpr uint64_t kMostGapNs = 1000000000ull;
  static constexpr size_t kLeast = 100, kMost = 256;  // times in a stretch, and how many of them are used
  static constexpr double kMostOff = 0.01;            // more is another rate, not decimals
  static constexpr double kFit = 0.4;       // many more times than in the probe, and few rates to choose from; random ones give 0.2
  static constexpr double kWorthIt = 0.0005;
  static constexpr uint32_t kMean = 8;  // the answer is the mean of about this many stretches

  void Reset() { times_.clear(); }
  // The display changed to another rate.
  void Forget() {
    Reset();
    stretches_ = 0;
  }

  // Gives true once there are enough times to call Take() and Solve() with.
  bool Observe(uint64_t shown_ns) {
    if (!times_.empty() && (shown_ns <= times_.back() || shown_ns - times_.back() > kMostGapNs)) times_.clear();
    times_.push_back(shown_ns);
    if (shown_ns - times_.front() < kStretchNs) return false;
    if (times_.size() >= kLeast) return true;
    times_.clear();
    return false;
  }
  std::vector<uint64_t> Take() { return std::exchange(times_, {}); }

  // The rate within kMostOff of `hz` that the times fit, or 0.
  static double Solve(const std::vector<uint64_t>& all, double hz) {
    std::vector<uint64_t> times;
    const size_t each = (all.size() + kMost - 1) / kMost;
    for (size_t i = 0; i < all.size(); i += each) times.push_back(all[i]);
    double best = 0, found = 0;
    const auto look = [&](double middle, double around, double step) {
      for (double at = middle - around; at <= middle + around; at += step) {
        if (const double fit = RefreshProbe::Fit(times, at); fit > best) best = fit, found = at;
      }
    };
    // The peak is about 1 / 8 s wide.
    look(hz, hz * kMostOff, 0.03);
    look(found, 0.03, 0.003);
    return best >= kFit && std::abs(found - hz) < kMostOff * hz ? found : 0;
  }

  // What Solve() gave. Returns the rate to go on with when it is worth a change of `hz`, or 0.
  double Accept(double found, double hz) {
    if (found <= 0) return 0;
    stretches_ = std::min(stretches_ + 1, kMean);
    mean_ = stretches_ == 1 ? found : mean_ + (found - mean_) / stretches_;
    return std::abs(mean_ - hz) > kWorthIt * hz ? mean_ : 0;
  }

 private:
  std::vector<uint64_t> times_;
  uint32_t stretches_ = 0;
  double mean_ = 0;
};

}  // namespace zfgl
