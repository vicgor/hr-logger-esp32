#pragma once
#include <cstdint>

namespace hrlog {
struct Retry {
  int64_t until_ms = 0;
  uint32_t delay_ms = 0;

  bool waiting(int64_t now_ms) const { return now_ms < until_ms; }

  void update(int64_t now_ms, bool ok, uint32_t low, uint32_t high) {
    if (ok) {
      *this = {};
      return;
    }
    delay_ms = !delay_ms ? low : delay_ms > high / 2 ? high : delay_ms * 2;
    until_ms = now_ms + delay_ms;
  }
};

inline uint32_t gap_ms(int64_t previous, int64_t now) {
  if (!previous || now <= previous) return 0;
  const auto ms = (now - previous) / 1000;
  return ms > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(ms);
}
}  // namespace hrlog
