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

constexpr Rect status_box() { return {15, 0, 69, 26}; }
constexpr Rect timer_box() { return {84, 0, 112, 26}; }
constexpr Rect output_box() { return {196, 0, 124, 26}; }
constexpr Rect headings() { return {0, 26, 320, 14}; }
constexpr Rect message_bar() { return {0, 140, 320, 20}; }
constexpr Rect message_box() { return {4, 140, 312, 20}; }

struct Columns {
  Rect name, ble, bpm, rr;
};
constexpr Columns columns(Rect band, bool heading = false) {
  const int y = band.y, h = band.h - (heading ? 0 : 1);
  return {{heading ? 6 : 5, y, 100, h}, {106, y, 56, h},
          {162, y, 64, h}, {226, y, 94, h}};
}

constexpr Rect button(int i) {
  const int col = i % 3;
  const int x = col == 0 ? 0 : col == 1 ? 106 : 213;
  return {x + 2, 162 + 40 * (i / 3), col == 0 ? 102 : 103, 36};
}

constexpr uint16_t rgb565(unsigned rgb) {
  return uint16_t(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 31));
}

constexpr uint16_t button_tint(uint16_t ink) { return (ink & 0xc718) >> 3; }
constexpr uint16_t button_border(uint16_t ink) { return (ink & 0xf7de) >> 1; }

constexpr uint16_t kPanel = rgb565(0x10234B), kMuted = rgb565(0x97A4B3);
constexpr uint16_t kLive = rgb565(0x42E995), kRr = rgb565(0x00E5F5);
constexpr uint16_t kWarn = rgb565(0xFFAC32), kError = rgb565(0xEA202A);
constexpr const char* buttons[] = {"REST", "MOVE", "WALK", "ADJUST", "ARTIFACT", "INFO"};
constexpr uint16_t accents[] = {kLive, kRr, rgb565(0xFFEA35), kWarn, rgb565(0xFF727A), rgb565(0xD6DEE8)};

inline const char* sensor_name(const char* label) {
  struct Name { const char* id; const char* title; };
  static constexpr Name names[] = {{"h10", "Polar H10"}, {"oh1", "Polar OH1"},
      {"verity", "Verity"}, {"scosche", "Scosche"}, {"garmin", "Garmin"},
      {"apple_watch", "Apple Watch"}};
  for (const auto& name : names)
    if (!std::strcmp(label, name.id)) return name.title;
  return label;
}

inline void clipped_name(char (&out)[17], Rect field, const char* label) {
  const char* name = sensor_name(label);
  size_t i = 0;
  while (i + 1 < sizeof(out) && int(i + 1) * 6 <= field.w && name[i]) {
    out[i] = name[i];
    ++i;
  }
  out[i] = '\0';
}

// GLCD cells include a blank column and a baseline row.
constexpr int scale(Rect box, int length, int preferred) {
  while (preferred > 1 && (6 * preferred * length > box.w || 8 * preferred > box.h))
    --preferred;
  return preferred;
}
}  // namespace tft_ui
