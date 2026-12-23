#include <unity.h>
#include <initializer_list>
#include "xpt2046.h"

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
  for (auto index : {0, 1, 3, 5}) {
    FakePins pins;
    pins.values[index] = index == 0 || index == 3 ? 0 : 4095;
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

void grid() {
  int index = 0;
  for (int y : {24, 120, 215}) {
    for (int x : {24, 160, 295}) {
      const auto p = xpt2046::check_target(index++);
      TEST_ASSERT_EQUAL_INT(x, p.x);
      TEST_ASSERT_EQUAL_INT(y, p.y);
      TEST_ASSERT_TRUE(xpt2046::within_tolerance(p, {x - 3, y + 4}));
      TEST_ASSERT_FALSE(xpt2046::within_tolerance(p, {x + 4, y - 4}));
    }
  }
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(transfer);
  RUN_TEST(invalid_contact);
  RUN_TEST(pressure_threshold);
  RUN_TEST(grid);
  return UNITY_END();
}
