// SPDX-License-Identifier: Apache-2.0
#include "config.h"
#ifdef ZFGL_DUMP
#include "../tests/test_clock.h"
#endif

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
#include <utility>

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
unsigned QueueRequest(const char* key) {
  const auto value = EnvPath(key);
  return value == "requested" ? 1 : value == "preserved" ? 2 : value == "off" ? 3 : 0;
}

unsigned DxvkRequest() {
  static const unsigned state = QueueRequest("ZEROFG_DXVK_QUEUE");
  return state;
}

unsigned Vkd3dRequest() {
  static const unsigned state = QueueRequest("ZEROFG_VKD3D_QUEUE");
  return state;
}
}  // namespace

bool ShortQueueRequested() {
  return DxvkRequest() == 1 || Vkd3dRequest() == 1;
}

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
  const uint64_t ns = uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
#ifdef ZFGL_DUMP
  return ns / TestClockScale();
#else
  return ns;
#endif
}

void SleepUntilNs(uint64_t when) {
#ifdef ZFGL_DUMP
  when *= TestClockScale();
#endif
  timespec ts{};
  ts.tv_sec = time_t(when / 1000000000ull);
  ts.tv_nsec = long(when % 1000000000ull);
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
  }
}

ConfigWatcher::ConfigWatcher() {
  game_.path = EnvPath("ZEROFG_CONFIG");
  runtime_.path = EnvPath("ZEROFG_RUNTIME");
  menu_.path = EnvPath("ZEROFG_MENU");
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
    else if (key == "deck_60") out.deck_60 = atoi(value) != 0;
    else if (key == "predict_30") out.predict_30 = atoi(value) != 0;
    else if (key == "deck_real_cap") {
      const std::string limit(value, strcspn(value, "\r\n"));
      out.deck_real_cap = limit == "30" ? 30 : limit == "40" ? 40 : 0;
    }
    else if (key == "multiplier") out.multiplier = uint32_t(std::clamp(atoi(value), 1, 4));
    else if (key == "fps_cap") out.fps_cap = std::clamp(atoi(value), 0, 240);
    else if (key == "auto") out.automatic = atoi(value) != 0;
    else if (key == "saver") out.saver = atoi(value) != 0;
    else if (key == "compat") out.compat = atoi(value) != 0;
    else if (key == "overlay") out.overlay = uint32_t(std::clamp(atoi(value), 0, 2));
    else if (key == "watts") out.watts = std::clamp(strtof(value, nullptr), 0.0f, 500.0f);
    else if (key == "menu_until_ns") out.menu_until_ns = strtoull(value, nullptr, 10);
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
  next.deck_real_cap = 0;  // only the individual game's configuration can set the limit
  const float detected = next.refresh_hz;
  next.refresh_hz = 0.0f;
  Parse(game_.path, next);
  next.refresh_forced = next.refresh_hz != 0.0f;
  if (!next.refresh_forced) next.refresh_hz = detected;
  // The consumption changes every few seconds: nothing for the log.
  settings_.watts = next.watts;
  next.menu_until_ns = settings_.menu_until_ns;
  if (std::exchange(loaded_, true) && settings_ == next) return;
  settings_ = next;
  Log("settings: enabled=%d deck_60=%d predict_30=%d auto=%d saver=%d multiplier=%u fps_cap=%.0f refresh=%.2f%s compat=%d overlay=%u deck_real_cap=%u",
      int(next.enabled), int(next.deck_60), int(next.predict_30), int(next.automatic), int(next.saver), next.multiplier, next.fps_cap, double(next.refresh_hz),
      next.refresh_forced ? " (forced)" : "", int(next.compat), next.overlay, next.deck_real_cap);
}

const Settings& ConfigWatcher::Poll(uint64_t now_ns) {
  if (now_ns >= next_menu_ns_ && !menu_.path.empty()) {
    next_menu_ns_ = now_ns + 125000000;
    if (Changed(menu_)) {
      Settings focus;
      Parse(menu_.path, focus);
      settings_.menu_until_ns = focus.menu_until_ns;
    }
  }
  if (now_ns < next_poll_ns_) return settings_;
  next_poll_ns_ = now_ns + kPollNs;
  const bool game = Changed(game_);
  const bool runtime = Changed(runtime_);
  if (game || runtime) Reload();
  return settings_;
}

static const std::string& StatusPath() {
  static const std::string path = EnvPath("ZEROFG_STATUS");
  return path;
}

