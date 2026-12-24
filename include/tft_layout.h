#pragma once

#include <cstdint>
#include <cstring>

namespace tft_ui {
struct Rect {
  int x, y, w, h;
};

constexpr Rect row(int i, int count) {
  const int y = 40 + i * 100 / count;
  return {0, y, 320, 40 + (i + 1) * 100 / count - y};
}

constexpr Rect button(int i) {
  const int col = i % 3;
  const int x = col == 0 ? 0 : col == 1 ? 106 : 213;
  return {x + 2, 162 + 40 * (i / 3), col == 0 ? 102 : 103, 36};
}

constexpr uint16_t rgb565(unsigned rgb) {
  return uint16_t(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 31));
}

constexpr uint16_t panel = rgb565(0x10234B), muted = rgb565(0x97A4B3);
constexpr uint16_t live = rgb565(0x42E995), rr = rgb565(0x00E5F5);
constexpr uint16_t warn = rgb565(0xFFAC32), error = rgb565(0xEA202A);
constexpr const char* buttons[] = {"REST", "MOVE", "WALK", "ADJUST", "ARTIFACT", "INFO"};
constexpr uint16_t accents[] = {live, rr, rgb565(0xFFEA35), warn, rgb565(0xFF727A), rgb565(0xD6DEE8)};

inline const char* sensor_name(const char* label) {
  struct Name { const char* id; const char* title; };
  static constexpr Name names[] = {{"h10", "Polar H10"}, {"oh1", "Polar OH1"},
      {"verity", "Verity"}, {"scosche", "Scosche"}, {"garmin", "Garmin"},
      {"apple_watch", "Apple Watch"}};
  for (const auto& name : names)
    if (!std::strcmp(label, name.id)) return name.title;
  return label;
}

// GLCD cells include a blank column and a baseline row.
constexpr int scale(Rect box, int length, int preferred) {
  while (preferred > 1 && (6 * preferred * length > box.w || 8 * preferred > box.h))
    --preferred;
  return preferred;
}
}  // namespace tft_ui
