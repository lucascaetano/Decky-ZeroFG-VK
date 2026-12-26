// SPDX-License-Identifier: Apache-2.0
// The parts of the layer that need no Vulkan, against a simulated display and a simulated game.
#include <cstdio>
#include <functional>
#include <map>
#include <random>
#include <string>

#include "auto_tuner.h"
#include "overlay_text.h"
#include "refresh_probe.h"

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

int main() {
  TestOverlay();
  TestProbe();
  TestTrim();
  TestTuner();
  printf(g_failed ? "%d failed\n" : "units ok\n", g_failed);
  return g_failed ? 1 : 0;
}
