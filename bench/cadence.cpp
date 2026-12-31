// SPDX-License-Identifier: Apache-2.0
// Simulate the timestamps at present, not the game or the display hardware.
// Build this file against the .13 and .14 layer/src headers separately.
#include <deck_pacer.h>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>
using zfgl::DeckPacer;
using Mode = DeckPacer::Mode;

struct Event { uint64_t sent, shown; };

static void Run(int fps, int jitter_us, int pattern, bool feedback, int gpu_ms) {
  constexpr uint64_t tick = 16666667, start = 1000000000000, latch = 3500000;
  constexpr const char* pattern_name[] = {"ticks", "even", "mixed", "alternating", "drift", "burst",
                                          "long_gap", "variable_tick", "boundary"};
  DeckPacer clock;
  std::deque<Event> pending;
  std::vector<uint64_t> delays;
  std::mt19937 rng(1173);
  int reals = 0, extras = 0, wrong = 0, held = 0, skipped = 0, busy = 0, empty = 0;
  uint64_t last = 0, retired = 0, ideal = 0, begin = 0, end = 0;
  bool previous = false;
  for (int i = 0; i <= 2600; ++i) {
    const bool measure = i >= 200 && i < 2600;
    constexpr unsigned scene[] = {38, 40, 44, 46, 39, 43, 41, 37};
    const int rate = pattern == 2 ? scene[(i / 85) % 8] : fps;
    // Absolute phase in 1/1,000,000 of one tick. Round to the nearest
    // vblank only in quantized scenarios. Do not pass the rate to the layer.
    const uint64_t dt = (60000000ull + rate / 2) / rate;
    const uint64_t t = (ideal + 500000) / 1000000;
    const uint64_t pair = uint64_t(i / 2) * 2000000000ull / rate;
    const uint64_t when = pattern == 1 ? uint64_t(i) * 1000000000 / fps :
                          pattern == 3 ? uint64_t(i) * 25000000 - (i % 2) * 6000000 :
                          pattern == 4 ? t * 1000000000 / 60 :
                          pattern == 5 ? pair + (i % 2) * 13000000 :
                          pattern == 6 ? pair + (i % 2) * 14000000 :
                          pattern == 7 ? pair + (i % 2) * (12000000 + i % 5 * 500000) :
                          pattern == 8 ? pair + (i % 2) * 13500000 : t * tick;
    const uint64_t now = start + when + rng() % (jitter_us * 1000 + 1);
    ideal += dt;
    if (i == 200) begin = now;
    if (i == 2600) { end = now; break; }
    while (!pending.empty() && pending.front().shown < now) {
      auto e = pending.front();
      pending.pop_front();
      clock.Presented(e.sent, e.shown);
    }
    const auto mode = clock.Observe(now, 60, true);
    const bool active = mode == Mode::kFill;
    const auto plan = active ? clock.Schedule(now, previous, retired > now, true) : DeckPacer::Plan{};
    previous = active;
    auto submit = [&](uint64_t at, bool real) {
      if (active) clock.Submitted(at);
      uint64_t vsync = std::max(last + 1, (at + latch) / tick + 1);
      if (measure) {
        if (real) delays.push_back(vsync * tick - now);
        empty += int(vsync - last - 1);
      }
      last = vsync;
      if (real && active && feedback) pending.push_back({at, vsync * tick + 100000});
    };
    const uint64_t direct = std::max(now + 300000, retired);
    submit(direct, true);
    retired = direct + 100000;
    clock.Returned(now, retired);
    if (measure) {
      ++reals;
      busy += mode == Mode::kBusy;
      skipped += plan.skipped;
      held += plan.real_ns > now || (plan.generated_ns && !plan.ahead);
    }
    if (!plan.ahead) continue;
    const uint64_t due = DeckPacer::PredictionDeadline(now, direct, plan.generated_ns);
    if (due <= retired) { clock.Miss(now, DeckPacer::Pressure::kDisplay); continue; }
    const uint64_t work = gpu_ms * 1000000;
    const uint64_t done = retired + work;
    clock.Complete(now, done, work);
    const uint64_t at = std::max(done, due);
    submit(at, false);
    retired = at + 100000;
    if (measure) {
      ++extras;
      if ((pattern == 0 || pattern == 2 || pattern == 4) && (ideal + 500000) / 1000000 == t + 1) ++wrong;
    }
  }
  double seconds = double(end - begin) * 1e-9;
  std::sort(delays.begin(), delays.end());
  printf("%s,%d,%d,%d,%d,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,%.3f\n",
         pattern_name[pattern], fps, jitter_us, int(feedback), gpu_ms, reals / seconds,
         extras / seconds, (reals + extras) / seconds, wrong, skipped, busy, empty, held,
         delays[(delays.size() * 95 - 1) / 100] * 1e-6);
}
int main() {
  puts("pattern,input,jitter_us,feedback,gpu_ms,real_fps,extras_fps,sent_fps,extra_before_short,skipped,busy,empty,held,sim_real_p95_ms");
  for (int jitter : {0, 1100, 2300})
    for (bool feedback : {false, true})
      for (int gpu : {5, 12}) {
        for (int fps : {30, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 48, 50, 55, 59, 60}) {
          Run(fps, jitter, 0, feedback, gpu);
          Run(fps, jitter, 1, feedback, gpu);
        }
        Run(0, jitter, 2, feedback, gpu);
        Run(40, jitter, 3, feedback, gpu);
        Run(40, jitter, 4, feedback, gpu);
        for (int fps : {38, 39, 40}) {
          Run(fps, jitter, 5, feedback, gpu);
          Run(fps, jitter, 6, feedback, gpu);
          Run(fps, jitter, 7, feedback, gpu);
          Run(fps, jitter, 8, feedback, gpu);
        }
      }
}
