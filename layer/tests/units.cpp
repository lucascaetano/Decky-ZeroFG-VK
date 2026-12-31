// SPDX-License-Identifier: Apache-2.0
// The parts of the layer that need no Vulkan, against a simulated display and a simulated game.
#include <algorithm>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "auto_tuner.h"
#include "deck_pacer.h"
#include "overlay_text.h"
#include "refresh_probe.h"
#include "zerofg/inline_pacer.h"

using namespace zfgl;

static int g_failed = 0;
#define EXPECT(condition, ...)                 \
  do {                                         \
    if (!(condition)) {                        \
      ++g_failed;                              \
      printf("FAILED line %d: ", __LINE__);    \
      printf(__VA_ARGS__);                     \
      printf("\n");                            \
    }                                          \
  } while (0)

#include "test_timing.cpp"
#include "deck_cadence.h"

static void TestRealFrameClock() {
  RealFrameClock clock;
  const uint64_t start = 1000000000;
  EXPECT(!clock.Deadline(start, 30), "first real after launch must not wait");
  EXPECT(clock.Deadline(start + 10000000, 30) == start + 33333333, "30 fps period");
  EXPECT(!clock.Deadline(start + 40000000, 40), "stale 30 fps deadline");
  EXPECT(clock.Deadline(start + 50000000, 40) == start + 65000000, "40 fps period");
  EXPECT(!clock.Deadline(start + 91000000, 40), "late game should never wait");
  EXPECT(clock.Deadline(start + 99000000, 40) == start + 115000000, "lost grid on small jitter");
  EXPECT(!clock.Deadline(start + 270000000, 40), "repaid stall");
  EXPECT(clock.Deadline(start + 280000000, 40) == start + 295000000, "did not rebase");
  EXPECT(!clock.Deadline(start + 300000000, 0), "free still limited");
  EXPECT(!clock.Deadline(start + 305000000, 40), "old deadline after free");
  EXPECT(clock.Deadline(start + 310000000, 40, 1150000) == start + 328850000, "did not borrow spare sleep");
  EXPECT(clock.Deadline(start + 336000000, 40) == start + 355000000, "shifted the 50ms grid");
  EXPECT(!clock.Deadline(start + 405000000, 40, 1150000), "held an overdue real");
  RealFrameClock fast;
  fast.Deadline(start, 40);
  for (unsigned i = 1; i <= 400; ++i) {
    const uint64_t early = i % 2 ? RealFrameClock::kEarly : 0;
    const uint64_t previous = start + (i - 1) * 25000000ull - (early ? 0 : RealFrameClock::kEarly);
    EXPECT(fast.Deadline(previous + 200000, 40, early) == start + i * 25000000ull - early,
           "fast caller broke the 40 fps limit at %u", i);
  }
}

static void TestFixedCaps() {
  constexpr uint64_t ms = 1000000, tick = 16666667;
  using Mode = DeckPacer::Mode;
  {
    DeckPacer p;
    uint64_t now = 1000 * ms;
    bool corrected = false;
    for (unsigned i = 0; i < 80; ++i) {
      now += 2 * tick + (i % 5 == 0 ? 200000 : 0);
      if (p.Observe(now, 60, true, 30) != Mode::kFill) continue;
      auto slot = p.Schedule(now, true, false, true);
      if (i >= 12) {
        EXPECT(slot.ahead == .5f, "wake-up compensation altered motion at frame %u", i);
        corrected |= slot.generated_ns < now + tick;
      }
      p.Submitted(now + 100000);
      p.Returned(now, now + 200000);
      if (slot.ahead) p.Submitted(slot.generated_ns + 100000);
    }
    EXPECT(corrected, "missing 30 fps wake-up compensation");
    now += 37 * ms;
    p.Observe(now, 60, true, 30);
    EXPECT(p.Schedule(now, true, false, true).ahead < .49f, "held 2x motion below the cap");
  }
  {
    DeckPacer p;
    uint64_t now = 1000 * ms;
    int extras = 0;
    for (unsigned i = 0; i < 100; ++i) {
      now += i % 2 ? 25200000 : 24800000;
      if (p.Observe(now, 60, true, 40) != Mode::kFill) continue;
      auto slot = p.Schedule(now, true, false, true);
      p.Submitted(now + 100000);
      p.Returned(now, now + 200000);
      if (!slot.ahead) continue;
      if (i >= 20) {
        ++extras;
        EXPECT(slot.ahead == .5f && !slot.advance, "40 fps jitter changed motion without feedback");
      }
      p.Submitted(slot.generated_ns + 100000);
    }
    EXPECT(extras == 40, "unstable prediction count under the 40 fps cap");
  }
  for (unsigned rate : {25, 26, 27, 28, 29, 30, 33, 35, 38, 40}) {
    DeckPacer p;
    int fills = 0;
    uint64_t now = 1000 * ms;
    for (unsigned i = 0; i < 1100; ++i) {
      now += 1000000000 / rate;
      if (p.Observe(now, 60, true, rate <= 30 ? 30 : 40) != Mode::kFill) continue;
      const auto plan = p.Schedule(now, true, false, true);
      EXPECT(plan.real_ns == now && plan.ahead <= .55f && !plan.advance, "held or advanced without phase, %u", rate);
      p.Submitted(now + 200000);
      p.Returned(now, now + 300000);
      if (plan.ahead) {
        fills += i >= 100;
        p.Complete(now, now + 6 * ms, 5 * ms);
        p.Submitted(plan.generated_ns + 200000);
      }
    }
    EXPECT(std::abs(fills - 1000. * std::min(rate, 60 - rate) / rate) <= 2, "wrong count at %u: %d", rate, fills);
    now += 75 * ms;
    p.Observe(now, 60, true, 30);
    EXPECT(!p.Schedule(now, true, false, true).ahead, "predicted across a load");
  }
  // A dip through 26 fps followed by a slightly longer interval must
  // not keep the real waiting for interpolation. Still reject an unsafe
  // motion pair, and leave the genuinely slow mode alone.
  for (unsigned cap : {30u, 40u}) {
    DeckPacer p;
    uint64_t now = 1000 * ms;
    for (int i = 0; i < 80; ++i) {
      const auto span = (i < 16 ? 33 : i == 50 ? 41 : 39) * ms;
      now += span;
      if (p.Observe(now, 60, true, cap) != Mode::kFill) continue;
      auto plan = p.Schedule(now, true, false, true);
      if (i >= 25) {
        EXPECT(plan.real_ns == now, "deferred real during dip, cap %u", cap);
        if (i == 50) EXPECT(!plan.generated_ns, "extrapolated past 40 ms");
        else EXPECT(plan.ahead > 0 && plan.ahead <= .5f, "lost safe dip prediction");
      }
      p.Submitted(now);
      p.Returned(now, now + 300000);
      if (plan.ahead) {
        p.Complete(now, now + 27 * ms, 1300000);
        p.Submitted(now + 27 * ms);
      }
    }
    for (int i = 0; i < 10; ++i) p.Observe(now += 46 * ms, 60, true, cap);
    EXPECT(p.mode() == Mode::kSlow, "slow cutoff bypassed");
  }
  for (bool aligned : {false, true}) {
    DeckPacer p;
    uint64_t now = 1000 * ms;
    for (int i = 0; i < 240; ++i) {
      const bool short_pair = i % 2;
      const auto dt = aligned ? (short_pair ? tick : 2 * tick) : (short_pair ? 13 : 37) * ms;
      now += dt;
      if (p.Observe(now, 60, true, 40) != Mode::kFill) continue;
      auto plan = p.Schedule(now, true, false, true);
      if (i >= 80) {
        EXPECT(bool(plan.ahead) == short_pair, "filled before the wrong interval");
        if (short_pair)
          EXPECT(plan.generated_ns == now + tick && plan.ahead <= .5f, "unsafe extrapolation on short pair");
      }
      p.Submitted(now + 200000);
      p.Returned(now, now + 300000);
      if (plan.ahead) {
        p.Complete(now, now + 6 * ms, 5 * ms);
        p.Submitted(plan.generated_ns + 200000);
      }
    }
  }
  DeckQuality q;
  q.Sample(11 * ms, 12 * ms, false, 100 * ms, 12 * ms);
  EXPECT(q.Choose(false, true, false, 25 * ms, 12 * ms, 120 * ms, true) == 4, "reacted to one pass");
  q.Sample(11 * ms, 12 * ms, false, 150 * ms, 12 * ms);
  EXPECT(q.Choose(false, true, false, 25 * ms, 12 * ms, 170 * ms, true) == 3 &&
         q.Choose(false, true, false, 25 * ms, 12 * ms, 170 * ms) == 4 &&
         q.Choose(false, false, false, 25 * ms, 12 * ms, 170 * ms, true) == 4 &&
         q.Choose(false, true, false, 25 * ms, 12 * ms, 500 * ms, true) == 4, "wrong fixed GPU budget");
}

static void TestOrderedHandoff() {
  // Two 25 ms legs. The first prediction finishes just after the second
  // real arrives. Only a recent, bounded hold with phase feedback permits
  // the following fill. An unrelated driver wait must not buy more room.
  const auto following = [](bool feedback, bool ordered, uint64_t tail) {
    DeckPacer p;
    uint64_t now = 1000000000;
    for (int i = 0; i < 90; ++i) {
      now += 25000000;
      if (feedback && i % 2 == 0) p.Presented(now - 9000000, now - 3000000);
      if (p.Observe(now, 60, true, 40) != DeckPacer::Mode::kFill) continue;
      auto first = p.Schedule(now, true, false, true);
      if (i < 40 || !first.ahead) continue;
      p.Submitted(now);
      p.Returned(now, now + 200000);
      // Keep the confirmation grid alive during both legs. Even arrivals
      // are 3 ms after a tick and odd arrivals are half a tick later.
      if (feedback) p.Presented(now, now + (i % 2 ? 5333333 : 13666667));
      p.Observe(now + 25000000, 60, true, 40);
      auto second = p.Schedule(now + 25000000, true, true, true);
      EXPECT(!second.generated_ns && !second.direct, "overtook an outstanding prediction");
      p.Complete(now, now + tail, 1300000);
      p.Submitted(now + tail);
      p.Submitted(now + tail + 100000);
      p.Returned(now + 25000000, now + tail + 200000, ordered);
      p.Observe(now + 50000000, 60, true, 40);
      EXPECT(p.phase_locked() == feedback, "unexpected display phase in ordered handoff");
      return p.Schedule(now + 50000000, true, false, true).ahead > 0;
    }
    EXPECT(false, "missing 40 fps pair");
    return false;
  };
  EXPECT(following(true, true, 27500000), "charged the previous short handoff to a new pair");
  EXPECT(!following(true, false, 27500000), "ignored an unrelated slow real");
  EXPECT(!following(false, true, 27500000), "extended FIFO margin without display phase");
  EXPECT(!following(true, true, 29200000), "extended FIFO margin beyond a quarter tick");
  EXPECT(!following(true, true, 31000000), "continued to fill behind a long handoff");
}