bool BiggerWindowElsewhere(uint32_t width, uint32_t height) {
  constexpr double kFreshSeconds = 3;
  if (StatusPath().empty()) return false;
  FILE* file = fopen(StatusPath().c_str(), "re");
  if (!file) return false;
  struct stat st{};
  timespec now{};
  char text[8192];
  const bool ok = fstat(fileno(file), &st) == 0 && clock_gettime(CLOCK_REALTIME, &now) == 0;
  text[fread(text, 1, sizeof(text) - 1, file)] = 0;
  fclose(file);
  const double age = double(now.tv_sec - st.st_mtim.tv_sec) + double(now.tv_nsec - st.st_mtim.tv_nsec) * 1e-9;
  if (!ok || age > kFreshSeconds) return false;
  const auto number = [&](const char* key) {
    const char* at = strstr(text, key);
    return at ? strtoull(at + strlen(key), nullptr, 10) : 0;
  };
  const auto pid = number("\"pid\":");
  if (!pid || pid == uint64_t(getpid())) return false;
  const uint64_t theirs = number("\"width\":") * number("\"height\":"), ours = uint64_t(width) * height;
  // The same size: the one that started later, as games start after their launchers.
  return theirs > ours || (theirs == ours && pid > uint64_t(getpid()));
}

void WriteStatus(const StatusInfo& info) {
  const std::string& path = StatusPath();
  static std::mutex mutex;
  if (path.empty()) return;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string temporary = path + "." + std::to_string(getpid()) + ".tmp";
  FILE* file = fopen(temporary.c_str(), "we");
  if (!file) return;
  fprintf(file,
          "{\"state\":\"%s\",\"reason\":\"%s\",\"width\":%u,\"height\":%u,\"multiplier\":%u,\"real_fps\":%.1f,"
          "\"shown_fps\":%.1f,\"fps_cap\":%.1f,\"auto\":%s,\"refresh_hz\":%.2f,\"measured\":%s,\"latency_ms\":%.1f,\"gpu_ms\":%.1f,\"skipped\":%u,"
          "\"target_fps\":%.2f,\"deck_mode\":\"%s\",\"submit_p95_ms\":%.3f,\"return_p95_ms\":%.3f,"
          "\"hold_p95_ms\":%.3f,\"display_p95_ms\":%.3f,"
          "\"direct_reals\":%u,\"predicted_frames\":%u,\"phase_locked\":%s,"
          "\"layer_p95_ms\":%.3f,\"busy_slots\":%u,"
          "\"deck_pressure\":\"%s\",\"reduced_flow\":%s,\"generation_p95_ms\":%.3f,\"completion_p95_ms\":%.3f,"
          "\"acquire_poll_p95_ms\":%.3f,\"acquire_finite_p95_ms\":%.3f,\"acquire_infinite_p95_ms\":%.3f,"
          "\"queue_lock_p95_ms\":%.3f,\"synthetic_driver_p95_ms\":%.3f,\"synthetic_late_p95_ms\":%.3f,"
          "\"pyramid_p95_ms\":%.3f,\"search_p95_ms\":%.3f,\"compose_p95_ms\":%.3f,"
          "\"poll_samples\":%u,\"finite_samples\":%u,\"infinite_samples\":%u,"
          "\"queue_samples\":%u,\"synthetic_samples\":%u,\"stage_samples\":%u,"
          "\"feedback_samples\":%u,\"recovery_probes\":%u,\"recovery_hits\":%u,"
          "\"budget_samples\":%u,\"budget_risks\":%u,\"budget_late\":%u,"
          "\"budget_hits\":%u,"
          "\"repeated_frames\":%u,\"direct_rgba_frames\":%u,\"medium_frames\":%u,\"short_frames\":%u,"
          "\"queue_end_samples\":%u,\"queue_end_p95_ms\":%.3f,\"menu_suspended\":%s,"
          "\"late_pairs\":%u,\"late_waits\":%u,\"late_submit_p95_ms\":%.3f,"
          "\"ontime_pairs\":%u,\"ontime_waits\":%u,\"ontime_submit_p95_ms\":%.3f,"
          "\"repeat_driver_p95_ms\":%.3f,\"repeat_gpu_p95_ms\":%.3f,"
          "\"backend\":\"%s\",\"pid\":%d,\"time\":%lld,",
          info.state, JsonEscape(info.reason).c_str(), info.width, info.height, info.multiplier, double(info.real_fps),
          double(info.shown_fps), double(info.fps_cap), info.automatic ? "true" : "false", double(info.refresh_hz),
          info.measured ? "true" : "false", double(info.latency_ms), double(info.gpu_ms), info.skipped,
          double(info.target_fps), info.deck_mode, double(info.submit_p95_ms), double(info.return_p95_ms),
          double(info.hold_p95_ms), double(info.display_p95_ms),
          info.direct_reals, info.predicted_frames, info.phase_locked ? "true" : "false",
          double(info.layer_p95_ms), info.busy_slots,
          info.deck_pressure, info.reduced_flow ? "true" : "false",
          double(info.generation_p95_ms), double(info.completion_p95_ms),
          double(info.acquire_poll_p95_ms), double(info.acquire_finite_p95_ms), double(info.acquire_infinite_p95_ms),
          double(info.queue_lock_p95_ms), double(info.synthetic_driver_p95_ms), double(info.synthetic_late_p95_ms),
          double(info.pyramid_p95_ms), double(info.search_p95_ms), double(info.compose_p95_ms),
          info.poll_samples, info.finite_samples, info.infinite_samples,
          info.queue_samples, info.synthetic_samples, info.stage_samples,
          info.feedback_samples, info.recovery_probes, info.recovery_hits,
          info.budget_samples, info.budget_risks, info.budget_late,
          info.budget_hits,
          info.repeated, info.rgba, info.medium, info.short_levels,
          info.timed, info.queue_end, info.menu ? "true" : "false",
          info.late_pairs, info.late_waits, info.late_submit,
          info.ontime_pairs, info.ontime_waits, info.ontime_submit, info.repeat_driver, info.repeat_gpu,
          info.backend, int(getpid()), static_cast<long long>(time(nullptr)));
  if (info.menu && info.before_menu_real > 0)
    fprintf(file, "\"before_menu_real\":%.1f,\"before_menu_shown\":%.1f,",
            double(info.before_menu_real), double(info.before_menu_shown));
  const auto& c = info.cadence;
  const auto& d = c.detail;
  fprintf(file, "\"real_cap\":%u,\"dxvk_queue\":%u,\"vkd3d_queue\":%u,"
          "\"pacing\":{\"drain\":%u,\"fifo\":%u,\"motion\":%u,\"jitter\":%u,\"cost\":%u,\"probe\":%u,"
          "\"inline_late\":%u,\"predictions\":%u,\"prepare_us\":%u,\"completion_us\":%u,"
          "\"real_extra\":%u,\"extra_real\":%u,\"real_extra_us\":%u,\"extra_real_us\":%u,"
          "\"real_extra_long\":%u,\"extra_real_long\":%u},",
          info.real_cap, DxvkRequest(), Vkd3dRequest(), d.drain, d.fifo, d.motion, d.jitter, d.cost, d.probe,
          d.inline_late, d.predictions, d.prepare_us, d.completion_us, d.real_extra, d.extra_real,
          d.real_extra_us, d.extra_real_us, d.real_extra_long, d.extra_real_long);
  fprintf(file, "\"cadence\":{"
          "\"planned\":%u,\"attempted\":%u,\"sent\":%u,\"repeats\":%u,"
          "\"lost_image\":%u,\"lost_queue\":%u,\"lost_driver\":%u,\"lost_history\":%u,"
          "\"intentional\":%u,\"no_extra\":%u,\"busy_reals\":%u,\"gpu_reals\":%u,"
          "\"warming\":%u,\"useful\":%u,\"gaps\":%u,\"over25\":%u,"
          "\"over33\":%u,\"run\":%u,\"gap_p95_us\":%u,\"gap_p99_us\":%u,"
          "\"max_gap_us\":%u,\"menu_ms\":%u,\"busy_ms\":%u,\"game_ms\":%u,"
          "\"build_ms\":%u,\"first_extra_ms\":%u,\"recovery_ms\":%u,\"recoveries\":%u,"
          "\"two\":%u,\"three\":%u,\"four\":%u,\"cold\":%u,"
          "\"gpu_count0\":%u,\"gpu_mean_us0\":%u,\"gpu_count1\":%u,\"gpu_mean_us1\":%u,"
          "\"gpu_count2\":%u,\"gpu_mean_us2\":%u,\"gpu_count3\":%u,\"gpu_mean_us3\":%u}",
          c.planned, c.attempted, c.sent, c.repeats, c.lost_image,
          c.lost_queue, c.lost_driver, c.lost_history, c.intentional, c.no_extra,
          c.busy_reals, c.gpu_reals, c.warming, c.useful, c.gaps,
          c.over25, c.over33, c.run, c.gap_p95_us, c.gap_p99_us,
          c.max_gap_us, c.menu_ms, c.busy_ms, c.game_ms, c.build_ms,
          c.first_extra_ms, c.recovery_ms, c.recoveries, c.two, c.three,
          c.four, c.cold, c.gpu_count[0], c.gpu_mean_us[0], c.gpu_count[1],
          c.gpu_mean_us[1], c.gpu_count[2], c.gpu_mean_us[2], c.gpu_count[3], c.gpu_mean_us[3]);
  fputs("}\n", file);
  const bool ok = fclose(file) == 0;
  if (!ok || rename(temporary.c_str(), path.c_str()) != 0) unlink(temporary.c_str());
}

}  // namespace zfgl
