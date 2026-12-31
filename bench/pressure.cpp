// SPDX-License-Identifier: Apache-2.0
// Additional 60 Hz stress cases. No game input, scanout measurement or Deck timings.
#include <deck_cadence.h>
#include <deck_pacer.h>
#include <cstdio>
#include <cstring>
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

// Deterministic sensitivity test, not a Deck benchmark. Supply the same input,
// construction times and per-grid GPU work to both builds. No credit for a
// shorter search unless an actual cost difference is supplied by the model.
// 10 seconds including two seconds at 8 ms; the full engine is already warm.
// Measure from the first overloaded real (or the first step of the FPS ramp).
namespace {
constexpr uint64_t ms = 1000000, sec = 1000 * ms;
constexpr uint64_t start = sec, load = start + 2 * sec, end = start + 10 * sec;
enum class Fault { kNone, kRefuse, kNoMemory, kQueue, kDriver, kRamp };
struct Case {
  const char* name;
  unsigned frames, full_ms, small_ms, build_ms;
  Fault fault = Fault::kNone;
};

// Time from an external change in load, independent of when the pacer resumes.
// Keep measuring through subsequent pauses. The in-game DeckCadence clock
// instead starts each time a pause ends, since it cannot know the true load.
struct Recovery {
  uint64_t origin;
  int first = -1, healthy = -1;
  unsigned count = 0, streak = 0, windows = 0;
  void Sent(uint64_t at, bool extra) {
    if (at < origin) return;
    if (extra && first < 0) first = int((at - origin) / ms);
    while (at >= origin + (windows + 1) * 250 * ms) {
      ++windows;
      streak = count >= 14 ? streak + 1 : 0;
      if (streak == 3 && healthy < 0) healthy = int(windows * 250);
      count = 0;
    }
    ++count;
  }
};

// Model the Vulkan layer's two asynchronous paths. A speculative build keeps
// the current grid alive. A build started during a GPU pause may keep passing
// through reals after the pause. Neither may install an incompatible engine.
struct Grid {
  bool small = false, tried = false, warming = false;
  uint64_t ready = 0, retry = 0;
  unsigned builds = 0, warming_reals = 0;
  bool Update(const Case& c, uint64_t now, bool fill, bool gpu, bool pending,
              DeckQuality& quality, bool& previous) {
    const bool prepare = (fill && quality.PrepareSmall(now)) || (ready && gpu);
    if (!ready && !tried && now >= retry && (prepare || gpu)) {
      ++builds;
      warming = tried = !prepare;
      ready = now + c.build_ms * ms;
      retry = now + 5 * sec;
    }
    if (!ready) return fill;
    if (now < ready || pending || (warming && !fill)) {
      warming_reals += warming && fill;
      return fill && !warming;
    }
    ready = 0;
    if (c.fault == Fault::kNoMemory || c.fault == Fault::kRefuse) retry = now + 30 * sec;
    else if (warming || prepare) {
      small = tried = true;
      previous = false;
      quality = {};
    }
    return fill;
  }
};

void Recover(const Case& c) {
#ifdef ZFGL_DECK12_PACING
  constexpr unsigned policy = 12;
#else
  constexpr unsigned policy = 13;
#endif
  const bool ramp = c.fault == Fault::kRamp;
  // Change rates exactly at second boundaries. At 26 fps interpolation is
  // allowed, but even a perfect doubling would only make 52 submissions/s.
  const unsigned rates[] = {59, 30, 26, 30, 59};
  const uint64_t normal = ramp ? load + 4 * sec : load + c.frames * sec / 30;
  Recovery recovery{normal};
  DeckCadence cadence;
  DeckPacer clock;
  DeckQuality quality;
  Grid grid;
  uint64_t retired = 0, prior = 0;
  bool previous = false;
  unsigned reals = 0, extras = 0, reduced = 0, short_requests = 0;
  for (unsigned s = 0; s < 10; ++s) {
    const unsigned fps = ramp ? rates[s / 2] : 30;
    for (unsigned i = 0; i < fps; ++i) {
      const uint64_t now = start + s * sec + i * sec / fps;
      const bool hot = now >= load && now < normal;
      // A queued predecessor on entry prevents inserting a synthetic image.
      // Assume that it retires 4 ms later, before the following real frame.
      const bool queued = hot && c.fault == Fault::kQueue;
      const bool pending = retired > now || queued;
      const auto mode = clock.Observe(now, 60, true);
      const bool busy = mode == DeckPacer::Mode::kBusy;
      const bool gpu = clock.pressure() == DeckPacer::Pressure::kGpu;
      if (now >= load) cadence.State(now, false, busy, gpu);
      if (busy) quality.Pressure();
      const bool active = grid.Update(c, now, mode == DeckPacer::Mode::kFill, gpu, pending, quality, previous);
      const auto plan = active ? clock.Schedule(now, previous, pending, true) : DeckPacer::Plan{};
      previous = active;

      // FIFO submission only, no present_wait feedback. Model a 0.3 ms
      // hand-off and a 0.1 ms return (19 ms in the driver stress case).
      const auto send = [&](uint64_t at, bool extra) {
        if (active) clock.Submitted(at);
        if (at >= load && at < end) {
          cadence.Sent(at, extra);
          recovery.Sent(at, extra);
          reals += !extra;
          extras += extra;
          reduced += extra && grid.small;
        }
      };
      const uint64_t direct = std::max(retired, now + (queued ? 4 * ms : 300000));
      const uint64_t work = hot ? (grid.small ? c.small_ms : c.full_ms) * ms : 8 * ms;
      const bool interpolate = plan.generated_ns && !plan.ahead;
      if (interpolate) {
        const uint64_t done = direct + work;
        clock.Complete(now, done, work, grid.small);
        const uint64_t extra = std::max(done, plan.generated_ns);
        send(extra, true);
        retired = extra + 100000;
      }
      const uint64_t real = std::max({retired, direct, plan.real_ns});
      send(real, false);
      retired = real + (hot && c.fault == Fault::kDriver ? 19 * ms : 100000);
      if (active) clock.Returned(now, retired);
      if (plan.ahead > 0) {
        const uint64_t due = DeckPacer::PredictionDeadline(now, real, plan.generated_ns);
        if (retired >= due) {
          clock.Miss(now, DeckPacer::Pressure::kDisplay);
        } else {
          const uint64_t done = retired + work;
          // Search cost is held fixed to isolate the effect of the grid.
          const auto steps = quality.Choose(plan.short_search, plan.stable, grid.small,
                                            now - prior, due - retired, retired);
          short_requests += now >= load && steps < 4;
          quality.Sample(work, done - now, grid.small, done, work);
          clock.Complete(now, done, work, grid.small);
          const uint64_t extra = std::max(done, due);
          send(extra, true);
          retired = extra + 100000;
        }
      }
      prior = now;
    }
  }
  cadence.State(end, false, false, false);
  const auto stats = cadence.Take();
  std::printf("%s,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%d,%d\n",
              c.name, policy, c.full_ms, c.small_ms, c.build_ms, grid.builds, c.build_ms * grid.builds,
              grid.warming_reals, reals, extras, reduced, short_requests, stats.useful, stats.over25, stats.over33,
              stats.gap_p95_us, stats.gap_p99_us, stats.busy_ms, recovery.first, recovery.healthy);
}

void RecoveryCases() {
  std::puts("case,policy,full_ms,small_ms,build_ms,builds,total_build_ms,warming_reals,reals,extras,"
            "small_extras,short_requests,useful,over25,over33,p95_us,p99_us,paused_ms,first_after_ms,healthy_after_ms");
  constexpr Case cases[] = {
      {"burst", 4, 18, 13, 20}, {"burst_slow_build", 4, 18, 13, 120},
      {"partial", 30, 18, 17, 20}, {"no_gain", 4, 18, 18, 20},
      {"refused", 4, 18, 13, 20, Fault::kRefuse}, {"no_memory", 4, 18, 13, 20, Fault::kNoMemory},
      {"one_second", 30, 18, 13, 120}, {"one_second_no_gain", 30, 18, 18, 120},
      {"sustained", 240, 20, 20, 120}, {"sustained_reduced", 240, 20, 14, 120},
      {"sustained_partial", 240, 20, 17, 120}, {"long_build", 240, 20, 14, 1200},
      {"queue", 30, 8, 8, 120, Fault::kQueue}, {"driver", 30, 8, 8, 120, Fault::kDriver},
      {"59_30_26_30_59", 0, 8, 8, 120, Fault::kRamp},
  };
  for (const auto& c : cases) Recover(c);
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::strcmp(argv[1], "--recovery") == 0) {
    RecoveryCases();
    return 0;
  }
  if (argc != 1) {
    std::fprintf(stderr, "usage: pressure [--recovery]\n");
    return 2;
  }
  std::puts("case,gpu_ms,guard,real_fps,sent_fps,sim_real_p95_ms,empty,probes,recoveries,forecast,risk,late,matched");
  for (unsigned scenario = 0; scenario < 6; ++scenario)
    for (unsigned gpu : {8, 12, 16, 20})
      for (bool enabled : {false, true}) Replay(gpu, scenario, enabled);
}