static void TestFractionalArrivals() {
  using Mode = DeckPacer::Mode;
  constexpr uint64_t tick = 16666667;
  // The game never tells the layer its underlying fps. Reconstruct the
  // one/two-tick rhythm, including an occasional change of the ratio.
  for (unsigned fps : {36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 48, 50}) {
    DeckPacer p;
    unsigned extras = 0;
    bool previous = false;
    uint64_t first = 0;
    for (unsigned i = 0; i < 1400; ++i) {
      auto index = (i * 60 + fps / 2) / fps;
      const auto now = 1000000000ull + index * tick + (i * 83 % 11) * 100000;
      if (i == 200) first = now;
      bool fill = p.Observe(now, 60, true) == Mode::kFill;
      auto plan = fill ? p.Schedule(now, previous, false, true) : DeckPacer::Plan{};
      previous = fill;
      if (i >= 200) {
        EXPECT(fill && plan.real_ns == now, "held or bypassed real at %u", fps);
        const bool expected = (i * 60 + 60 + fps / 2) / fps == index + 2;
        EXPECT(expected == bool(plan.ahead), "wrong slot at %u, frame %u", fps, i);
        extras += plan.ahead > 0;
      }
      p.Submitted(now + 300000);
      p.Returned(now, now + 400000);
      if (plan.ahead) {
        EXPECT(plan.ahead <= .55f, "exceeded motion horizon");
        p.Complete(now, now + 5400000, 5000000);
        p.Submitted(plan.generated_ns + 300000);
      }
      if (i == 1399)
        EXPECT(std::abs((1200 + extras) * 1e9 / (now - first + tick * 60 / fps) - 60) < .12,
               "missed 60 fps from %u", fps);
    }
    for (int i = 0; i < 40; ++i) p.Observe(60000000000ull + i * tick, 60, true);
    EXPECT(p.mode() == Mode::kNative, "did not return to native");
  }
  // 13/37 at 40 fps used to reject *both* halves. Never relax the
  // normal lower bound for isolated short frames or a blocked driver.
  for (bool blocked : {false, true}) {
    DeckPacer p;
    uint64_t now = 1000000000;
    int extras = 0;
    for (int i = 0; i < 400; ++i) {
      const bool short_pair = (i % 2) == 1;
      now += short_pair ? 13000000 : 37000000;
      if (p.Observe(now, 60, true) != Mode::kFill) continue;
      auto plan = p.Schedule(now, true, false, true);
      EXPECT(plan.real_ns == now, "delayed an alternating real");
      p.Submitted(now + 300000);
      p.Returned(now, now + (blocked ? 6000000 : 400000));
      if (plan.ahead) {
        EXPECT(!blocked && i >= 40 && short_pair && plan.generated_ns == now + 6500000 &&
               plan.ahead == .5f, "unsafe short prediction at %d", i);
        if (i >= 80) ++extras;
        p.Complete(now, now + 5400000, 5000000);
        p.Submitted(plan.generated_ns + 300000);
      }
    }
    EXPECT(extras == (blocked ? 0 : 160), "expected 40 to 60, got %d extras", extras);
    for (auto dt : {47000000, 13000000, 37000000, 13000000}) {
      now += dt;
      if (p.Observe(now, 60, true) == Mode::kFill)
        EXPECT(!p.Schedule(now, true, false, true).ahead, "kept a stale alternating pattern after a hitch");
    }
  }
}

static void TestDeck17() {
  using Mode = DeckPacer::Mode;
  using Pressure = DeckPacer::Pressure;
  constexpr uint64_t ms = 1000000, base = 1000 * ms, step = 33333333;
  DeckCadence c;
  c.State(base, false, false, false);
  c.Sent(base, false);
  c.Sent(base + 27 * ms, true);
  auto d = c.Take().detail;
  EXPECT(d.real_extra == 1 && d.real_extra_us == 27000 && d.real_extra_long == 1, "lost real to extra");
  c.Sent(base + 33 * ms, false);
  d = c.Take().detail;
  EXPECT(!d.real_extra && d.extra_real == 1 && d.extra_real_us == 6000 && !d.extra_real_long,
         "misattributed a gap at the reporting boundary");
  for (unsigned cap : {30u, 40u}) {
    DeckPacer p;
    uint64_t now = base;
    const auto dt = cap == 30 ? step : 25 * ms;
    for (int i = 0; i < 14; ++i) p.Observe(now += 50 * ms, 60, true, cap);
    EXPECT(p.mode() == Mode::kSlow, "expected loading cadence");
    for (int i = 1; i <= 2; ++i)
      EXPECT(p.Observe(now += dt, 60, true, cap) == Mode::kSlow, "resumed on isolated arrivals");
    EXPECT(p.Observe(now += dt, 60, true, cap) == Mode::kFill, "did not recover on fresh arrivals");
    EXPECT(!p.Schedule(now, false, false, true).generated_ns, "invented a missing history frame");
    p.Observe(now += dt, 60, true, cap);
    EXPECT(p.Schedule(now, true, false, true).ahead > 0, "did not resume real first on a fresh pair");
  }
  const auto probe = [&](Pressure reason, unsigned cap, unsigned delay, bool repeat) {
    DeckPacer p;
    uint64_t now = base;
    for (int i = 0; i < 20; ++i) p.Observe(now += step, 60, true, cap);
    for (int pass = 0; pass <= int(repeat); ++pass) {
      for (int i = 0; i < 6; ++i) p.Miss(now, reason);
      for (int i = 0; i < 9; ++i) {
        EXPECT(p.Observe(now += step, 60, true, cap) == Mode::kBusy, "unbounded queue retry");
        p.Bypass(now, now + delay);
      }
      p.Observe(now += step, 60, true, cap);
    }
    return p.mode();
  };
  EXPECT(probe(Pressure::kQueue, 30, 200000, false) == Mode::kFill, "missed healthy queue recovery");
  EXPECT(probe(Pressure::kQueue, 30, 200000, true) == Mode::kBusy, "retry defeated backoff");
  EXPECT(probe(Pressure::kQueue, 30, 3000000, false) == Mode::kBusy, "retried blocked passthrough");
  EXPECT(probe(Pressure::kQueue, 0, 200000, false) == Mode::kBusy, "changed free mode");
  for (auto reason : {Pressure::kDisplay, Pressure::kImage, Pressure::kGpu})
    EXPECT(probe(reason, 30, 200000, false) == Mode::kBusy, "shortened unrelated protection");

  const auto margin = [&](bool request, bool feedback, uint64_t return_ns, uint64_t us) {
    DeckPacer p;
    uint64_t now = base;
    for (int i = 0; i < 40; ++i) {
      p.Observe(now += step, 60, true, 30);
      if (p.mode() != Mode::kFill) continue;
      p.Schedule(now, true, false, true);
      p.Returned(now, now + return_ns);
      if (feedback) p.Presented(now, now + 6 * ms);
    }
    now += step;
    p.Submitted(now - us * 1000);
    p.Submitted(now - us * 1000 + 1);
    p.Observe(now, 60, true, 30);
    p.BeginPlan();
    auto plan = p.Schedule(now, true, false, true, false, request);
    EXPECT(plan.ahead || p.skip() == DeckPacer::Skip::kFifo, "unattributed FIFO skip");
    return plan.ahead > 0;
  };
  EXPECT(margin(true, true, 200000, 14300), "missed isolated FIFO tolerance");
  EXPECT(!margin(false, true, 200000, 14300) && !margin(true, false, 200000, 14300) &&
         !margin(true, true, 2000000, 14300) && !margin(true, true, 200000, 13500), "unsafe FIFO tolerance");
}

static void TestDeck13() {
  constexpr uint64_t ms = 1000000, base = 1000 * ms;
  DeckCadence c;
  using End = DeckWindow::Outcome;
  c.window.Finish(End::kSent, true);
  c.window.Finish(End::kRepeat, true);
  c.window.Finish(End::kHistory, false);
  c.Work(8000000, false, true);
  c.Work(6000000, false, true);
  c.Work(5000000, true, false);
  c.State(base, false, true, true);
  c.Sent(base, false);
  c.Sent(base + 34 * ms, false);
  c.State(base + 60 * ms, false, false, false);
  c.Sent(base + 60 * ms, false);
  auto w = c.Take();
  EXPECT(w.planned == 3 && w.attempted == 2 && w.sent == 1 && w.repeats == 1 &&
         w.lost_history == 1 && w.useful == 3, "counted a repeat as a useful send");
  EXPECT(w.over25 == 2 && w.over33 == 1 && w.run == 2 && w.gap_p95_us == 34000 &&
         w.gap_p99_us == 34000 && w.busy_ms == 60, "wrong gap or pressure summary");
  EXPECT(w.gpu_mean_us[0] == 7000 && w.gpu_count[0] == 2 && w.gpu_mean_us[3] == 5000,
         "mixed dissimilar GPU costs");
  for (int i = 1; i <= 46; ++i) {
    auto t = base + 60 * ms + i * 16666667ull;
    if (!(i % 2)) c.State(t, false, false, false);
    c.Sent(t, i % 2);
  }
  c.State(base + 830 * ms, true, false, false);
  c.Sent(base + 850 * ms, false);
  c.State(base + 890 * ms, false, false, false);
  c.Sent(base + 890 * ms, false);
  w = c.Take();
  c.State(base + 1090 * ms, false, false, false);
  c.Sent(base + 1090 * ms, false);
  auto hitch = c.Take();
  EXPECT(hitch.game_ms == 200 && hitch.max_gap_us == 200000 && hitch.over33 == 1, "hidden hitch");
  EXPECT(w.first_extra_ms == 16 && w.recovery_ms == 750 && w.recoveries == 1 &&
         w.menu_ms == 60 && w.useful == 47 && w.gaps == 46 && !w.over25 &&
         !w.gpu_count[0] && !w.busy_ms, "recovery, reset or menu exclusion failed");
#ifndef ZFGL_DECK12_PACING
  DeckQuality q;
  q.Sample(17 * ms, 18 * ms, false, base, 18 * ms);
  q.Sample(2 * ms, 19 * ms, false, base + 33 * ms, 18 * ms);
  EXPECT(!q.PressureLikely(base + 55 * ms), "mistook CPU delay for GPU pressure");
  q.Sample(17 * ms, 18 * ms, false, base + 66 * ms, 18 * ms);
  auto t = base + 100 * ms;
  EXPECT(q.PrepareSmall(t) && q.Choose(false, true, false, 27 * ms, 12 * ms, t) == 2 &&
         q.Choose(false, true, false, 22 * ms, 12 * ms, t) == 3, "no early relief");
  EXPECT(q.Choose(false, false, false, 27 * ms, 12 * ms, t) == 4 &&
         q.Choose(false, true, false, 27 * ms, 21 * ms, t) == 4 &&
         q.Choose(false, true, false, 27 * ms, 12 * ms, t + base) == 4 &&
         !q.PrepareSmall(t + base), "shortened a healthy or stale pair");
  DeckQuality severe;
  for (int i = 0; i < 3; ++i) severe.Sample(20 * ms, 21 * ms, false, t + i * ms, 21 * ms);
  EXPECT(!severe.PrepareSmall(t + 4 * ms), "speculative build during severe saturation");
  using Mode = DeckPacer::Mode;
  using Pressure = DeckPacer::Pressure;
  for (unsigned cost : {18, 20}) {
    DeckPacer p;
    auto next = [&]() { return p.Observe(t += 33333333, 60, true); };
    for (int i = 0; i < 32; ++i)
      if (next() == Mode::kFill) p.Schedule(t, true, false, true);
    for (int i = 0; i < 3; ++i) {
      next();
      auto plan = p.Schedule(t, true, false, true);
      EXPECT(plan.ahead > 0, "missing real-first pair");
      p.Complete(t, t + cost * ms + 500000, cost * ms);
    }
    EXPECT(next() == Mode::kBusy && p.pressure() == Pressure::kGpu, "ignored overload");
    EXPECT(next() == (cost == 18 ? Mode::kFill : Mode::kBusy), "wrong GPU retry");
  }
  DeckPacer mixed;
  for (int i = 0; i < 25; ++i) mixed.Observe(t += 33333333, 60, true);
  for (int i = 0; i < 8; ++i) {
    mixed.Miss(t, i % 2 ? Pressure::kQueue : Pressure::kImage);
    EXPECT(mixed.Observe(t += 33333333, 60, true) == (i == 7 ? Mode::kBusy : Mode::kFill),
           "unbounded or premature mixed pause at %d", i);
  }
#endif
}

