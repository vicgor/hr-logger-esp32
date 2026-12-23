#pragma once
#include <stdint.h>

namespace xpt2046 {
struct Point {
  int x, y;
};

struct Sample {
  Point raw;
  int pressure;
  bool down;
};

// Mode 0, MSB first. Clock and DIN idle low. The caller owns all four pins.
template <class Pins>
class Driver {
 public:
  explicit Driver(Pins& pins) : pins_(pins) {}

  Sample read() {
    pins_.select(true);
    const int z1 = adc(0xB1);
    const int z2 = adc(0xC1);
    adc(0xD1);  // Discard the first conversion after switching axes.
    const int x = adc(0xD1);
    adc(0x91);
    const int y = adc(0x90);  // Power down even when there is no contact.
    pins_.select(false);
    const int pressure = z1 + 4095 - z2;
    return {{x, y}, pressure, z1 > 0 && z2 < 4095 && pressure > 350 &&
                              x > 0 && x < 4095 && y > 0 && y < 4095};
  }

 private:
  int adc(uint8_t command) {
    for (unsigned mask = 0x80; mask; mask >>= 1) {
      pins_.data((command & mask) != 0);
      pins_.clock(true);
      pins_.clock(false);
    }
    pins_.data(false);
    unsigned bits = 0;
    for (int i = 0; i < 16; ++i) {
      pins_.clock(true);
      bits = (bits << 1) | pins_.input();
      pins_.clock(false);
    }
    return (bits >> 3) & 0xFFF;
  }
  Pins& pins_;
};

inline Point check_target(int index) {
  constexpr int xs[] = {24, 160, 295};
  constexpr int ys[] = {24, 120, 215};
  return {xs[index % 3], ys[index / 3]};
}

inline bool within_tolerance(Point p, Point target) {
  const int64_t dx = int64_t(p.x) - target.x;
  const int64_t dy = int64_t(p.y) - target.y;
  return dx * dx + dy * dy <= 25;
}
}  // namespace xpt2046
