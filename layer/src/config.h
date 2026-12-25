// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string>

namespace zfgl {

void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
uint64_t NowNs();                  // CLOCK_MONOTONIC
void SleepUntilNs(uint64_t when);  // CLOCK_MONOTONIC, absolute

struct Settings {
  bool enabled = true;
  uint32_t multiplier = 2;  // 1 = passthrough, 2..4
  uint32_t fps_cap = 0;     // cap on the game's real frames, 0 = none
  float refresh_hz = 0.0f;  // the panel's refresh, 0 = unknown
  bool compat = false;      // force the engine's portable backend

  bool Active() const { return enabled && multiplier >= 2; }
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

  File game_, runtime_;
  Settings settings_;
  uint64_t next_poll_ns_ = 0;
};

struct StatusInfo {
  const char* state = "idle";  // active, passthrough, unsupported
  std::string reason;
  uint32_t width = 0, height = 0, multiplier = 1;
  float real_fps = 0, shown_fps = 0, refresh_hz = 0, latency_ms = 0, gpu_ms = 0;
  uint32_t skipped = 0;
  const char* backend = "none";
};

// Atomically replaces ZEROFG_STATUS (JSON), which the plugin shows. No-op when the variable is unset.
void WriteStatus(const StatusInfo& info);

}  // namespace zfgl