static void TestDeck12() {
  DeckQuality q;
  EXPECT(q.Iterations(true, true, false) == 2, "stable 30");
  for (int i = 0; i < 200; ++i) q.Sample(0, 30000000, false);
  EXPECT(q.Iterations(false, true, false) == 4, "ignore CPU and missing timestamps");
  for (int i = 0; i < 5; ++i) q.Sample(12000000, 12000000, false);
  EXPECT(q.Iterations(false, true, false) == 3 && q.Iterations(false, false, false) == 4, "medium only when stable");
  EXPECT(q.Iterations(true, true, true) == 4, "never double reduce");
  for (int i = 0; i < 48; ++i) q.Sample(6000000, 8000000, false);
  EXPECT(q.Iterations(false, true, false) == 4, "restore refinement");
  for (int i = 0; i < 239; ++i) q.Sample(5000000, 9000000, true);
  EXPECT(!q.Ready(), "hysteresis");
  q.Sample(5000000, 16000000, true);
  q.Sample(5000000, 9000000, true);
  EXPECT(!q.Ready(), "no grid upgrade on thin margins");
  for (int i = 0; i < 239; ++i) q.Sample(5000000, 9000000, true);
  EXPECT(q.Ready(), "upgrade with headroom");
  q.Pressure();
  EXPECT(!q.Ready(), "cancel on pressure");
  DeckSequence sequence;
  DeckSequence::Results res;
  sequence.Begin(1);
  sequence.Acquire(1000, 2100000);
  sequence.Begin(33000000);
  sequence.Done(1, true);
  sequence.Sent(33000000, 35000000, res);
  sequence.Done(33000000, false);
  sequence.Acquire(35000001, 30000);
  sequence.Begin(66000000);
  sequence.Sent(66000000, 66300000, res);
  EXPECT(res.late.pairs == 1 && res.late.waits == 1 && res.late.submit.TakeP95Ms() == 2, "late followed by stall");
  EXPECT(res.ontime.pairs == 1 && res.ontime.waits == 0, "on-time followed by no stall");
  sequence.Done(66000000, true);
  sequence.Begin(99000000);
  sequence.Sent(99000000, 99300000, res);
  EXPECT(res.late.pairs == 1, "ignore absent acquisition");
}

// What the probe says of a display of `hz` with a game that renders `fps`, when the times are read `noise_ms` off.
static double Probe(double hz, double fps, double noise_ms, uint32_t seed) {
  std::mt19937 random(seed);
  std::normal_distribution<double> noise(0, noise_ms * 1e6);
  RefreshProbe probe;
  const uint64_t start = 1000000000000ull + seed * 7919ull;
  const double period = 1e9 / hz;
  probe.Start(start);
  double last_vsync = 0;
  for (int i = 0;; ++i) {
    const double ready = i * 1e9 / fps + double(probe.NextDelayNs());
    const double vsync = std::max(std::ceil(ready / period), last_vsync + 1);
    last_vsync = vsync;
    const uint64_t shown = start + uint64_t(vsync * period + std::abs(noise(random)));
    if (probe.Expired(shown)) return -1;
    if (probe.Observe(shown)) return RefreshProbe::Solve(probe.times());
  }
}

static void TestProbe() {
  for (const double hz : {59.94, 60.0, 72.0, 90.0, 119.88, 120.0, 144.0, 165.0}) {
    for (const double fps : {20.0, 30.0, 40.0, 60.0, 77.0, 300.0}) {
      for (uint32_t seed = 1; seed <= 25; ++seed) {
        const double found = Probe(hz, fps, 0.6, seed);
        EXPECT(std::abs(found - hz) < 0.4, "a %.2f Hz display with a %.0f fps game was taken for %.2f Hz", hz, fps, found);
      }
    }
  }
  // Times that say nothing must not give an answer.
  std::mt19937_64 random(5);
  for (int run = 0; run < 200; ++run) {
    std::vector<uint64_t> times;
    uint64_t t = 1000000000000ull;
    for (size_t i = 0; i < RefreshProbe::kSamples; ++i) times.push_back(t += 5000000 + random() % 40000000);
    const double found = RefreshProbe::Solve(times);
    EXPECT(found == 0, "random times were taken for %.2f Hz", found);
  }
}

// What the refresh becomes when the layer starts from `assumed`. `late` = the part of the times read up to 12 ms late.
static double Trim(double hz, double assumed, double fps, uint32_t seed, double late = 0, double seconds = 30, int* corrections = nullptr) {
  std::mt19937 random(seed);
  std::normal_distribution<double> noise(0, 0.8e6);
  std::uniform_real_distribution<double> uniform(0, 1);
  RefreshTrim trim;
  const double start = 1e12, real = 1e9 / hz;
  double last = 0;
  for (double t = 0; t < seconds * 1e9; t += 1e9 / fps) {
    if (seed % 5 == 0 && t > 11e9 && t < 14e9) continue;  // a load
    // The thread that reads the times wakes later when the game is busy.
    const double drift = late > 0 ? 1.5e6 * (1 + std::sin(t * 1e-9 * 0.9)) : 0;
    double shown = start + std::ceil(t / real) * real + std::abs(noise(random)) + drift;
    if (uniform(random) < late) shown += uniform(random) * 12e6;
    last = shown = std::max(shown, last + 1000);
    if (!trim.Observe(uint64_t(shown))) continue;
    if (const double found = trim.Accept(RefreshTrim::Solve(trim.Take(), assumed), assumed)) {
      assumed = found;
      if (corrections) ++*corrections;
    }
  }
  return assumed;
}

static void TestTrim() {
  const struct { double hz, assumed; } cases[] = {
      {120, 119.5}, {120, 120}, {119.88, 120}, {119.5, 120}, {59.94, 60}, {60, 60.4}, {90, 89.6}, {144, 143.5}};
  for (const auto& c : cases) {
    for (const double fps : {20.0, 30.0, 59.75, 77.0}) {
      if (fps > c.hz) continue;
      for (uint32_t seed = 1; seed <= 25; ++seed) {
        const double found = Trim(c.hz, c.assumed, fps, seed);
        EXPECT(std::abs(found - c.hz) < c.hz * 0.0007, "%.2f Hz taken for %.2f, at %.0f fps, became %.3f", c.hz, c.assumed, fps, found);
      }
    }
  }
  // On a busy system: the first correction is already a good one, and it settles instead of following each stretch. Counting the
  // refreshes gave up to 60.07 for 59.7 Hz here, and 119.27 to 119.63 on an Odin 3 Portal.
  for (uint32_t seed = 1; seed < 100; ++seed) {
    if (seed % 5) {
      const double first = Trim(59.7, 60, 30, seed, 0.3, 10);
      EXPECT(std::abs(first - 59.7) < 0.05, "59.7 Hz became %.3f at first", first);
    }
    int corrections = 0;
    const double found = Trim(119.54, 120, 30, seed, 0.3, 400, &corrections);
    EXPECT(corrections <= 3 && std::abs(found - 119.54) < 0.08, "119.54 Hz became %.3f after %d corrections", found, corrections);
  }
  // Pacing for a wrong rate is not a matter of decimals.
  EXPECT(Trim(120, 72, 47, 1) == 72, "a wrong rate was corrected by itself");
}

struct Played {
  AutoTuner tuner;
  double seconds = 0, shown = 0;
  int changes = 0;
  bool saver = false;
  std::map<std::string, double> time;  // seconds in each mode
};

// Plays: `most(t, multiplier)` is what the game could render at that moment.
static void Play(Played& p, double hz, double seconds, const std::function<double(double, uint32_t)>& most) {
  const double end = p.seconds + seconds;
  while (p.seconds < end) {
    const AutoTuner::Mode mode = p.tuner.mode();
    double fps = std::min(most(p.seconds, mode.multiplier), hz);
    if (mode.cap) fps = std::min(fps, mode.cap);
    p.seconds += 1 / fps;
    p.time[std::to_string(int(std::lround(mode.cap))) + "x" + std::to_string(mode.multiplier)] += 1 / fps;
    p.changes += p.tuner.Observe(uint64_t(1e12 + p.seconds * 1e9), hz, 0, p.saver);
  }
}

static std::string Name(const AutoTuner& tuner) {
  return std::to_string(int(std::lround(tuner.mode().cap))) + "x" + std::to_string(tuner.mode().multiplier);
}

