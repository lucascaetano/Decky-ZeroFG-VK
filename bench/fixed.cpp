// SPDX-License-Identifier: Apache-2.0
// C++20. Build this same file with -I pointing to either release's layer/src.
// A replay of the scheduler, not Vulkan. No image is copied or counted twice.
#include <deck_pacer.h>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include <vector>

using zfgl::DeckPacer;
constexpr uint64_t ms = 1000000, second = 1000 * ms, tick = 16666667;
constexpr unsigned seconds = 60, phases = 16;
struct Event { uint64_t sent, shown; };

// Detect the .15 interfaces so a default build cannot silently exercise
// the uncapped path. No changes to the control headers are required.
template<class Pacer>
static auto Observe(Pacer& p, uint64_t now, unsigned cap) {
  if constexpr (requires { p.Observe(now, 60, true, cap); }) return p.Observe(now, 60, true, cap);
  else return p.Observe(now, 60, true);
}

template<class Clock, class Plan>
static auto Deadline(Clock& c, uint64_t now, unsigned cap, const Plan& plan) {
  if constexpr (requires { c.Deadline(now, cap, plan.advance); }) return c.Deadline(now, cap, plan.advance);
  else return c.Deadline(now, cap);
}

struct Stats {
  unsigned real = 0, predicted = 0, interpolated = 0, held = 0, missed = 0, busy = 0;
  unsigned good = 0, over25 = 0, over33 = 0, vacant = 0, replaced_real = 0, replaced_extra = 0;
  double squared = 0;
  std::vector<uint64_t> gaps, lags;

  void Print(const char* name, unsigned feedback) {
    const double duration = phases * seconds;
    std::sort(gaps.rbegin(), gaps.rend());
    std::sort(lags.begin(), lags.end());
    // Reciprocal of the mean interval of the slowest 1% or 0.1%, rounded up.
    auto low = [&](unsigned divisor) {
      auto n = (gaps.size() + divisor - 1) / divisor;
      double total = 0;
      for (size_t i = 0; i < n; ++i) total += gaps[i];
      return n * 1e9 / total;
    };
    printf("%s,%u,%.3f,%.3f,%.3f,%.3f,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%u,%u,%u\n",
           name, feedback, real / duration, predicted / duration, interpolated / duration,
           (real + predicted + interpolated) / duration, good, phases * seconds,
           std::sqrt(squared / gaps.size()), over25 * 60 / duration, over33 * 60 / duration,
           low(100), low(1000), lags[(lags.size() * 95 - 1) / 100] * 1e-6,
           held, missed, busy, vacant, replaced_real, replaced_extra);
  }
};

enum Scene { fixed30, fixed40, dips30, dips40, alternate, steps, pressure30, pressure40,
             hitches, ticks40, slow35, slow38, toggle, fast40, render30, render40,
             queue30, load30, tail30, total };
constexpr const char* names[] = {"30", "40", "27-30", "33-40", "13/37", "30/40", "gpu30", "gpu40",
                                 "50-100ms", "ticks40", "35", "38", "free/30/40", "fast40",
                                 "render27-32", "render38-44", "queue30", "load30", "tail30"};
static_assert(std::size(names) == total);

template<class Pacer>
static void Bypass(Pacer& p, uint64_t sent, uint64_t returned) {
  if constexpr (requires { p.Bypass(sent, returned); }) p.Bypass(sent, returned);
}

