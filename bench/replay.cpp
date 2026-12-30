// SPDX-License-Identifier: Apache-2.0
// Compile this identical workload twice with -I pointing at each version's layer/src.
#include <deck_pacer.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include <string_view>
#include <vector>

using zfgl::DeckPacer;
struct Event { uint64_t sent, shown; };

static void Replay(int fps, int hz, bool feedback, int latch_ms, int jitter_us, bool stress) {
  constexpr uint64_t start = 1000000000000;
  const uint64_t panel = std::llround(1e9 / hz);
  std::vector<uint64_t> display, gaps;
  double input_seconds = 0, sum = 0, squared = 0;
  int count = 0, empty = 0, delayed = 0, held = 0;
  for (int phase = 0; phase < 16; ++phase) {
    const uint64_t offset = (2 * phase + 1) * panel / 32;
    DeckPacer clock;
    std::deque<Event> events;
    std::mt19937 rng(stress ? 8761 + phase : 494), arrivals((stress ? 9204 : 882) + phase);
    uint64_t time = start, last_tick = 0, last_send = 0, begin = 0;
    bool prev = false;
    for (int i = 0; i < 1800; ++i) {
      const int step = i % 60;
      constexpr int scene[] = {30, 42, 55, 36, 47, 59, 40, 33};
      constexpr int mixed[] = {31, 53, 34, 45, 58, 37, 48, 30};
      const int rate = fps == -2 ? (stress ? mixed[(i / 49) % 8] : scene[(i / 85) % 8]) :
                       fps == -1 ? int(std::lround(44.5 + 10 * std::sin(i * (stress ? .037 : .059)) +
                                                   4.5 * std::sin(i * (stress ? .213 : .157)))) :
                       fps ? fps : (step < 30 ? 30 + step : 89 - step);
      const uint64_t jitter = stress || fps < 0 ? arrivals() % (jitter_us * 1000 + 1) :
                                                 (uint64_t(i) * 7 % 17) * jitter_us * 1000 / 16;
      const uint64_t now = time + jitter;
      time += 1000000000 / rate;
      while (!events.empty() && events.front().shown <= now) {
        if (feedback) clock.Presented(events.front().sent, events.front().shown);
        events.pop_front();
      }
      const bool active = clock.Observe(now, hz, true) == DeckPacer::Mode::kFill;
      auto plan = active ? clock.Schedule(now, prev, last_send > now, true) : DeckPacer::Plan{};
      prev = active;
      if (i == 300) begin = now;
      const uint64_t wake = rng() % (stress ? 900001 : 200001);
      // Stress alternates the compositor cutoff every 300 game frames.
      const int cutoff = stress && (i / 300) % 2 ? 7 - latch_ms : latch_ms;
      const auto submit = [&](uint64_t sent, bool real) {
        const uint64_t earliest = (sent + cutoff * 1000000 - offset) / panel + 1;
        const uint64_t tick = std::max(last_tick + 1, earliest);
        const uint64_t shown = tick * panel + offset;
        if (active) clock.Submitted(sent);
        if (real && active) events.push_back({sent, shown + wake});
        if (i >= 300) {
          ++count;
          if (hz == 60) empty += int(tick - last_tick - 1);
          gaps.push_back(sent - last_send);
          if (real) {
            display.push_back(shown - now);
            sum += double(shown - now);
            delayed += tick > earliest;
            held += plan.real_ns > now;
          }
          const double error = double(sent - last_send) * 1e-6 - 1000. / 60;
          squared += error * error;
        }
        last_tick = tick;
        last_send = sent;
      };
      const uint64_t direct = now + 300000;
      if (plan.generated_ns && !plan.ahead) {
        std::fprintf(stderr, "Unexpected interpolation at %d fps\n", fps);
        std::exit(1);
      }
      submit(direct, true);
      if (plan.generated_ns) {
        const uint64_t work = stress ? 3000000 + rng() % 6000001 : 2000000 + rng() % 5000001;
        clock.Complete(now, direct + work, work);
        submit(std::max(direct + work, DeckPacer::PredictionDeadline(now, direct, plan.generated_ns)), false);
      } else {
        (void)rng();  // Keep wake jitter and potential cost independent of scheduling decisions.
      }
    }
    input_seconds += double(time - begin) * 1e-9;
  }
  const auto p95 = [](auto& values) {
    auto p = values.begin() + (95 * values.size() - 1) / 100;
    std::nth_element(values.begin(), p, values.end());
    return double(*p) * 1e-6;
  };
  std::printf("%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d\n", hz, int(feedback), latch_ms, jitter_us, fps,
              count / input_seconds, sum / display.size() * 1e-6, p95(display), 100. * delayed / display.size(),
              p95(gaps), std::sqrt(squared / count), empty, held);
}

int main(int argc, char** argv) {
  const bool all = argc == 2 && std::string_view(argv[1]) == "--all";
  const bool stress = argc == 2 && std::string_view(argv[1]) == "--stress";
  if (argc != 1 && !all && !stress) {
    std::fprintf(stderr, "usage: replay [--all | --stress]\n");
    return 2;
  }
  std::puts("hz,feedback,latch_ms,jitter_us,input,sent,mean_ms,p95_ms,late_pct,gap_p95_ms,gap_rms_ms,empty_60hz,held");
  const auto jitter_levels = stress ? std::array{900, 2350} : std::array{0, 1600};
  const auto rates = stress ? std::array{-2, -1, 0, 31, 34, 39, 45, 49, 54, 58} :
                              std::array{-2, -1, 0, 30, 35, 40, 44, 50, 55, 59};
  for (int hz : {60, 90}) {
    if (hz != 60 && !all) continue;
    for (bool feedback : {false, true})
      for (int latch : {1, 3, 6})
        for (int jitter : jitter_levels)
          for (int fps : rates) Replay(fps, hz, feedback, latch, jitter, stress);
  }
}