static void TestTuner() {
  // Refresh, what the game can render (each generated frame costs a little), and the mode it belongs in.
  const struct { double hz, fps; const char* mode; } cases[] = {
      {60, 200, "0x1"}, {60, 50, "30x2"}, {60, 33, "30x2"}, {60, 18, "30x2"},
      {120, 300, "0x1"}, {120, 85, "60x2"}, {120, 50, "40x3"}, {120, 36, "30x4"}, {120, 22, "30x2"},
      {90, 60, "45x2"}, {90, 35, "30x3"}, {144, 60, "48x3"},
  };
  for (const auto& c : cases) {
    Played p;
    const auto most = [&](double, uint32_t multiplier) { return c.fps * (1 - 0.02 * (multiplier - 1)); };
    Play(p, c.hz, 600, most);
    // Trials of better modes go on, but have to be rare.
    EXPECT(p.time[c.mode] > 560, "%.0f Hz, %.0f fps: %.0f of 600 s in %s", c.hz, c.fps, p.time[c.mode], c.mode);
    EXPECT(p.changes <= 14, "%.0f Hz, %.0f fps: %d changes in 10 minutes", c.hz, c.fps, p.changes);
  }
  {
    // A heavy scene in between: it goes down soon, and comes back.
    Played p;
    Play(p, 120, 60, [](double, uint32_t) { return 80.0; });
    EXPECT(Name(p.tuner) == "60x2", "before: %s", Name(p.tuner).c_str());
    Play(p, 120, 4, [](double, uint32_t) { return 45.0; });
    EXPECT(Name(p.tuner) == "40x3", "in the heavy scene: %s", Name(p.tuner).c_str());
    Play(p, 120, 56, [](double, uint32_t) { return 45.0; });
    Play(p, 120, 50, [](double, uint32_t) { return 80.0; });
    EXPECT(Name(p.tuner) == "60x2", "after: %s", Name(p.tuner).c_str());
  }
  {
    // Two minutes of a game around its limits, as recorded in one on an Odin 3 Portal: 17 changes there.
    Played p;
    const auto most = [](double t, uint32_t) {
      return t < 65 ? 64 : t < 95 ? 38 + 8 * std::sin(t * 1.3) : t < 120 ? 32 + 3 * std::sin(t) : 47 + 4 * std::sin(t);
    };
    Play(p, 119.5, 150, most);
    printf("tuner: %d changes in the recorded game\n", p.changes);
    EXPECT(p.changes <= 12, "%d changes in 150 s", p.changes);
  }
  {
    // The decimals of the refresh change the limit and nothing else.
    Played p;
    Play(p, 119.5, 5, [](double, uint32_t) { return 50.0; });
    const int changes = p.changes;
    EXPECT(Name(p.tuner) == "40x3", "before the decimals: %s", Name(p.tuner).c_str());
    Play(p, 120, 1, [](double, uint32_t) { return 50.0; });
    EXPECT(Name(p.tuner) == "40x3" && p.changes == changes && p.tuner.mode().cap == 40, "after the decimals: %s", Name(p.tuner).c_str());
  }
  // For the battery: the fewest real frames that fill the screen, also when the game could do more, and no trials of others.
  const struct { double hz, fps; const char* mode; } savers[] = {
      {60, 200, "30x2"}, {90, 200, "30x3"}, {120, 300, "30x4"}, {120, 85, "30x4"}, {120, 22, "30x2"}, {144, 100, "36x4"}};
  for (const auto& c : savers) {
    Played p;
    p.saver = true;
    Play(p, c.hz, 300, [&](double, uint32_t) { return c.fps; });
    EXPECT(p.time[c.mode] > 280, "saver, %.0f Hz, %.0f fps: %.0f of 300 s in %s", c.hz, c.fps, p.time[c.mode], c.mode);
  }
  {
    // Turned on and off while playing.
    Played p;
    const auto most = [](double, uint32_t) { return 85.0; };
    Play(p, 120, 5, most);
    p.saver = true;
    Play(p, 120, 1, most);
    EXPECT(Name(p.tuner) == "30x4", "saver on: %s", Name(p.tuner).c_str());
    p.saver = false;
    Play(p, 120, 1, most);
    EXPECT(Name(p.tuner) == "60x2", "saver off: %s", Name(p.tuner).c_str());
  }
  {
    // Loads say nothing about the game.
    Played p;
    Play(p, 120, 5, [](double, uint32_t) { return 80.0; });
    Play(p, 120, 20, [](double, uint32_t) { return 3.0; });
    EXPECT(Name(p.tuner) == "60x2", "after a load: %s", Name(p.tuner).c_str());
  }
  {
    // Another refresh starts again on its own modes.
    Played p;
    Play(p, 120, 5, [](double, uint32_t) { return 80.0; });
    Play(p, 60, 5, [](double, uint32_t) { return 80.0; });
    EXPECT(Name(p.tuner) == "30x2", "at 60 Hz: %s", Name(p.tuner).c_str());
  }
}

static void TestDeck() {
  using Mode = DeckPacer::Mode;
  // Simulate the present/fence path, including fractional fill, without using a GPU.
  // Reported delay is the time until the layer sends the real frame to the driver.
  const auto run = [](double hz, double fps, double jitter_ms) {
    DeckPacer clock;
    const double target = DeckPacer::Target(hz);
    uint64_t now = 1000000000000, last_real = 0, start = 0;
    std::mt19937 random(1234);
    std::normal_distribution<double> noise(0, 1e6);
    int generated = 0;
    const int frames = 1800;
    for (int i = 0; i < frames + 60; ++i) {
      if (i == 60) start = now;
      now += uint64_t(1e9 / fps + jitter_ms * noise(random));
      if (clock.Observe(now, hz) != Mode::kFill) {
        last_real = 0;
        continue;
      }
      const auto plan = clock.Schedule(now, last_real != 0, last_real > now);
      if (plan.generated_ns) {
        EXPECT(last_real && now >= last_real, "generated over backlog");
        EXPECT(plan.real_ns - plan.generated_ns == clock.period_ns(), "two ticks with the wrong distance");
        clock.Complete(now, now + 4000000);
        if (i >= 60) ++generated;
      }
      if (plan.real_ns) {
        EXPECT(plan.real_ns > now && plan.real_ns <= now + 4000000 + clock.period_ns() * 3 / 2, "unbounded hold");
      }
      last_real = std::max(now + 4000000, plan.real_ns);
    }
    const double rate = (frames + generated) * 1e9 / double(now - start);
    const double expected = std::min(target, 2 * fps);
    EXPECT(std::abs(rate - expected) < (jitter_ms ? 1.5 : 0.15), "%.2f fps at %.2f Hz, jitter %.1f: %.2f, wanted %.2f",
           fps, hz, jitter_ms, rate, expected);
  };
  for (double hz : {0.0, 59.94, 60.0, 90.0}) {
    for (int fps = 24; fps <= 56; ++fps) run(hz, fps, 0);
    for (double fps : {29.97, 30.0, 31.0, 35.0, 40.0, 45.0, 50.0}) run(hz, fps, 2);
  }
  run(40, 30, 0);
  run(50, 32, 0);
  // Alternating 2/12 ms completions still require exactly one fill per two
  // real frames at 40 fps. A moving cost estimate must not change the ratio.
  {
    DeckPacer changing;
    uint64_t at = 1000000000000, sent = 0;
    bool last_fill = false;
    for (int i = 0; i < 300; ++i) {
      at += 25000000;
      if (changing.Observe(at, 60) != Mode::kFill) continue;
      const auto plan = changing.Schedule(at, sent != 0, sent > at);
      const bool fill = plan.generated_ns != 0;
      if (i > 9) EXPECT(fill != last_fill, "irregular 40 to 60 with varying GPU cost at %d", i);
      last_fill = fill;
      if (fill) changing.Complete(at, at + (i % 4 ? 2000000 : 12000000));
      sent = plan.real_ns ? plan.real_ns : at;
      EXPECT(sent <= at + 2 * changing.period_ns(), "hold exceeded two ticks");
    }
  }
  EXPECT(DeckPacer::Target(90) == 60 && DeckPacer::Target(0) == 60 &&
         DeckPacer::Target(59.94) == 59.94 && DeckPacer::Target(40) == 40, "wrong Deck target");
  DeckPacer clock;
  uint64_t now = 1000000000000;
  const auto frames = [&](int n, double fps, double hz = 60) {
    while (n--) clock.Observe(now += uint64_t(1e9 / fps), hz);
    return clock.mode();
  };
  EXPECT(frames(120, 60) == Mode::kNative, "60 fps needs no interpolation");
  EXPECT(frames(1, 25) == Mode::kNative, "reacted to a single hitch");
  EXPECT(frames(12, 45) == Mode::kFill, "did not fill after a sustained drop");
  EXPECT(frames(12, 58) == Mode::kFill, "oscillated close to the threshold");
  EXPECT(frames(12, 60) == Mode::kNative, "failed to return to native");
  EXPECT(frames(12, 58) == Mode::kNative, "re-engaged near the target");
  EXPECT(frames(12, 20) == Mode::kSlow, "too slow for useful interpolation");
  EXPECT(frames(12, 30) == Mode::kFill, "failed to recover");
  EXPECT(!clock.Schedule(now, false, false).generated_ns, "used stale history");
  frames(1, 30);
  const auto blocked = clock.Schedule(now, true, true);
  EXPECT(blocked.skipped && !blocked.real_ns && !blocked.generated_ns, "queued behind an older real");
  frames(1, 30);
  EXPECT(clock.Schedule(now, true, false).generated_ns, "did not resume");
  const auto missed = clock.Miss(now);
  EXPECT(!missed.generated_ns && missed.skipped && !missed.real_ns, "held real after acquisition failed");
  frames(1, 30);
  clock.Presented(now - 24000000, now);
  EXPECT(clock.Schedule(now, true, false).generated_ns, "drained on a single late display");
  frames(1, 30);
  clock.Presented(now - 24000000, now);
  EXPECT(clock.Schedule(now, true, false).generated_ns, "drained without a sustained queue");
  frames(1, 30);
  clock.Presented(now - 24000000, now);
  EXPECT(clock.Schedule(now, true, false).skipped, "ignored a persistent display queue");
  for (int i = 0; i < 5; ++i) {
    frames(1, 30);
    clock.Presented(now - 25000000, now);
    EXPECT(clock.Schedule(now, true, false).generated_ns, "did not let a drain take effect");
  }
  for (int i = 0; i < 3; ++i) {
    clock.Complete(now, now + 22000000);
    frames(1, 30);
    EXPECT(clock.mode() == (i < 2 ? Mode::kFill : Mode::kBusy), "GPU overload sample %d", i);
  }
  EXPECT(frames(15, 30) == Mode::kBusy, "retry too soon");
  EXPECT(frames(20, 30) == Mode::kFill, "stuck in cooldown");
  for (int i = 0; i < 3; ++i) {
    clock.Returned(now - 44000000, now);
    frames(1, 30);
    EXPECT(clock.mode() == (i < 2 ? Mode::kFill : Mode::kBusy), "compositor backlog sample %d", i);
  }
  EXPECT(frames(34, 30) == Mode::kBusy, "did not extend the backoff");
  EXPECT(frames(31, 30) == Mode::kFill, "compositor cooldown did not end");
  EXPECT(frames(1, 30, 40) == Mode::kNative, "stale clock after refresh change");
  EXPECT(frames(12, 30, 40) == Mode::kFill, "did not adapt to 40 Hz");
  for (int i = 0; i < 6; ++i) {
    clock.Miss(now);
    frames(1, 30, 40);
    EXPECT(clock.mode() == (i < 5 ? Mode::kFill : Mode::kBusy), "image starvation sample %d", i);
  }
  EXPECT(clock.Observe(now + 300000000, 40) == Mode::kNative, "interpolation across a pause");
  FrameDelays delays;
  for (unsigned i = 1; i <= 100; ++i) delays.Add(i * 1000000);
  EXPECT(delays.TakeP95Ms() == 95 && delays.TakeP95Ms() == 0, "p95 or interval reset");
}

