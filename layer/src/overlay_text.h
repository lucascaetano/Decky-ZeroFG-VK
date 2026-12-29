// SPDX-License-Identifier: Apache-2.0
// What the overlay says and how its letters look. No Vulkan here.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "config.h"

namespace zfgl {

inline constexpr char kAccent = '\t';  // switches the second colour on and off

inline std::string OverlayText(const StatusInfo& status, uint32_t level, float watts) {
  char part[48];
  std::string text;
  const auto add = [&](const char* format, auto... values) {
    snprintf(part, sizeof(part), format, values...);
    text += part;
  };
  const bool active = !strcmp(status.state, "active");
  if (active) add("%.0f > \t%.0f\t FPS", double(status.real_fps), double(status.shown_fps));
  else add("%.0f FPS", double(status.real_fps));
  if (level < 2) return text;
  if (active && status.target_fps > 0) {
    // A variable number of generated frames has no fixed cap x multiplier.
    if (status.submit_p95_ms > 0) {
      const float ms = status.submit_p95_ms;
      add(ms < 0.1f ? "  P95 %.2f MS" : ms < 10 ? "  P95 %.1f MS" : "  P95 %.0f MS", double(ms));
    }
  } else if (active) {
    if (status.fps_cap > 0) add("  %.0fx%u", double(status.fps_cap), status.multiplier);
    else add("  x%u", status.multiplier);
    if (status.latency_ms > 0) add("  %.0f MS", double(status.latency_ms));
  }
  if (watts > 0) add("  %.1f W", double(watts));
  return text;
}

// Five dots by seven, one byte per row. A letter that is missing here is left blank.
inline const uint8_t* Glyph(char letter) {
  struct Shape {
    char letter;
    uint8_t rows[7];
  };
  static constexpr Shape kShapes[] = {
      {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}}, {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
      {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}}, {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
      {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}}, {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
      {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}}, {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
      {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}}, {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
      {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}}, {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
      {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}}, {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
      {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}}, {'x', {0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x00}},
      {'>', {0x00, 0x04, 0x02, 0x1F, 0x02, 0x04, 0x00}}, {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
  };
  for (const Shape& shape : kShapes) {
    if (shape.letter == letter) return shape.rows;
  }
  return nullptr;
}

struct TextBox {
  enum Ink : uint8_t { kBack, kText, kSecond };
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> ink;  // one Ink per pixel
};

inline constexpr uint32_t kTextPad = 3, kTextHeight = 7 + 2 * kTextPad;  // in dots

// The dot's size in pixels on a picture of this height: letters of about a fiftieth of it.
inline uint32_t TextScale(uint32_t picture_height) {
  const uint32_t scale = (picture_height + 200) / 400;
  return scale ? scale : 1;
}

inline TextBox DrawText(const std::string& text, uint32_t scale) {
  uint32_t letters = 0;
  for (const char c : text) letters += c != kAccent;
  TextBox box;
  if (!letters) return box;
  box.width = (letters * 6 - 1 + 2 * kTextPad) * scale;
  box.height = kTextHeight * scale;
  box.ink.assign(size_t(box.width) * box.height, TextBox::kBack);
  TextBox::Ink ink = TextBox::kText;
  uint32_t left = kTextPad;
  for (const char c : text) {
    if (c == kAccent) {
      ink = ink == TextBox::kText ? TextBox::kSecond : TextBox::kText;
      continue;
    }
    const uint8_t* const rows = Glyph(c);
    for (uint32_t y = 0; rows && y < 7 * scale; ++y) {
      for (uint32_t x = 0; x < 5 * scale; ++x) {
        if (!(rows[y / scale] >> (4 - x / scale) & 1)) continue;
        box.ink[size_t(kTextPad * scale + y) * box.width + left * scale + x] = ink;
      }
    }
    left += 6;
  }
  return box;
}

}  // namespace zfgl
