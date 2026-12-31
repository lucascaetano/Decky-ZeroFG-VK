// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string>
#include "deck_cadence.h"

namespace zfgl {

void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
uint64_t NowNs();                  // CLOCK_MONOTONIC
void SleepUntilNs(uint64_t when);  // CLOCK_MONOTONIC, absolute
bool ShortQueueRequested();

struct Settings {
  bool enabled = true;
  bool deck_60 = false;     // explicitly selected by the Deck plugin, independent of the saved manual settings
  bool predict_30 = false;  // saved key retained for real-first scheduling at 30..59 fps
  uint32_t deck_real_cap = 0;  // per-game input ceiling only, independent of the 60 Hz output
  uint32_t multiplier = 2;  // 1 = passthrough, 2..4
  double fps_cap = 0;       // cap on the game's real frames, 0 = none
  bool automatic = false;   // the layer picks the two above
  bool saver = false;       // and picks them for the battery: as few real frames as still fill the screen
  float refresh_hz = 0.0f;  // the panel's refresh, 0 = unknown
  bool refresh_forced = false;  // the user's word, not to be measured
  bool compat = false;      // force the engine's portable backend
  uint32_t overlay = 0;     // 1 = fps on the picture, 2 = with the mode, the delay and the consumption
  float watts = 0;          // what the device takes from its battery, as the plugin reads it, 0 = unknown

  uint64_t menu_until_ns = 0;
  bool Active() const { return enabled && multiplier >= 2; }
  bool operator==(const Settings&) const = default;
};

// The settings files the plugin writes: ZEROFG_CONFIG (the game's) and ZEROFG_RUNTIME (what the plugin reads from gamescope).
// Both are "key=value" lines. Poll() is cheap and re-reads a file only when it changed.
class ConfigWatcher {
 public:
  ConfigWatcher();
  const Settings& Poll(uint64_t now_ns);

 private:
  struct File {
    std::string path;
    int64_t mtime_ns = -1;
    int64_t size = -1;
    uint64_t inode = 0;
  };
  static bool Changed(File& file);
  static void Parse(const std::string& path, Settings& out);
  void Reload();

  File game_, runtime_, menu_;
  uint64_t next_menu_ns_ = 0;
  Settings settings_;
  uint64_t next_poll_ns_ = 0;
  bool loaded_ = false;
};

struct StatusInfo {
  uint32_t real_cap = 0;
  const char* state = "idle";  // active, native (the game fills the screen by itself), passthrough, unsupported
  std::string reason;
  uint32_t width = 0, height = 0, multiplier = 1;
  float real_fps = 0, shown_fps = 0, refresh_hz = 0, latency_ms = 0, gpu_ms = 0;
  float fps_cap = 0;
  bool automatic = false, measured = false;  // measured: refresh_hz comes from the display itself
  float target_fps = 0;  // nonzero for Dynamic 60 only
  float submit_p95_ms = 0, return_p95_ms = 0, hold_p95_ms = 0, display_p95_ms = 0;
  float generation_p95_ms = 0, completion_p95_ms = 0;
  float acquire_poll_p95_ms = 0, acquire_finite_p95_ms = 0, acquire_infinite_p95_ms = 0;
  float queue_lock_p95_ms = 0, synthetic_driver_p95_ms = 0, synthetic_late_p95_ms = 0;
  float pyramid_p95_ms = 0, search_p95_ms = 0, compose_p95_ms = 0;
  uint32_t poll_samples = 0, finite_samples = 0, infinite_samples = 0;
  uint32_t queue_samples = 0, synthetic_samples = 0, stage_samples = 0;
  uint32_t feedback_samples = 0, recovery_probes = 0, recovery_hits = 0;
  uint32_t budget_samples = 0, budget_risks = 0, budget_late = 0;
  uint32_t budget_hits = 0;
  uint32_t repeated = 0, rgba = 0, medium = 0, short_levels = 0, timed = 0;
  uint32_t late_pairs = 0, late_waits = 0, ontime_pairs = 0, ontime_waits = 0;
  float late_submit = 0, ontime_submit = 0, queue_end = 0, repeat_driver = 0, repeat_gpu = 0;
  bool menu = false;
  // Last complete gameplay window before Steam took focus, never menu FPS.
  float before_menu_real = 0, before_menu_shown = 0;
  DeckWindow cadence;
  uint32_t direct_reals = 0, predicted_frames = 0;  // successful real-first handoffs in this reporting interval
  bool phase_locked = false;  // stable display feedback on the 60 Hz grid
  float layer_p95_ms = 0;    // present entry through pacing, before status reporting
  uint32_t busy_slots = 0;
  const char* deck_mode = "";
  const char* deck_pressure = "";
  bool reduced_flow = false;
  uint32_t skipped = 0;
  const char* backend = "none";
};

// Atomically replaces ZEROFG_STATUS (JSON), which the plugin shows. No-op when the variable is unset.
void WriteStatus(const StatusInfo& info);

// Whether another process of the same game, by its status, shows a bigger picture right now. A launcher that stays open behind
// the game would generate frames nobody sees, and its status would take turns with the game's.
bool BiggerWindowElsewhere(uint32_t width, uint32_t height);

}  // namespace zfgl
