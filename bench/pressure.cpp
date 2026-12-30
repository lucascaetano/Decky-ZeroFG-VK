// SPDX-License-Identifier: Apache-2.0
// Additional 60 Hz stress cases. No game input, scanout measurement or Deck timings.
#include <deck_pacer.h>
#include <cstdio>
#include <deque>
#include <vector>

using namespace zfgl;
struct Event { uint64_t sent, confirmed; };

static void Replay(unsigned gpu_ms, unsigned scenario, bool enabled) {
  constexpr const char* cases[] = {"steady", "driver", "intermittent", "capped", "recoverable", "ramp"};
  constexpr uint64_t tick = 16666667, start = 1000000000;
  DeckPacer clock;
  DeckBudget budget;
  std::deque<Event> feedback;
  std::vector<uint64_t> display;
  uint64_t now = start, last_tick = 0, retired = 0, wait = 0;
  int probes = 0, hits = 0, forecasts = 0, risk = 0, late = 0, matched = 0, empty = 0, sent = 0;
  bool previous = false, freed = false;
  for (int i = 0; i < 1800; ++i) {
    while (!feedback.empty() && feedback.front().confirmed <= now) {
      clock.Presented(feedback.front().sent, feedback.front().confirmed);
      feedback.pop_front();
    }
    const bool active = clock.Observe(now, 60, true) == DeckPacer::Mode::kFill;
    if (enabled) {
      budget.Wait(wait);
      hits += budget.Observe(now, active);
    }
    const bool backlog = retired > now;
    auto plan = active ? clock.Schedule(now, previous, backlog, true) : DeckPacer::Plan{};
    previous = active;
    const bool probe = enabled && plan.ahead > 0 && !backlog && budget.Probe();
    probes += probe;
    // In one model a deliberate empty slot breaks the FIFO lock for the
    // rest of the scene. In the control the game remains capped regardless.
    if (probe && scenario == 4) freed = true;
    const bool block = scenario == 1 && i % 15 < 3;
    const bool confirm = scenario != 2 || i % 150 < 75;
    const auto present = [&](uint64_t at, bool real) {
      const uint64_t slot = std::max(last_tick + 1, (at + 3000000) / tick + 1);
      if (last_tick) empty += int(slot - last_tick - 1);
      last_tick = slot;
      if (active) clock.Submitted(at);
      if (real) {
        display.push_back(slot * tick - now);
        if (active && confirm) feedback.push_back({at, slot * tick + 100000});
      }
      ++sent;
    };
    const uint64_t real = std::max(retired, now + 300000);
    present(real, true);
    const uint64_t returned = real + (block ? 12000000 : 100000);
    clock.Returned(now, returned);
    const uint64_t due = DeckPacer::PredictionDeadline(now, real, plan.generated_ns);
    const bool predict = !probe && plan.ahead > 0 && returned < due;
    retired = returned;
    if (predict) {
      const uint64_t cost = 1000000 * gpu_ms;
      const uint64_t done = returned + cost;
      const auto forecast = budget.Forecast(returned, due);
      if (enabled && forecast != DeckBudget::Risk::kUnknown) {
        ++forecasts;
        risk += forecast == DeckBudget::Risk::kLate;
        late += done > due;
        matched += done > due && forecast == DeckBudget::Risk::kLate;
      }
      if (enabled) budget.Completed(returned, done);
      clock.Complete(now, done, cost);
      const auto synthetic = std::max(due, done);
      present(synthetic, false);
      retired = synthetic + (block ? 13000000 : 100000);
    }
    wait = (scenario == 3 || scenario == 4) && predict && !freed ? 8500000 : 0;
    const int fps = scenario == 5 ? 30 + std::min(i % 60, 59 - i % 60) : freed ? 40 : 30;
    now = std::max(returned, now + 1000000000 / fps);
  }
  const double seconds = double(now - start) * 1e-9;
  const size_t index = (95 * display.size() - 1) / 100;
  std::nth_element(display.begin(), display.begin() + index, display.end());
  std::printf("%s,%u,%d,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,%d,%d\n", cases[scenario], gpu_ms, int(enabled),
              display.size() / seconds, sent / seconds, display[index] * 1e-6, empty, probes, hits,
              forecasts, risk, late, matched);
}

int main() {
  std::puts("case,gpu_ms,guard,real_fps,sent_fps,sim_real_p95_ms,empty,probes,recoveries,forecast,risk,late,matched");
  for (unsigned scenario = 0; scenario < 6; ++scenario)
    for (unsigned gpu : {8, 12, 16, 20})
      for (bool enabled : {false, true}) Replay(gpu, scenario, enabled);
}
