#include <unity.h>
#include "touch_input.h"

using namespace tft_input;
void setUp() {}
void tearDown() {}

namespace {
constexpr Screen dash = Screen::Dashboard;
void boundaries() {
  const Button expected[][3] = {{Button::Rest, Button::Move, Button::Walk},
                                {Button::Adjust, Button::Artifact, Button::Info}};
  const int left[] = {0, 106, 213}, right[] = {105, 212, 319};
  for (int i = 0; i < 2; ++i) {
    for (int j = 0; j < 3; ++j) {
      const int top = 160 + i * 40;
      TEST_ASSERT_TRUE(hit_test(dash, true, left[j], top) == expected[i][j]);
      TEST_ASSERT_TRUE(hit_test(dash, true, right[j], top + 39) == expected[i][j]);
    }
  }
  TEST_ASSERT_TRUE(hit_test(dash, true, 0, 159) == Button::None);
  TEST_ASSERT_TRUE(hit_test(dash, true, -1, 200) == Button::None);
  TEST_ASSERT_TRUE(hit_test(dash, true, 320, 200) == Button::None);
  TEST_ASSERT_TRUE(hit_test(dash, true, 0, 240) == Button::None);
}

void navigation() {
  TEST_ASSERT_TRUE(hit_test(Screen::Startup, true, 319, 239) == Button::None);
  TEST_ASSERT_TRUE(hit_test(dash, false, 212, 200) == Button::None);
  TEST_ASSERT_TRUE(hit_test(dash, false, 213, 200) == Button::Info);
  TEST_ASSERT_TRUE(hit_test(Screen::Info, false, 0, 196) == Button::None);
  TEST_ASSERT_TRUE(hit_test(Screen::Info, false, 0, 197) == Button::Back);
  TouchInput input;
  input.poll(0, dash, true, true, 300, 210);
  input.poll(60, Screen::Info, false, true, 300, 210);
  TEST_ASSERT_TRUE(input.poll(500, Screen::Info, false, true, 300, 210).button == Button::None);
  input.poll(520, Screen::Info, false, false, 0, 0);
  input.poll(580, Screen::Info, false, false, 0, 0);
  input.poll(600, Screen::Info, false, true, 300, 210);
  TEST_ASSERT_TRUE(input.poll(660, Screen::Info, false, true, 300, 210).button == Button::Back);
}

void debounce_and_hold() {
  TouchInput input;
  TEST_ASSERT_TRUE(input.poll(0, dash, true, true, 5, 180).button == Button::None);
  input.poll(20, dash, true, false, 0, 0);
  input.poll(40, dash, true, true, 5, 180);
  TEST_ASSERT_TRUE(input.poll(89, dash, true, true, 6, 181).button == Button::None);
  const Press p = input.poll(90, dash, true, true, 7, 180);
  TEST_ASSERT_TRUE(p.button == Button::Rest && p.contact_ms == 40);
  for (int t = 100; t <= 2100; t += 20)
    TEST_ASSERT_TRUE(input.poll(t, dash, true, true, 5, 180).button == Button::None);
}

void cancel_until_release() {
  TouchInput input;
  input.poll(0, dash, true, true, 105, 180);
  input.poll(20, dash, true, true, 106, 180);
  TEST_ASSERT_TRUE(input.poll(80, dash, true, true, 105, 180).button == Button::None);
  input.poll(100, dash, true, false, 0, 0);
  input.poll(160, dash, true, false, 0, 0);
  input.poll(180, dash, false, true, 105, 180);
  input.poll(200, dash, true, true, 105, 180);
  TEST_ASSERT_TRUE(input.poll(280, dash, true, true, 105, 180).button == Button::None);
}

void disabled_during_contact() {
  TouchInput input;
  input.poll(0, dash, true, true, 110, 210);
  TEST_ASSERT_TRUE(input.poll(60, dash, false, true, 110, 210).button == Button::None);
  input.poll(80, dash, true, true, 110, 210);
  TEST_ASSERT_TRUE(input.poll(140, dash, true, true, 110, 210).button == Button::None);
  input.poll(160, dash, true, false, 0, 0);
  input.poll(220, dash, true, false, 0, 0);
  input.poll(240, dash, true, true, 110, 210);
  TEST_ASSERT_TRUE(input.poll(300, dash, true, true, 110, 210).button == Button::Artifact);
}

void slide_from_outside() {
  TouchInput input;
  input.poll(0, dash, true, true, 250, 159);
  input.poll(20, dash, true, true, 250, 160);
  TEST_ASSERT_TRUE(input.poll(80, dash, true, true, 250, 160).button == Button::None);
  input.poll(100, dash, true, false, 0, 0);
  input.poll(160, dash, true, false, 0, 0);
  input.poll(180, dash, true, true, 250, 160);
  TEST_ASSERT_TRUE(input.poll(240, dash, true, true, 250, 160).button == Button::Walk);
}

void interrupted_hold() {
  for (int missing = 1; missing <= 2; ++missing) {
    TouchInput input;
    int count = 0;
    for (int t = 0; t <= 2000; t += 20) {
      const bool down = t < 500 || t >= 500 + missing * 20;
      const Press p = input.poll(t, dash, true, down, 40, 180);
      if (p.button != Button::None) ++count;
    }
    TEST_ASSERT_EQUAL_INT(1, count);
  }
}

void release_threshold() {
  TouchInput input;
  input.poll(0, dash, true, true, 40, 180);
  TEST_ASSERT_TRUE(input.poll(60, dash, true, true, 40, 180).button == Button::Rest);
  input.poll(500, dash, true, false, 0, 0);
  input.poll(559, dash, true, false, 0, 0);
  input.poll(560, dash, true, true, 40, 180);
  TEST_ASSERT_TRUE(input.poll(620, dash, true, true, 40, 180).button == Button::None);
  input.poll(640, dash, true, false, 0, 0);
  input.poll(700, dash, true, false, 0, 0);
  input.poll(720, dash, true, true, 40, 180);
  const Press p = input.poll(780, dash, true, true, 40, 180);
  TEST_ASSERT_TRUE(p.button == Button::Rest && p.contact_ms == 720);
}

void cancelled_slide_with_dropout() {
  TouchInput input;
  input.poll(0, dash, true, true, 105, 180);
  input.poll(20, dash, true, true, 106, 180);
  input.poll(40, dash, true, false, 0, 0);
  input.poll(60, dash, true, true, 106, 180);
  TEST_ASSERT_TRUE(input.poll(120, dash, true, true, 106, 180).button == Button::None);
}

void exact_cooldown() {
  TouchInput input;
  input.poll(0, dash, true, true, 0, 160);
  TEST_ASSERT_TRUE(input.poll(50, dash, true, true, 0, 160).button == Button::Rest);
  input.poll(70, dash, true, false, 0, 0);
  input.poll(130, dash, true, false, 0, 0);
  input.poll(300, dash, true, true, 0, 160);
  TEST_ASSERT_TRUE(input.poll(350, dash, true, true, 0, 160).button == Button::Rest);
}

void separate_presses() {
  TouchInput input;
  const uint64_t t = 0xffffffffULL - 20;
  input.poll(t, dash, true, true, 160, 180);
  TEST_ASSERT_TRUE(input.poll(t + 60, dash, true, true, 160, 180).button == Button::Move);
  input.poll(t + 80, dash, true, false, 0, 0);
  input.poll(t + 140, dash, true, false, 0, 0);
  input.poll(t + 309, dash, true, true, 160, 180);
  TEST_ASSERT_TRUE(input.poll(t + 380, dash, true, true, 160, 180).button == Button::None);
  input.poll(t + 400, dash, true, false, 0, 0);
  input.poll(t + 460, dash, true, false, 0, 0);
  input.poll(t + 480, dash, true, true, 160, 180);
  const Press p = input.poll(t + 540, dash, true, true, 160, 180);
  TEST_ASSERT_TRUE(p.button == Button::Move && p.contact_ms == t + 480);
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(boundaries);
  RUN_TEST(navigation);
  RUN_TEST(debounce_and_hold);
  RUN_TEST(cancel_until_release);
  RUN_TEST(disabled_during_contact);
  RUN_TEST(slide_from_outside);
  RUN_TEST(interrupted_hold);
  RUN_TEST(release_threshold);
  RUN_TEST(cancelled_slide_with_dropout);
  RUN_TEST(exact_cooldown);
  RUN_TEST(separate_presses);
  return UNITY_END();
}