// Same 60 Hz FIFO, real inputs and completion costs for the original manual 2x
// and the Deck clock. Give the original a perfect vsync anchor. These are modelled
// times to the driver, not measurements of the display or controller.
static void CompareSubmission() {
  constexpr uint64_t period = 16666667, origin = 1000000000000;
  constexpr int phases = 16, warmup = 60, frames = 600;
  const auto p95 = [](std::vector<uint64_t>& times) {
    std::sort(times.begin(), times.end());
    return double(times[(times.size() * 95 - 1) / 100]) * 1e-6;
  };
  for (const int fps : {30, 40, 45, 50}) {
    std::vector<uint64_t> original, deck;
    int old_count = 0, new_count = 0;
    for (int phase = 0; phase < phases; ++phase) {
      zerofg::InlinePacer upstream;
      zerofg::InlineReadiness readiness;
      upstream.SetMultiplier(2);
      upstream.ObserveVsync(period, period * (2 * phase + 1) / (2 * phases));
      DeckPacer clock;
      uint64_t last_sent = 0;
      for (int i = 0; i < warmup + frames; ++i) {
        const uint64_t issue = origin + (i + 1) * (1000000000ull / fps);
        const auto plan = upstream.PlanPair(issue, issue + readiness.MarginNs(period), 4);
        const uint64_t old_done = issue + (plan.count > 1 ? 4000000 : 300000);
        readiness.ObserveCompleted(issue, old_done);
        const uint64_t old_sent = std::max(old_done, plan.outputs[plan.count - 1].present_ns - period + period / 8);
        const bool active = clock.Observe(issue, 60) == DeckPacer::Mode::kFill;
        const auto fill = active ? clock.Schedule(issue, last_sent != 0, last_sent > issue) : DeckPacer::Plan{};
        const uint64_t done = issue + (fill.generated_ns ? 4000000 : 300000);
        if (fill.generated_ns) clock.Complete(issue, done);
        last_sent = active ? std::max(done, fill.real_ns) : 0;
        if (i < warmup) continue;
        old_count += int(plan.count);
        new_count += 1 + int(fill.generated_ns != 0);
        original.push_back(old_sent - issue);
        deck.push_back(last_sent - issue);
      }
    }
    const double seconds = double(phases * frames) / fps;
    const double old_ms = p95(original), new_ms = p95(deck);
    printf("simulated %d fps, 4 ms interpolation: manual 2x %.2f fps / %.1f ms p95, Deck %.2f fps / %.1f ms p95\n",
           fps, old_count / seconds, old_ms, new_count / seconds, new_ms);
    EXPECT(std::abs(old_count / seconds - 60) < 0.1 && std::abs(new_count / seconds - 60) < 0.1,
           "output rates differ at %d fps", fps);
    EXPECT(new_ms <= 21 && new_ms < old_ms, "high simulated submission delay at %d fps", fps);
  }
}

// Model a FIFO compositor with a 3 ms latch, sweeping a full panel refresh.
// The two paths have the same copy and synthesis costs. Only the order changes.
static void CompareRealFirst() {
  constexpr uint64_t tick = 16666667, latch = 3000000, copy = 300000, total = 4000000;
  constexpr int phases = 16, warmup = 60, frames = 600;
  for (bool fast : {false, true}) {
    std::vector<uint64_t> submits, shown;
    int outputs = 0;
    for (int phase = 0; phase < phases; ++phase) {
      DeckPacer clock;
      const uint64_t offset = tick * (2 * phase + 1) / (2 * phases);
      uint64_t last = 0, scanout = 0;
      for (int i = 0; i < warmup + frames; ++i) {
        const uint64_t issue = 1000000000000ull + 2 * tick * i;
        if (clock.Observe(issue, 60) != DeckPacer::Mode::kFill) continue;
        const auto p = clock.Schedule(issue, last != 0, last > issue, fast);
        const auto send = [&](uint64_t when, bool real) {
          const uint64_t next = ((when + latch - offset) / tick + 1) * tick + offset;
          scanout = std::max(scanout + tick, next);
          last = when;
          if (i < warmup) return;
          ++outputs;
          if (real) {
            submits.push_back(when - issue);
            shown.push_back(scanout - issue);
          }
        };
        const uint64_t copied = issue + copy, done = issue + total;
        if (p.generated_ns) clock.Complete(issue, done);
        if (p.ahead > 0) {
          send(std::max(copied, p.real_ns), true);
          send(std::max(done, DeckPacer::PredictionDeadline(issue, copied, p.generated_ns)), false);
        } else {
          if (p.generated_ns) send(std::max(done, p.generated_ns), false);
          send(std::max(p.generated_ns ? done : copied, p.real_ns), true);
        }
      }
    }
    EXPECT(outputs == phases * frames * 2, "the 30 fps path did not fill every tick");
    EXPECT(submits.size() == phases * frames, "lost a real frame");
    if (submits.empty()) continue;
    const auto p95 = [](std::vector<uint64_t>& values) {
      std::sort(values.begin(), values.end());
      return values[(values.size() * 95 - 1) / 100];
    };
    const uint64_t submit = p95(submits), display = p95(shown);
    printf("model 30 -> 60, %s: submit p95 %.1f ms, FIFO p95 %.1f ms\n",
           fast ? "real first" : "interpolation", double(submit) * 1e-6, double(display) * 1e-6);
    EXPECT(submit == (fast ? copy : total + tick), "unexpected real submission time");
    EXPECT(display > submit + latch && display <= submit + latch + tick, "queued more than one refresh");
  }
}

static void TestOverlay() {
  StatusInfo status;
  status.state = "active";
  status.real_fps = 44.9f;
  status.shown_fps = 89.2f;
  status.fps_cap = 44.95f;
  status.multiplier = 2;
  status.latency_ms = 29.4f;
  const auto says = [&](uint32_t level, float watts, const char* expected) {
    const std::string text = OverlayText(status, level, watts);
    EXPECT(text == expected, "the overlay says '%s', not '%s'", text.c_str(), expected);
    for (const char c : text) EXPECT(c == ' ' || c == kAccent || Glyph(c), "no shape for '%c'", c);
  };
  says(1, 11, "45 > \t89\t FPS");
  says(2, 11.24f, "45 > \t89\t FPS  45x2  29 MS  11.2 W");
  says(2, 0, "45 > \t89\t FPS  45x2  29 MS");
  status.fps_cap = status.latency_ms = 0;
  says(2, 0, "45 > \t89\t FPS  x2");
  status.fps_cap = status.target_fps = status.shown_fps = 60;
  status.submit_p95_ms = 21.3f;
  says(2, 0, "45 > \t60\t FPS  P95 21 MS");
  status.submit_p95_ms = 0.4f;
  says(2, 0, "45 > \t60\t FPS  P95 0.4 MS");
  status.submit_p95_ms = 0.036f;
  says(2, 0, "45 > \t60\t FPS  P95 0.04 MS");
  status.state = "native";
  says(1, 0, "45 FPS");
  says(2, 8, "45 FPS  8.0 W");
  for (char digit = '0'; digit <= '9'; ++digit) EXPECT(Glyph(digit), "no shape for %c", digit);

  EXPECT(TextScale(270) == 1 && TextScale(720) == 2 && TextScale(800) == 2 && TextScale(1080) == 3 && TextScale(2160) == 5, "scales");
  const TextBox box = DrawText("1\t1", 2);
  EXPECT(box.width == 2 * (2 * 6 - 1 + 2 * kTextPad) && box.height == 2 * kTextHeight && box.ink.size() == size_t(box.width) * box.height,
         "the box is %u x %u", box.width, box.height);
  size_t inks[3] = {};
  for (const uint8_t ink : box.ink) ++inks[ink];
  EXPECT(inks[TextBox::kText] == 10 * 4 && inks[TextBox::kSecond] == 10 * 4, "%zu and %zu dots", inks[1], inks[2]);
  EXPECT(DrawText("", 2).width == 0 && DrawText("\t", 2).width == 0, "a box for nothing");
}

