#include <unity.h>
#include "tft_layout.h"
#include "touch_input.h"

void setUp() {}
void tearDown() {}

namespace {
using namespace tft_ui;

void row_bounds() {
  const int heights[] = {33, 33, 34};
  for (int i = 0; i < 3; ++i) {
    const auto r = row(i, 3);
    TEST_ASSERT_EQUAL_INT(40 + i * 33, r.y);
    TEST_ASSERT_EQUAL_INT(heights[i], r.h);
  }
  for (int i = 0; i < 5; ++i) {
    const auto r = row(i, 5);
    TEST_ASSERT_EQUAL_INT(40 + i * 20, r.y);
    TEST_ASSERT_EQUAL_INT(20, r.h);
  }
}

void button_frames() {
  using namespace tft_input;
  const Button order[] = {Button::Rest, Button::Move, Button::Walk,
                          Button::Adjust, Button::Artifact, Button::Info};
  const char* labels[] = {"REST", "MOVE", "WALK", "ADJUST", "ARTIFACT", "INFO"};
  for (int i = 0; i < 6; ++i) {
    const Rect b = button(i);
    TEST_ASSERT_EQUAL_STRING(labels[i], buttons[i]);
    TEST_ASSERT_EQUAL_INT(2, scale(b, std::strlen(buttons[i]), 2));
    TEST_ASSERT_TRUE(hit_test(Screen::Dashboard, true, b.x - 2, b.y - 2) == order[i]);
    TEST_ASSERT_TRUE(hit_test(Screen::Dashboard, true, b.x + b.w + 1, b.y + b.h + 1) == order[i]);
    TEST_ASSERT_TRUE(hit_test(Screen::Dashboard, true, b.x - 3, b.y) != order[i]);
    TEST_ASSERT_TRUE(hit_test(Screen::Dashboard, true, b.x, b.y + b.h + 2) != order[i]);
  }
}

void number_fit() {
  for (int n = 3; n <= 5; n += 2) {
    const int height = row(0, n).h - 1;
    const int expected = n == 3 ? 3 : 2;
    TEST_ASSERT_EQUAL_INT(expected, scale({162, 40, 64, height}, 3, 3));
    TEST_ASSERT_EQUAL_INT(expected, scale({226, 40, 94, height}, 4, 3));
    TEST_ASSERT_EQUAL_INT(2, scale({162, 40, 64, height}, 5, 3));
  }
  TEST_ASSERT_EQUAL_INT(1, scale({196, 0, 124, 26}, 11, 2));
}

void labels_and_colors() {
  TEST_ASSERT_EQUAL_STRING("Polar H10", sensor_name("h10"));
  TEST_ASSERT_EQUAL_STRING("Apple Watch", sensor_name("apple_watch"));
  TEST_ASSERT_EQUAL_STRING("custom_label_15", sensor_name("custom_label_15"));
  TEST_ASSERT_EQUAL_HEX16(0xffff, rgb565(0xffffff));
  TEST_ASSERT_EQUAL_HEX16(0x1109, panel);
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(row_bounds);
  RUN_TEST(button_frames);
  RUN_TEST(number_fit);
  RUN_TEST(labels_and_colors);
  return UNITY_END();
}