static void Replay(Scene scene, unsigned feedback, unsigned phase, Stats& stats) {
  constexpr uint64_t start = 100 * second, begin = start + 6 * second, end = begin + seconds * second;
  const uint64_t offset = (2 * phase + 1) * tick / (2 * phases);
  std::mt19937 rnd(997 + phase);
  DeckPacer p;
  zfgl::RealFrameClock limiter;
  std::deque<Event> confirmations;
  std::array<int, seconds> windows{};
  bool previous = false, last_real = false;
  uint64_t last_send = 0, fifo = 0, latest = 0, retired = 0, release = start, ideal = start, last_issue = 0;
  for (unsigned i = 0;; ++i) {
    // Always draw the same noise and potential work, even on skipped fills.
    const uint64_t jitter = rnd() % 1200001, dispatch = 100000 + rnd() % 350001;
    const uint64_t wake = rnd() % 200001, work = 5 * ms + rnd() % (3 * ms);
    const bool cap30 = scene == fixed30 || scene == dips30 || scene == pressure30 ||
                       scene == hitches || scene == render30 || scene >= queue30;
    const unsigned cap = scene == toggle ? std::array{0, 30, 40}[(i / 120) % 3] : cap30 ? 30 : 40;
    // For a fast source, run the real limiter after the return from Present.
    // The other traces are arrivals at the layer (already paced by the game).
    const bool limited = scene == fixed30 || scene == fixed40 || scene == fast40 || scene == toggle ||
                          scene == pressure30 || scene == pressure40 || scene == hitches || scene >= queue30;
    uint64_t now = scene == fast40 ? release + 100000 : limited ? release + 8 * ms + jitter : ideal + jitter;
    // Rendering takes a variable amount of time AFTER each actual release.
    // Crossing the cap is different from injecting an already-paced trace.
    if (scene == render30 || scene == render40) {
      const unsigned rate = (cap30 ? std::array{32,30,29,27,28,31} :
                                     std::array{38,40,38,44,40,38})[(i / 37) % 6];
      now = release + second / rate + jitter - 600000;
    }
    if (scene == hitches && i && i % 113 == 0) now = last_issue + (50 + 25 * ((i / 113) % 3)) * ms;
    if (scene == load30 && i % 240 >= 231) now = last_issue + 60 * ms;
    last_issue = now;
    if (now >= end) break;
    const unsigned rate = scene == dips30 ? std::array{30,29,28,27,28,30}[(i / 19) % 6] :
                          scene == dips40 ? std::array{40,38,35,33,36,39}[(i / 23) % 6] :
                          scene == steps ? ((i / 9) % 2 ? 40 : 30) :
                          scene == slow35 ? 35 : scene == slow38 ? 38 : 40;
    ideal += scene == alternate ? (i % 2 ? 37 : 13) * ms : scene == ticks40 ? (1 + i % 2) * tick : second / rate;
    const bool measured = now >= begin;
    while (!confirmations.empty() && confirmations.front().shown <= now) {
      auto e = confirmations.front();
      confirmations.pop_front();
      if (feedback == 1 || (feedback == 2 && i % 150 < 105)) p.Presented(e.sent, e.shown);
    }
    const auto state = Observe(p, now, cap);
    const bool active = state == DeckPacer::Mode::kFill;
    // Inject an occupied generation slot at the scheduler boundary.
    // Real passthroughs remain fast. This isolates cooldown, not GPU work.
    const bool occupied = scene == queue30 && i % 240 >= 232;
    const auto plan = active ? p.Schedule(now, previous, occupied || retired > now, true) : DeckPacer::Plan{};
    previous = active;
    if (measured) {
      stats.missed += plan.skipped;
      stats.busy += state == DeckPacer::Mode::kBusy;
      stats.held += plan.real_ns > now;
    }
    const auto send = [&](uint64_t at, bool real) {
      if (at < last_send) std::abort();
      const uint64_t slot = (at + 3500000 - offset) / tick + 1;
      const uint64_t queued = std::max(fifo + 1, slot);
      const uint64_t shown = queued * tick + offset;
      if (active) {
        p.Submitted(at);
        if (real) confirmations.push_back({at, shown + wake});
      }
      if (at >= begin && at < end) {
        ++windows.at((at - begin) / second);
        stats.real += real;
        stats.predicted += !real && plan.ahead > 0;
        stats.interpolated += !real && !plan.ahead;
        stats.vacant += unsigned(queued - fifo - 1);
        // Counterfactual newest-ready policy, independent of FIFO feedback.
        if (slot == latest) ++(last_real ? stats.replaced_real : stats.replaced_extra);
        if (real) stats.lags.push_back(shown - now);
        const uint64_t gap = at - last_send;
        stats.gaps.push_back(gap);
        stats.over25 += gap > 25 * ms;
        stats.over33 += gap > 33333333;
        const double error = double(gap) * 1e-6 - 1000. / 60;
        stats.squared += error * error;
      }
      last_send = at;
      last_real = real;
      fifo = queued;
      latest = slot;
    };
    const uint64_t gpu = (scene == pressure30 || scene == pressure40) && i % 300 < 36 ?
                         (i % 300 < 24 ? 15 : 18) * ms : scene == tail30 ? 1300000 : work;
    const uint64_t direct = std::max(now + dispatch, retired);
    const bool interp = plan.generated_ns && !plan.ahead;
    const uint64_t returned = direct + 100000;
    if (interp) {
      const uint64_t done = returned + gpu;
      p.Complete(now, done, gpu);
      send(std::max(plan.generated_ns, done), false);
    }
    const uint64_t real = std::max({direct, plan.real_ns, last_send + 100000});
    send(real, true);
    retired = real + 100000;
    if (state == DeckPacer::Mode::kBusy) Bypass(p, real, retired);
    p.Returned(now, retired);
    if (plan.ahead) {
      const uint64_t due = DeckPacer::PredictionDeadline(now, real, plan.generated_ns);
      if (due <= retired) { p.Miss(now, DeckPacer::Pressure::kDisplay); stats.missed += measured; }
      else {
        const uint64_t done = retired + (scene == tail30 ? 27 * ms : gpu);
        p.Complete(now, done, gpu);
        send(std::max(done, due) + wake, false);
        retired = last_send + 100000;
      }
    }
    // No additional sleep for the worker. Free/native has the panel ceiling.
    const auto limit = cap ? cap : active ? 0u : 60u;
    const uint64_t deadline = Deadline(limiter, returned, limit, plan);
    release = std::max(returned, deadline) + wake;
  }
  for (const int count : windows) stats.good += count >= 58;
}

int main() {
  puts("case,feedback,real_fps,predicted_fps,interpolated_fps,sent_fps,seconds_ge58,seconds,rms_ms,over25_min,over33_min,low1_fps,low01_fps,sim_fifo_real_p95_ms,holds,skips,busy_reals,fifo_empty,latest_replaced_real,latest_replaced_extra");
  for (unsigned f : {0, 1, 2}) for (int s = 0; s < total; ++s) {
    Stats stats;
    for (unsigned phase = 0; phase < phases; ++phase) Replay(Scene(s), f, phase, stats);
    stats.Print(names[s], f);
  }
}