// The real must lead on *every* pair, including fractional real-only slots.
// A change to interpolation must never replay the same motion backwards.
static void TestRealFirst() {
  using Mode = DeckPacer::Mode;
  EXPECT(DeckPacer::PredictionDeadline(100, 102, 116) == 118, "ignored submission time");
  EXPECT(DeckPacer::PredictionDeadline(100, 123, 116) == 120, "uncapped prediction delay");
  EXPECT(DeckPacer::PredictionDeadline(100, 99, 116) == 116, "non-monotonic clock moved a prediction");
  for (double hz : {0., 59.94, 60., 90.}) {
    for (int input = 29; input <= 59; ++input) {
      const double fps = input == 29 ? 29.97 : double(input);
      DeckPacer clock;
      uint64_t now = 1000000000000, sent = 0, start = 0;
      unsigned fills = 0, predictions = 0, direct = 0;
      for (int frame = 0; frame < 1860; ++frame) {
        if (frame == 60) start = now;
        now += uint64_t(std::llround(1e9 / fps));
        if (clock.Observe(now, hz, true) != Mode::kFill) continue;
        const auto p = clock.Schedule(now, sent != 0, sent > now, true);
        clock.Submitted(now + 300000);
        if (p.generated_ns) clock.Submitted(p.generated_ns + 300000);
        if (frame >= 60 && p.real_ns == now && (p.ahead || p.direct)) ++direct;
        if (p.ahead > 0) {
          const uint64_t middle = std::min(clock.period_ns(), uint64_t(std::llround(1e9 / fps)) / 2);
          EXPECT(p.real_ns == now && p.generated_ns == now + middle, "wrong order or deadline");
          EXPECT(p.ahead >= 0.4f && p.ahead <= 0.55f, "unbounded prediction");
          EXPECT(std::abs(p.ahead - 0.5f) < 0.002, "incorrect horizon");
          if (frame >= 60) ++predictions;
        }
        if (p.generated_ns) {
          if (frame >= 60) ++fills;
          clock.Complete(now, now + 4000000);
        }
        sent = std::max({p.real_ns, p.generated_ns, now + 4000000});
      }
      const double target = std::min(DeckPacer::Target(hz), 2 * fps);
      const double rate = (1800 + fills) * 1e9 / double(now - start);
      EXPECT(std::abs(rate - target) < .15, "%.2f -> %.2f (expected %.2f)", fps, rate, target);
      if (fps <= 31) EXPECT(predictions > 1600, "not predicting at %.2f fps", fps);
      EXPECT(predictions == fills && predictions > 0 && direct == 1800,
             "at %.2f fps: %u predictions, %u fills, %u real-first", fps, predictions, fills, direct);
    }
  }
  DeckPacer clock;
  uint64_t now = 1000000000000;
  const auto step = [&](int ms, bool enabled = true, bool backlog = false, double hz = 60) {
    now += uint64_t(ms) * 1000000;
    if (clock.Observe(now, hz, enabled) != Mode::kFill) return DeckPacer::Plan{};
    return clock.Schedule(now, true, backlog, enabled);
  };
  for (int i = 0; i < 15; ++i) step(33);
  EXPECT(step(33).ahead > 0, "no steady 30 fps prediction");
  const auto bridge = step(33, false);
  EXPECT(!bridge.generated_ns && !bridge.skipped && bridge.real_ns <= now, "time went backwards on toggle");
  const auto plain = step(33, false);
  EXPECT(!plain.ahead && plain.generated_ns && plain.real_ns > plain.generated_ns, "could not restore interpolation");
  EXPECT(step(33).ahead > 0, "failed to re-enable");
  EXPECT(!step(47).generated_ns, "extrapolated across a hitch");
  for (int i = 0; i < 16; ++i) step(33);
  EXPECT(!step(62).generated_ns, "predicted across a 62 ms gap");
  const auto resumed = step(33);
  EXPECT(resumed.ahead > 0 && resumed.real_ns == now, "one hitch delayed the next good real frame");
  EXPECT(!step(73).generated_ns, "predicted across a second gap");
  for (int i = 0; i < 4; ++i) EXPECT(!step(33).ahead, "ignored two hitches in the same window");
  for (int i = 0; i < 12; ++i) step(33);
  EXPECT(step(33).ahead > 0, "did not recover at stable 30 fps");
  const auto backed = step(33, true, true);
  EXPECT(backed.skipped && !backed.generated_ns && !backed.real_ns, "queued a prediction behind a real");
  for (int i = 0; i < 40; ++i) EXPECT(!step(33, true, false, 40).ahead, "prediction at 40 Hz");
  for (int i = 0; i < 80; ++i) EXPECT(!step(i % 2 ? 23 : 44).ahead, "predicted unstable motion");
  for (int i = 0; i < 64; ++i) EXPECT(!step(42).ahead, "predicted below 24 fps");
  for (int i = 0; i < 40; ++i) step(20);
  for (int i = 0; i < 60; ++i) {
    const auto blocked = step(20, true, true);
    EXPECT(!blocked.direct && !blocked.ahead, "fast real overtook an older present");
  }
  for (int i = 0; i < 600; ++i) {
    const auto mode = clock.Observe(now += 16666667, 60, true);
    if (i >= 12) EXPECT(mode == Mode::kNative, "manufactured extras at 60 fps");
  }
}

// No fixed-rate segments. The game continually moves between 30 and 60 fps
// while the cost of a generated frame changes independently of the game.
static void TestContinuousRate() {
  using Mode = DeckPacer::Mode;
  for (double hz : {60.0, 90.0}) {
    DeckPacer clock;
    std::mt19937 rng(unsigned(hz) + 43);
    constexpr uint64_t start = 1000000000000ull;
    constexpr int frames = 12000;
    uint64_t now = start, ready = 0;
    bool prior_fill = false;
    int fills = 0, predictions = 0, native = 0, busy = 0, late = 0;
    for (int frame = 0; frame < frames; ++frame) {
      const double noise = (int(rng() % 1001) - 500) / 500.0;
      const double fps = 45.0 + 14.5 * std::sin(frame * 0.0071) + 0.5 * noise;
      now += uint64_t(1e9 / fps);
      const Mode mode = clock.Observe(now, hz, true);
      if (mode != Mode::kFill) {
        native += mode == Mode::kNative;
        busy += mode == Mode::kBusy;
        ready = 0;
        continue;
      }
      const auto plan = clock.Schedule(now, ready != 0, ready > now, true, !prior_fill);
      clock.Submitted(now + 300000);
      if (plan.generated_ns) clock.Submitted(plan.generated_ns + 300000);
      prior_fill = plan.generated_ns != 0;
      ready = std::max(now + 1000000, plan.real_ns);
      late += plan.skipped;
      if (!prior_fill) continue;
      ++fills;
      const uint64_t work = 2000000 + rng() % 5000001;
      clock.Complete(now, now + work + 1000000, work);
      if (plan.ahead > 0) {
        ++predictions;
        EXPECT(plan.real_ns == now, "held real for a prediction");
        ready = plan.generated_ns;
      }
    }
    const double rate = (frames + fills) * 1e9 / double(now - start);
    EXPECT(native > 100 && predictions > 0.98 * fills && !busy,
           "unexpected modes at %.0f Hz: %d native, %d predicted, %d fills, %d paused",
           hz, native, predictions, fills, busy);
    EXPECT(rate >= 58.0 && rate <= 60.25, "continuous input at %.0f Hz: %.2f fps", hz, rate);
    printf("Continuous %.0f Hz: %.3f fps, %d native, %d filled (%d predicted), %d skipped, %d paused\n",
           hz, rate, native, fills, predictions, late, busy);
  }
}

// A one-frame phase shift must not discard the fraction accumulated at 59.
static void TestNativeBoundary() {
  using Mode = DeckPacer::Mode;
  for (double panel : {59.94, 60., 90.}) {
    for (int fps : {55, 57, 58, 59, 60}) {
      DeckPacer clock;
      const uint64_t start = 10000000000;
      std::mt19937 rng(934);
      int predictions = 0, real_only = 0, paused = 0, native = 0;
      bool previous = false;
      for (int i = 0; i < fps * 61; ++i) {
        const uint64_t now = start + uint64_t(i) * 1000000000 / fps + rng() % 2400001;
        const Mode mode = clock.Observe(now, panel, true);
        if (i >= fps) {
          native += mode == Mode::kNative;
          paused += mode == Mode::kBusy;
        }
        if (mode != Mode::kFill) {
          previous = false;
          continue;
        }
        const auto plan = clock.Schedule(now, previous, false, true);
        previous = true;
        clock.Submitted(now + 300000);
        if (plan.generated_ns) clock.Submitted(plan.generated_ns + 300000);
        if (plan.generated_ns) clock.Complete(now, now + 5000000, 4000000);
        if (i >= fps) {
          predictions += plan.ahead > 0;
          real_only += plan.direct;
        }
      }
      const double expected = std::max(0., DeckPacer::Target(panel) - fps) * 60;
      EXPECT(std::abs(predictions - expected) < 8 && !paused,
             "%d fps at %.2f Hz: %d predictions in 60s, expected %.1f", fps, panel, predictions, expected);
      if (fps < 60) EXPECT(predictions + real_only > fps * 59, "%d fps spent %d frames native", fps, native);
      else EXPECT(native > fps * 59 && !predictions, "oscillated at 60 fps: %d native", native);
    }
  }
  // A short catch-up frame after a delayed wake-up is bad input for
  // prediction. It must not delay the next real by an interpolation tick.
  for (int fps : {44, 50, 55, 58, 59}) {
    DeckPacer clock;
    bool previous = false;
    int direct = 0, extras = 0, held = 0;
    uint64_t last = 0;
    for (int i = 0; i < 30 * fps; ++i) {
      const uint64_t jitter = i % 31 == 7 || i % 31 == 10 ? 6500000 : 0;
      const uint64_t now = 10000000000 + uint64_t(i) * 1000000000 / fps + jitter;
      if (clock.Observe(now, 60, true) != Mode::kFill) {
        previous = false;
        continue;
      }
      const auto p = clock.Schedule(now, previous, false, true);
      direct += p.direct || p.ahead > 0;
      held += p.real_ns > now;
      clock.Submitted(now + 300000);
      if (p.generated_ns) {
        ++extras;
        EXPECT(p.ahead > 0 && previous && now - last >= 13500000, "predicted across a short catch-up frame");
        clock.Complete(now, now + 4000000, 3000000);
        clock.Submitted(p.generated_ns + 300000);
      }
      previous = true;
      last = now;
    }
    EXPECT(!held && direct >= fps * 27 && extras > 0,
           "jitter at %d fps: %d held, %d direct, %d extras", fps, held, direct, extras);
  }
}

// A late presenter can release multiple queued frames in a burst. Without
// present_wait, a blind 60 fps clock could leave them in the FIFO forever.
static void TestFifoBurst() {
  for (double hz : {60., 90.}) {
    for (int fps : {30, 35, 40, 44, 50, 55, 59}) {
      DeckPacer clock;
      uint64_t now = 1000000000000, free_at = 0;
      const uint64_t panel = uint64_t(std::llround(1e9 / hz));
      const auto send = [&](uint64_t at) {
        clock.Submitted(at);
        free_at = std::max(free_at, at) + panel;
      };
      int drained = 0, extras = 0;
      for (int i = 0; i < fps * 15; ++i) {
        now += uint64_t(std::llround(1e9 / fps));
        if (clock.Observe(now, hz, true) != DeckPacer::Mode::kFill) continue;
        if (i == fps * 2) {
          // Three handoffs just before the next real. No display callback.
          for (int n = 3; n; --n) send(now - n * 200000);
        }
        auto p = clock.Schedule(now, i > 0, false, true);
        EXPECT(!p.real_ns || p.real_ns == now, "held the real after a burst");
        if (p.skipped && i >= fps * 2) ++drained;
        if (i >= fps * 6) {
          EXPECT(free_at < now + panel + 2500000, "FIFO still behind at %d fps on %.0f Hz", fps, hz);
          extras += p.generated_ns != 0;
        }
        send(now + 300000);
        if (p.generated_ns) {
          clock.Complete(now, now + 4300000, 4000000);
          send(p.generated_ns + 300000);
        }
      }
      // The 90 Hz panel may clear the burst before the next extra is due.
      EXPECT((hz > 60 || drained) && drained <= 4, "%d drains after a burst at %d fps on %.0f Hz", drained, fps, hz);
      EXPECT(std::abs(extras - 9 * (60 - fps)) <= 1, "failed to refill at %d fps on %.0f Hz", fps, hz);
    }
  }
}

