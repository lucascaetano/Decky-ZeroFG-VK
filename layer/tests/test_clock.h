// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <cstdlib>

// Optional slow motion for CPU Vulkan drivers. The test game, test layer and
// simulated FIFO all use the same clock. No scaling in the release library.
inline uint64_t TestClockScale() {
#ifdef ZFGL_ON_DEVICE
  return 1;
#else
  static const auto scale = [] {
    const char* value = std::getenv("ZEROFG_TEST_TIME_SCALE");
    const int n = value ? std::atoi(value) : 1;
    return n >= 1 && n <= 8 ? n : 1;
  }();
  return uint64_t(scale);
#endif
}
