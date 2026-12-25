// SPDX-License-Identifier: Apache-2.0
#include "config.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>

namespace zfgl {

namespace {
constexpr uint64_t kPollNs = 500000000ull;

std::string EnvPath(const char* name) {
  const char* value = getenv(name);
  return value ? value : "";
}

std::string JsonEscape(const std::string& in) {
  std::string out;
  for (const char c : in) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) out += c;
  }
  return out;
}
}  // namespace

void Log(const char* fmt, ...) {
  static std::mutex mutex;
  static FILE* const file = [] {
    const std::string path = EnvPath("ZEROFG_LOG");
    return path.empty() ? nullptr : fopen(path.c_str(), "ae");
  }();
  char line[1024];
  va_list args;
  va_start(args, fmt);
  vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);
  std::lock_guard<std::mutex> lock(mutex);
  fprintf(stderr, "[zerofg-vk] %s\n", line);
  if (file) {
    fprintf(file, "[%d %.3f] %s\n", int(getpid()), double(NowNs()) * 1e-9, line);
    fflush(file);
  }
}

uint64_t NowNs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

void SleepUntilNs(uint64_t when) {
  timespec ts{};
  ts.tv_sec = time_t(when / 1000000000ull);
  ts.tv_nsec = long(when % 1000000000ull);
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
  }
}

ConfigWatcher::ConfigWatcher() {
  game_.path = EnvPath("ZEROFG_CONFIG");
  runtime_.path = EnvPath("ZEROFG_RUNTIME");
}

bool ConfigWatcher::Changed(File& file) {
  if (file.path.empty()) return false;
  struct stat st{};
  int64_t mtime = 0, size = 0;
  uint64_t inode = 0;
  if (stat(file.path.c_str(), &st) == 0) {
    mtime = int64_t(st.st_mtim.tv_sec) * 1000000000ll + st.st_mtim.tv_nsec;
    size = st.st_size;
    inode = st.st_ino;
  }
  const bool changed = mtime != file.mtime_ns || size != file.size || inode != file.inode;
  file.mtime_ns = mtime;
  file.size = size;
  file.inode = inode;
  return changed;
}

void ConfigWatcher::Parse(const std::string& path, Settings& out) {
  if (path.empty()) return;
  FILE* file = fopen(path.c_str(), "re");
  if (!file) return;
  char line[256];
  while (fgets(line, sizeof(line), file)) {
    char* equals = strchr(line, '=');
    if (line[0] == '#' || !equals) continue;
    *equals = 0;
    const std::string key(line, strcspn(line, " \t"));
    const char* value = equals + 1;
    if (key == "enabled") out.enabled = atoi(value) != 0;
    else if (key == "multiplier") out.multiplier = uint32_t(std::clamp(atoi(value), 1, 4));
    else if (key == "fps_cap") out.fps_cap = uint32_t(std::clamp(atoi(value), 0, 240));
    else if (key == "compat") out.compat = atoi(value) != 0;
    else if (key == "refresh_hz") {
      const float hz = strtof(value, nullptr);
      out.refresh_hz = hz >= 20.0f && hz <= 500.0f ? hz : 0.0f;
    }
  }
  fclose(file);
}

void ConfigWatcher::Reload() {
  Settings next;
  // The game's file last: a refresh the user forces there wins over the detected one.
  Parse(runtime_.path, next);
  const float detected = next.refresh_hz;
  Parse(game_.path, next);
  if (next.refresh_hz == 0.0f) next.refresh_hz = detected;
  settings_ = next;
  Log("settings: enabled=%d multiplier=%u fps_cap=%u refresh=%.2f compat=%d", int(next.enabled), next.multiplier,
      next.fps_cap, double(next.refresh_hz), int(next.compat));
}

const Settings& ConfigWatcher::Poll(uint64_t now_ns) {
  if (now_ns < next_poll_ns_) return settings_;
  next_poll_ns_ = now_ns + kPollNs;
  const bool game = Changed(game_);
  const bool runtime = Changed(runtime_);
  if (game || runtime) Reload();
  return settings_;
}

void WriteStatus(const StatusInfo& info) {
  static const std::string path = EnvPath("ZEROFG_STATUS");
  static std::mutex mutex;
  if (path.empty()) return;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string temporary = path + "." + std::to_string(getpid()) + ".tmp";
  FILE* file = fopen(temporary.c_str(), "we");
  if (!file) return;
  fprintf(file,
          "{\"state\":\"%s\",\"reason\":\"%s\",\"width\":%u,\"height\":%u,\"multiplier\":%u,\"real_fps\":%.1f,"
          "\"shown_fps\":%.1f,\"refresh_hz\":%.2f,\"latency_ms\":%.1f,\"gpu_ms\":%.1f,\"skipped\":%u,"
          "\"backend\":\"%s\",\"pid\":%d,\"time\":%lld}\n",
          info.state, JsonEscape(info.reason).c_str(), info.width, info.height, info.multiplier, double(info.real_fps),
          double(info.shown_fps), double(info.refresh_hz), double(info.latency_ms), double(info.gpu_ms), info.skipped,
          info.backend, int(getpid()), static_cast<long long>(time(nullptr)));
  const bool ok = fclose(file) == 0;
  if (!ok || rename(temporary.c_str(), path.c_str()) != 0) unlink(temporary.c_str());
}

}  // namespace zfgl