static void TestChangingCost() {
  using Mode = DeckPacer::Mode;
  using Pressure = DeckPacer::Pressure;
  // Cost after reducing the motion grid. The full grid would already have
  // hit the three-strike pause. Vary the real intervals around each rate.
  for (bool predict : {false, true}) for (int fps = 32; fps <= 46; ++fps) {
    DeckPacer clock;
    uint64_t now = 1000000000000ull;
    int filled = 0, recovered = 0, skipped = 0, paused = 0;
    for (int i = 0; i < 22 * fps; ++i) {
      const bool heavy = i < 16 * fps;
      now += 1000000000ull / fps + (i % 5 == 0 ? 400000 : 0) - (i % 5 == 2 ? 400000 : 0);
      if (clock.Observe(now, 60, predict) != Mode::kFill) {
        if (i >= fps) ++paused;
        continue;
      }
      const auto plan = clock.Schedule(now, true, false, predict);
      if (plan.skipped) {
        ++skipped;
        EXPECT(heavy && plan.real_ns == (predict ? now : 0) && plan.direct == predict &&
                   clock.predicting() == predict && !plan.generated_ns,
               "held a real while shedding load at %d fps", fps);
      }
      if (!plan.generated_ns) continue;
      if (i >= fps && heavy) ++filled;
      if (i >= 17 * fps) ++recovered;
      EXPECT(bool(plan.ahead) == predict, "wrong order after reducing flow at %d fps", fps);
      clock.Complete(now, now + (heavy ? 19500000 : 5500000), heavy ? 18000000 : 4000000, true);
    }
    const double output = fps + filled / 15.0;
    EXPECT(!paused && output >= (fps < 35 ? 55.9 : 59.8) && output <= 60.2,
           "marginal GPU at %d fps: %.2f output, %d paused", fps, output, paused);
    EXPECT(fps >= 35 || skipped, "did not shed adjacent fills at %d fps", fps);
    EXPECT(std::abs(fps + recovered / 5.0 - 60) <= 0.21, "slow recovery at %d fps", fps);
  }
  // Above budget at 30 fps, keep real-first strict. Re-test a mild GPU
  // overrun within two seconds, and let a native scene end the GPU pause.
  DeckPacer clock;
  uint64_t now = 1000000000000ull;
  for (int i = 0; i < 18; ++i) clock.Observe(now += 33333333, 60);
  for (int pass = 0; pass < 4; ++pass) {
    clock.Schedule(now, false, false, true);
    for (int i = 0; i < 3; ++i) {
      clock.Observe(now += 33333333, 60);
      const auto plan = clock.Schedule(now, true, false, true);
      EXPECT(plan.ahead > 0, "real-first order lost on retry");
      clock.Complete(now, now + 19500000, 18000000);
    }
    EXPECT(clock.Observe(now += 33333333, 60) == Mode::kBusy && clock.pressure() == Pressure::kGpu,
           "prediction overrun was ignored");
    if (pass == 3) break;
    for (int i = 0; i < 61; ++i) clock.Observe(now += 33333333, 60);
    EXPECT(clock.mode() == Mode::kFill, "late retry after slight GPU overrun");
  }
  for (int i = 0; i < 9; ++i) clock.Observe(now += 16666667, 60);
  EXPECT(clock.mode() == Mode::kNative && clock.pressure() == Pressure::kNone, "stale GPU warning at native rate");
  for (int i = 0; i < 9; ++i) clock.Observe(now += 27027027, 60);
  EXPECT(clock.mode() == Mode::kFill, "old GPU pause survived native scene");
  // A delayed FIFO confirmation and GPU work are different signals.
  // Drain a tick, but never use a coarser grid to mask a blocking driver.
  clock.Schedule(now, false, false);
  clock.Presented(now - 60000000, now - 34000000);
  clock.Presented(now - 27000000, now);
  clock.Complete(now, now + 19500000, 18000000, true);
  bool drained = false;
  for (int i = 0; i < 3; ++i) {
    clock.Observe(now += 27027027, 60);
    const auto plan = clock.Schedule(now, true, false);
    drained |= plan.skipped && !plan.real_ns && !plan.generated_ns;
  }
  EXPECT(drained && clock.mode() == Mode::kFill, "did not drain a marginal pass after two FIFO delays");
  for (int i = 0; i < 3; ++i) {
    clock.Complete(now, now + 19500000, 3000000, true);
    clock.Returned(now, now + 43000000);
    clock.Observe(now += 45000000, 60);
  }
  EXPECT(clock.pressure() == Pressure::kDisplay, "blocking driver hidden by grid reduction");
  for (int i = 0; i < 10; ++i) clock.Observe(now += 16666667, 60);
  EXPECT(clock.pressure() == Pressure::kDisplay, "native rate cleared a display cooldown");
}

static void TestDeckPressure() {
  using Mode = DeckPacer::Mode;
  using Pressure = DeckPacer::Pressure;
  EXPECT(DeckPacer::WorkNs(200, 240, 64, 2.5) == 100, "wrong GPU timestamp scale");
  EXPECT(DeckPacer::WorkNs(0xfffffff8, 12, 32, 2) == 40, "failed 32-bit wrap");
  EXPECT(DeckPacer::WorkNs(UINT64_MAX - 7, 12, 64, 2) == 40, "failed 64-bit wrap");
  EXPECT(!DeckPacer::WorkNs(1, 2, 0, 1) && !DeckPacer::WorkNs(1, 2, 65, 1) &&
         !DeckPacer::WorkNs(1, 2, 32, 0) && !DeckPacer::WorkNs(100, 99, 64, 1),
         "an invalid timestamp was accepted");
  uint64_t now = 1000000000000ull;
  DeckPacer clock;
  auto step = [&](int fps = 44) { return clock.Observe(now += 1000000000ull / fps, 60); };
  for (int i = 0; i < 24; ++i) step();
  clock.Schedule(now, false, false);
  int fills = 0;
  for (int i = 0; i < 440; ++i) {
    EXPECT(step() == Mode::kFill, "false cooldown on a late fence at 44 fps");
    auto plan = clock.Schedule(now, true, true, true, true);
    EXPECT(!plan.ahead && !plan.skipped, "overlapped prediction or rejected a real-only predecessor");
    if (plan.generated_ns) {
      ++fills;
      clock.Complete(now, now + 19000000, 3000000);
    }
  }
  EXPECT(fills >= 159 && fills <= 161, "44 fps failed fractional pacing: %d fills", fills);
  // A measured 18 ms interpolation every second or third game frame
  // finishes ahead of the following 44 fps input. It must not trip a pause.
  for (int i = 0; i < 88; ++i) {
    if (step() != Mode::kFill) {
      EXPECT(false, "sparse 18 ms work with headroom paused at 44 fps");
      break;
    }
    const auto p = clock.Schedule(now, true, false, true);
    if (p.generated_ns) clock.Complete(now, now + 19500000, 18000000);
  }
  // Only isolated, measured fills receive headroom. Keep at least 2 ms
  // before the next game frame, and retain the original 30 fps cutoff.
  const auto check_guard = [](int fps, int spacing, uint64_t elapsed, uint64_t gpu, const char* context) {
    DeckPacer guard;
    const uint64_t frame = 1000000000ull / fps;
    uint64_t at = 10000000000;
    for (int i = 0; i < 20; ++i) guard.Observe(at += frame, 60);
    for (int i = 0; i < 3; ++i) {
      guard.Complete(at, at + elapsed, gpu);
      for (int j = 0; j < spacing; ++j) guard.Observe(at += frame, 60);
    }
    EXPECT(guard.mode() == Mode::kBusy, "missing overload protection for %s", context);
  };
  check_guard(30, 1, 19500000, 18000000, "30 fps");
  check_guard(44, 2, 21500000, 18000000, "insufficient time to the next real");
  check_guard(44, 2, 19500000, 0, "unavailable timestamps");
  check_guard(44, 1, 19500000, 18000000, "consecutive fills");
  check_guard(40, 2, 22000000, 21100000, "over 1.25 ticks on the GPU");
  for (int i = 0; i < 3; ++i) {
    clock.Complete(now, now + 21000000, 18000000);
    step();
  }
  EXPECT(clock.mode() == Mode::kBusy && clock.pressure() == Pressure::kGpu,
         "genuinely expensive GPU work must still back off");
  for (int i = 0; i < 52; ++i) step();
  EXPECT(clock.mode() == Mode::kFill && clock.pressure() == Pressure::kNone, "did not resume from GPU pause");
  for (int i = 0; i < 3; ++i) {
    clock.Complete(now, now + 50000000, 2000000);
    step();
  }
  EXPECT(clock.mode() == Mode::kBusy && clock.pressure() == Pressure::kQueue,
         "short shader time concealed a stalled queue");
  clock = {};
  for (int i = 0; i < 20; ++i) step();
  for (uint64_t gpu : {0, 0, 20000000}) {
    clock.Complete(now, now + 22000000, gpu);
    step();
  }
  EXPECT(clock.pressure() == Pressure::kQueue, "one GPU sample requested a lower detail level");
  for (Pressure cause : {Pressure::kDisplay, Pressure::kImage, Pressure::kQueue}) {
    clock = {};
    for (int i = 0; i < 20; ++i) step(30);
    for (int i = 0; i < 8; ++i) {
      clock.Miss(now, Pressure::kNone);
      EXPECT(step(30) == Mode::kFill, "an intentional gap triggered a pause");
    }
    for (int i = 0; i < 6; ++i) {
      clock.Miss(now, cause);
      step(30);
    }
    EXPECT(clock.mode() == Mode::kBusy && clock.pressure() == cause && *clock.reason(), "wrong reported pause");
  }
  clock = {};
  for (int i = 0; i < 18; ++i) step(30);
  clock.Schedule(now, false, false, true);
  step(30);
  auto blocked = clock.Schedule(now, true, true, true, true);
  EXPECT(blocked.skipped && !blocked.ahead, "real-first present overtook an outstanding real");
}

