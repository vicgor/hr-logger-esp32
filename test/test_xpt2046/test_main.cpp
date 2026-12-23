#include <unity.h>
#include <initializer_list>
#include "touch_calibration.h"
#include "touch_probe.h"
#include "recording_metrics.h"

void setUp() {}
void tearDown() {}

namespace {
struct FakePins {
  bool active = false, high = false, mosi = false;
  unsigned edges = 0, reads = 0, selections = 0;
  unsigned values[6] = {600, 3900, 0, 0xABC, 4095, 0x123};
  unsigned commands[6]{};

  void select(bool on) {
    TEST_ASSERT_FALSE(high);
    TEST_ASSERT_TRUE(on != active);
    active = on;
    if (on) ++selections;
  }
  void data(bool bit) {
    TEST_ASSERT_TRUE(active && !high);
    mosi = bit;
  }
  void clock(bool level) {
    TEST_ASSERT_TRUE(active && high != level);
    high = level;
    if (!high) return;
    TEST_ASSERT_TRUE(edges < 144);
    auto& cmd = commands[edges / 24];
    if (edges % 24 < 8) cmd = (cmd << 1) | mosi;
    else TEST_ASSERT_FALSE(mosi);
    ++edges;
  }
  // Unity's assertion macros can return void. Record invalid read phases instead.
  bool valid = true;
  bool input() {
    const unsigned i = reads++;
    if (!active || !high || i >= 96 || edges != 24 * (i / 16) + 9 + i % 16) {
      valid = false;
      return false;
    }
    const unsigned word = 0x8007 | (values[i / 16] << 3);
    return (word >> (15 - i % 16)) & 1;
  }
};

void transfer() {
  FakePins pins;
  const auto s = xpt2046::Driver<FakePins>(pins).read();
  TEST_ASSERT_TRUE(pins.valid && !pins.active && !pins.high && !pins.mosi);
  TEST_ASSERT_EQUAL_UINT(1, pins.selections);
  TEST_ASSERT_EQUAL_UINT(144, pins.edges);
  TEST_ASSERT_EQUAL_UINT(96, pins.reads);
  const unsigned expected[] = {0xB1, 0xC1, 0xD1, 0xD1, 0x91, 0x90};
  TEST_ASSERT_EQUAL_UINT_ARRAY(expected, pins.commands, 6);
  TEST_ASSERT_TRUE(s.down);
  TEST_ASSERT_EQUAL_INT(795, s.pressure);
  TEST_ASSERT_EQUAL_INT(0xABC, s.raw.x);
  TEST_ASSERT_EQUAL_INT(0x123, s.raw.y);
}

void invalid_contact() {
  const unsigned cases[][2] = {{0, 0}, {1, 4095}, {3, 0}, {3, 4095}, {5, 0}, {5, 4095}};
  for (const auto& test : cases) {
    FakePins pins;
    pins.values[test[0]] = test[1];
    TEST_ASSERT_FALSE(xpt2046::Driver<FakePins>(pins).read().down);
    TEST_ASSERT_FALSE(pins.active);
    TEST_ASSERT_EQUAL_UINT(0x90, pins.commands[5]);
  }
}

void pressure_threshold() {
  for (unsigned z1 : {155u, 156u}) {
    FakePins pins;
    pins.values[0] = z1;
    TEST_ASSERT_EQUAL(z1 == 156, xpt2046::Driver<FakePins>(pins).read().down);
  }
}

using namespace xpt2046;

void grid() {
  Point p{};
  TEST_ASSERT_FALSE(check_target(-1, p));
  TEST_ASSERT_FALSE(check_target(9, p));
  int index = 0;
  for (int y : {24, 120, 215}) {
    for (int x : {24, 160, 295}) {
      TEST_ASSERT_TRUE(check_target(index++, p));
      TEST_ASSERT_EQUAL_INT(x, p.x);
      TEST_ASSERT_EQUAL_INT(y, p.y);
      for (auto target : kFit) TEST_ASSERT_TRUE(p.x != target.x || p.y != target.y);
    }
  }
}

void orientations() {
  for (int mode = 0; mode < 8; ++mode) {
    auto raw = [mode](Point p) {
      int x = 200 + p.x * 10, y = 200 + p.y * 10;
      if (mode & 1) x = 4095 - x;
      if (mode & 2) y = 4095 - y;
      return mode & 4 ? Point{y, x} : Point{x, y};
    };
    Point samples[] = {raw(kFit[0]), raw(kFit[1]), raw(kFit[2])};
    Calibration c;
    TEST_ASSERT_TRUE(c.fit(samples));
    for (int i = 0; i < kChecks; ++i) {
      Point p{};
      TEST_ASSERT_TRUE(check_target(i, p));
      Pixel result{};
      TEST_ASSERT_TRUE(c.map(raw(p), result));
      TEST_ASSERT_TRUE(result.x == p.x && result.y == p.y);
    }
  }
}

void invalid_fit() {
  Calibration c;
  Pixel p{};
  const Point flat[] = {{100, 100}, {200, 200}, {300, 300}};
  TEST_ASSERT_FALSE(c.map(flat[0], p));
  TEST_ASSERT_FALSE(c.fit(flat));
  TEST_ASSERT_FALSE(c.map(flat[0], p));
}

void fractional_errors() {
  const Point samples[] = {{640, 640}, {2950, 640}, {640, 2150}};
  Calibration c;
  TEST_ASSERT_TRUE(c.fit(samples));
  Pixel p{};
  const Point center{160, 120};
  for (int sign : {-1, 1}) {
    TEST_ASSERT_TRUE(c.map({1800 + sign * 57, 1400}, p));
    TEST_ASSERT_FALSE(within_tolerance(p, center));
    TEST_ASSERT_EQUAL_INT(160 + sign * 6, p.rounded().x);
    TEST_ASSERT_TRUE(c.map({1800 + sign * 30, 1440}, p));
    TEST_ASSERT_TRUE(within_tolerance(p, center));
    TEST_ASSERT_TRUE(c.map({1800 + sign * 31, 1440}, p));
    TEST_ASSERT_FALSE(within_tolerance(p, center));
  }
}

void stable_window() {
  Point p{};
  Point samples[] = {{100, 201}, {99, 200}, {101, 199}, {100, 200}, {3500, 3000}};
  TEST_ASSERT_TRUE(stable_median(samples, p));
  TEST_ASSERT_EQUAL_INT(100, p.x);
  TEST_ASSERT_EQUAL_INT(200, p.y);
  samples[1].y = 1000;
  TEST_ASSERT_FALSE(stable_median(samples, p));
}

void poll_timing() {
  Probe p;
  uint32_t t = UINT32_MAX - 10000;
  p.observe(t, 1000, false);
  TEST_ASSERT_EQUAL_UINT32(0, p.max_gap_us);
  p.observe(t + 40000, 1001, true);
  TEST_ASSERT_EQUAL_UINT32(40000, p.max_gap_us);
  TEST_ASSERT_EQUAL_UINT32(0, p.slow_polls);
  p.observe(t + 80001, 2000, true);
  p.observe(t + 100001, 800, false);
  p.observe(t + 120001, 800, true);
  TEST_ASSERT_EQUAL_UINT32(5, p.samples);
  TEST_ASSERT_EQUAL_UINT32(2, p.edges);
  TEST_ASSERT_EQUAL_UINT32(1, p.slow_edges);
  TEST_ASSERT_EQUAL_UINT32(2, p.slow_reads);
  TEST_ASSERT_EQUAL_UINT32(2000, p.max_us);
  TEST_ASSERT_EQUAL_UINT32(1, p.slow_polls);
  TEST_ASSERT_EQUAL_UINT32(40001, p.max_gap_us);
}

void log_size() {
  Probe p;
  p.samples = p.edges = p.slow_edges = UINT32_MAX;
  p.max_us = p.max_gap_us = p.slow_polls = p.slow_reads = UINT32_MAX;
  p.down = true;
  hrlog::Report<3> lines;
  p.report([&](const char* fmt, auto... args) { lines.add(fmt, args...); });
  TEST_ASSERT_EQUAL_UINT32(0, lines.rejected);
  TEST_ASSERT_EQUAL_UINT32(2, lines.count);
  TEST_ASSERT_EQUAL_STRING("# touch: samples=4294967295 edges=4294967295 max_us=4294967295 "
                           "down=1 slow_edges=4294967295", lines.pop());
  TEST_ASSERT_EQUAL_STRING("# touch_time: max_gap_us=4294967295 slow_polls=4294967295 "
                           "slow_reads=4294967295", lines.pop());
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(transfer);
  RUN_TEST(invalid_contact);
  RUN_TEST(pressure_threshold);
  RUN_TEST(grid);
  RUN_TEST(orientations);
  RUN_TEST(invalid_fit);
  RUN_TEST(fractional_errors);
  RUN_TEST(stable_window);
  RUN_TEST(poll_timing);
  RUN_TEST(log_size);
  return UNITY_END();
}