// Confirmations are asynchronous. A late callback from a previous mode
// must not re-arm alignment on a newly active swapchain.
static void TestDeckPhase() {
  constexpr uint64_t tick = 16666667;
  uint64_t now = 10000000000;
  DeckPacer clock;
  const auto step = [&](double hz, bool predict) {
    clock.Observe(now += 2 * tick, hz, predict);
    clock.Schedule(now, true, false, predict);
  };
  const auto train = [&](double hz, bool predict) {
    for (int i = 0; i < 8; ++i) {
      step(hz, predict);
      clock.Presented(now - 10000000, now);
    }
  };
  for (int i = 0; i < 12; ++i) step(60, true);
  const uint64_t old = now;
  for (int i = 0; i < 5; ++i) {
    step(60, true);
    clock.Presented(now - 10000000, now);
    EXPECT(clock.phase_locked() == (i == 4), "wrong lock state after %d confirmations", i + 1);
  }
  step(60, true);
  clock.Presented(now - 10000000, now - 3500000);
  EXPECT(!clock.phase_locked(), "retained a discontinuous display phase");
  train(60, true);
  EXPECT(clock.phase_locked(), "did not reacquire phase");
  for (int i = 0; i < 3; ++i) step(60, true);
  EXPECT(!clock.phase_locked(), "stale display phase");
  for (int i = 0; i < 6; ++i) clock.Presented(old + i * tick, old + i * tick + 5000000);
  EXPECT(!clock.phase_locked(), "incorporated old confirmations");
  train(60, true);
  step(90, true);
  EXPECT(!clock.phase_locked(), "kept phase on panel switch");
  train(90, true);
  EXPECT(!clock.phase_locked(), "aligned 90 Hz to 60 Hz");
  train(60, true);
  EXPECT(clock.phase_locked(), "failed to track 60 Hz again");
  train(60, false);
  EXPECT(!clock.phase_locked(), "prediction timing leaked into interpolation");

  // Two equal and opposite wake-up errors should leave the middle stable.
  DeckPacer jitter;
  int samples = 0;
  for (int i = 0; i < 300; ++i) {
    now += i % 2 ? 32000000 : 34000000;
    if (jitter.Observe(now, 60, true) != DeckPacer::Mode::kFill) continue;
    auto p = jitter.Schedule(now, true, false, true);
    EXPECT(p.real_ns == now && (p.direct || p.ahead), "held real under alternating jitter");
    if (!p.generated_ns) continue;
    EXPECT(p.generated_ns - now == 16500000 && p.ahead <= .55f, "prediction followed wake-up jitter");
    ++samples;
  }
  EXPECT(samples >= 275, "lost predictions with alternating wake times");
}

static void TestContinuousSearch() {
  DeckPacer clock;
  uint64_t now = 10000000000;
  const auto step = [&](uint64_t dt, double hz = 60, bool allow = true) {
    now += dt;
    if (clock.Observe(now, hz, allow) != DeckPacer::Mode::kFill) return DeckPacer::Plan{};
    auto plan = clock.Schedule(now, true, false, allow);
    if (plan.short_search) {
      EXPECT(plan.ahead > 0 && plan.real_ns == now, "short search without an immediate real");
      EXPECT(plan.generated_ns > now && plan.generated_ns <= now + 16666667, "extra prediction delay");
    }
    return plan;
  };
  for (int i = 0; i < 40; ++i) EXPECT(!step(22727273).short_search, "short search at 44 fps");
  EXPECT(!step(33333333).short_search && !step(33333333).short_search, "short search on a single drop");
  int light = 0;
  for (int i = 0; i < 120; ++i) light += step(i % 2 ? 33000000 : 33666666).short_search;
  EXPECT(light >= 115, "only %d continuous predictions near 30 fps", light);
  EXPECT(!step(62000000).short_search && !step(33333333).short_search, "short search over a hitch");
  for (int i = 0; i < 20; ++i) EXPECT(!step(25000000).short_search, "short search after recovery to 40 fps");
  for (int i = 0; i < 20; ++i) EXPECT(!step(33333333, 60, false).short_search, "short search in interpolation");
  for (int i = 0; i < 20; ++i) EXPECT(!step(33333333, 90).short_search, "short search off 60 Hz");
}

static void TestDisplayLead() {
  constexpr uint64_t tick = 16666667;
  DeckPacer clock;
  uint64_t now = 10000000000;
  const auto step = [&](uint64_t latency) {
    now += 2 * tick;
    if (clock.Observe(now, 60, true) != DeckPacer::Mode::kFill) return;
    const auto plan = clock.Schedule(now, true, false, true);
    EXPECT(plan.real_ns == now, "changed a real deadline while learning the display lead");
    clock.Presented(now - latency, now);
  };
  for (int i = 0; i < 24; ++i) step(9000000);
  EXPECT(clock.phase_locked() && clock.display_lead_ns() == 4500000, "bad initial lead");
  step(1000000);
  clock.Presented(now - 1000000, now);
  EXPECT(clock.display_lead_ns() == 4500000, "counted a duplicate confirmation");
  step(2000000);
  EXPECT(clock.display_lead_ns() == 3250000, "did not retain headroom on the slower confirmation");
  step(1000000);
  EXPECT(clock.display_lead_ns() == 2500000, "missing display lead floor");
  DeckPacer stale = clock;
  stale.Observe(now + 5 * tick, 60, true);
  EXPECT(!stale.phase_locked() && stale.display_lead_ns() == 4500000, "stale fast lead");
  for (int i = 0; i < 3; ++i) step(tick + 6000000);
  for (int i = 0; i < 6; ++i) step(1000000);
  EXPECT(clock.display_lead_ns() == 3500000, "lost queue protection after fast confirmations");
}

// On a 60 Hz display a fixed 40 fps game alternates between two phases.
// A consistently obstructed real can hide behind an on-time one forever.
static void TestAlternatingQueue() {
  constexpr uint64_t tick = 16666667, latch = 6000000;
  int late = 0, fills = 0;
  for (uint64_t phase = 0; phase < 16; ++phase) {
    const uint64_t offset = (2 * phase + 1) * tick / 32;
    DeckPacer clock;
    uint64_t last = 0;
    std::deque<std::pair<uint64_t, uint64_t>> confirmations;
    bool prev = false;
    for (int i = 0; i < 900; ++i) {
      const uint64_t now = 1000000000000ull + uint64_t(i) * 25000000;
      while (!confirmations.empty() && confirmations.front().second <= now) {
        clock.Presented(confirmations.front().first, confirmations.front().second);
        confirmations.pop_front();
      }
      if (clock.Observe(now, 60, true) != DeckPacer::Mode::kFill) continue;
      const auto plan = clock.Schedule(now, prev, false, true);
      prev = true;
      EXPECT(plan.real_ns == now, "held real at 40 fps");
      const auto submit = [&](uint64_t at) {
        clock.Submitted(at);
        last = std::max(last + 1, (at + latch - offset) / tick + 1);
        return last * tick + offset;
      };
      const uint64_t sent = now + 300000;
      const uint64_t shown = submit(sent);
      confirmations.emplace_back(sent, shown);
      if (i >= 300) {
        late += shown - sent > tick + latch;
        fills += plan.ahead > 0;
      }
      if (plan.ahead > 0) {
        clock.Complete(now, sent + 5000000, 5000000);
        submit(DeckPacer::PredictionDeadline(now, sent, plan.generated_ns));
      }
    }
  }
  EXPECT(late < 96, "40 fps queue obstructed %d of 9600 real frames", late);
  EXPECT(std::abs(fills - 4800) < 16, "40 fps steady output lost cadence: %d fills", fills);
}

static void TestDeckBudget() {
  using Risk = DeckBudget::Risk;
  DeckBudget budget;
  uint64_t now = 1000000000;
  auto step = [&](uint64_t wait, uint64_t dt = 33333333) {
    budget.Wait(wait);
    return budget.Observe(now += dt, true);
  };
  for (int i = 0; i < 900; ++i) {
    step(i % 6 ? 8000000 : 500000);
    EXPECT(!budget.Probe(), "isolated waits must not disturb capped 30");
  }
  step(0);
  for (int i = 0; i < 6; ++i) step(8000000);
  EXPECT(budget.Probe() && !budget.Probe(), "expected a single recovery probe");
  EXPECT(!step(0, 21000000) && !step(0) && !step(0), "transitional interval counted");
  for (int i = 0; i < 90; ++i) {
    step(9000000);
    EXPECT(!budget.Probe(), "early retry against a fixed 30 fps cap");
  }
  for (int i = 0; i < 6; ++i) step(9000000);
  EXPECT(budget.Probe(), "persistent acquisition pressure no longer probed");
  EXPECT(!step(0) && !step(0, 26000000) && step(0, 24000000), "recovery not observed");
  for (int i = 0; i < 210; ++i) {
    step(12000000, 25000000);
    EXPECT(!budget.Probe(), "fractional cadence hit near-30 probe");
  }

  auto sample = [&](uint64_t cost) {
    budget.Completed(now, now + cost);
    now += 33333333;
  };
  for (int i = 0; i < 3; ++i) sample(8000000);
  EXPECT(budget.Forecast(now, now + 16666667) == Risk::kUnknown, "cold budget");
  sample(8000000);
  EXPECT(budget.Forecast(now, now + 16666667) == Risk::kSafe, "affordable prediction");
  EXPECT(budget.Forecast(now, now + 7000000) == Risk::kLate, "real driver ate the budget");
  sample(20000000);
  EXPECT(budget.Forecast(now, now + 14500000) == Risk::kLate, "jitter margin missing");
  for (int i = 0; i < 10; ++i) sample(12000000);
  EXPECT(budget.Forecast(now, now + 14500000) == Risk::kSafe, "stale cost retained");
  EXPECT(budget.Forecast(now + 2000000000, now + 2016000000) == Risk::kUnknown, "expired history");
  budget.Observe(now, false);
  EXPECT(budget.Forecast(now, now + 16666667) == Risk::kUnknown, "mode reset");
}

int main() {
  TestDeck17();
  TestRealFrameClock();
  TestFixedCaps();
  TestOrderedHandoff();
  TestFractionalArrivals();
  TestDeck13();
  TestDeckTiming();
  TestDeck12();
  TestDeckBudget();
  TestContinuousSearch();
  TestDisplayLead();
  TestAlternatingQueue();
  TestDeck();
  TestDeckPhase();
  TestDeckPressure();
  TestChangingCost();
  TestContinuousRate();
  TestNativeBoundary();
  TestFifoBurst();
  TestRealFirst();
  CompareSubmission();
  CompareRealFirst();
  TestOverlay();
  TestProbe();
  TestTrim();
  TestTuner();
  printf(g_failed ? "%d failed\n" : "units ok\n", g_failed);
  return g_failed ? 1 : 0;
}
