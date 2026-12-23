// Standalone Goouuu display and touch diagnostic. No BLE or SD access.
#include <Arduino.h>
#include "touch_gpio.h"
#include "tft_driver.h"

namespace {
TFT_eSPI lcd;
xpt2046::Gpio pins;
xpt2046::Driver<xpt2046::Gpio> touch(pins);
using xpt2046::Point;
constexpr int kMargin = 24;
Point targets[3];
Point raw[3];
int step = 0;
int determinant = 0;

Point delta(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
int cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }

// Fit both axes together so swapped and inverted panels work too.
Point map_touch(Point p) {
  const Point d = delta(p, raw[0]);
  const float u = cross(d, delta(raw[2], raw[0])) / float(determinant);
  const float v = cross(delta(raw[1], raw[0]), d) / float(determinant);
  return {kMargin + int(u * (targets[1].x - kMargin)),
          kMargin + int(v * (targets[2].y - kMargin))};
}

void prompt() {
  lcd.fillScreen(TFT_BLACK);
  lcd.drawRect(0, 0, lcd.width(), lcd.height(), TFT_WHITE);
  lcd.setTextColor(TFT_WHITE, TFT_BLACK);
  const bool calibrating = step < 3;
  const auto target = calibrating ? targets[step] : xpt2046::check_target(step - 3);
  lcd.drawString(calibrating ? "Calibration" : "Check 9 points", 40, 64, 2);
  lcd.drawString("Tap ring and release", 40, 84, 2);
  lcd.drawCircle(target.x, target.y, 12, TFT_CYAN);
  lcd.fillCircle(target.x, target.y, 2, TFT_WHITE);
  Serial.printf("# target %d: %d,%d\n", step + 1, target.x, target.y);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println("# TFT ILI9341 FSPI / touch XPT2046 software SPI");
  pins.begin();
  lcd.init();
  Serial.println("# lcd.init returned");
  Serial.println("# starting color test");
  const uint16_t colors[] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE};
  for (int i = 0; i < 4; ++i) {
    lcd.setRotation(i);
    lcd.fillScreen(colors[i]);
    lcd.setTextColor(TFT_BLACK, colors[i]);
    char label[48];
    snprintf(label, sizeof(label), "Rotation %d   %d x %d", i, lcd.width(), lcd.height());
    lcd.drawString(label, 12, 12, 2);
    delay(1200);
  }
  lcd.setRotation(1);
  const int right = lcd.width() - 1 - kMargin, bottom = lcd.height() - 1 - kMargin;
  targets[0] = {kMargin, kMargin};
  targets[1] = {right, kMargin};
  targets[2] = {kMargin, bottom};
  prompt();
}

void loop() {
  static int hits = 0, misses = 0;
  static bool wait_release = true;
  static uint32_t last_report = 0;
  delay(20);
  const auto reading = touch.read();
  const Point p = reading.raw;
  const bool down = reading.down;
  const uint32_t now = millis();
  if (now - last_report >= (down ? 150u : 2000u)) {
    Serial.printf("# raw x=%d y=%d z=%d down=%d\n", p.x, p.y, reading.pressure, down);
    last_report = now;
  }
  if (!down) {
    hits = 0;
    if (misses < 4) ++misses;
    if (misses >= 4) wait_release = false;
    return;
  }
  misses = 0;
  if (step < 0 || wait_release) return;
  if (hits < 3) ++hits;
  if (hits < 3) return;
  if (step < 3) {
    wait_release = true;
    raw[step++] = p;
    if (step == 3) {
      determinant = cross(delta(raw[1], raw[0]), delta(raw[2], raw[0]));
      if (abs(determinant) < 1000000) {
        Serial.println("# calibration invalid, retry");
        step = 0;
      }
    }
    prompt();
    return;
  }
  const Point pixel = map_touch(p);
  if (step < 12) {
    const auto target = xpt2046::check_target(step - 3);
    const bool ok = xpt2046::within_tolerance(pixel, target);
    Serial.printf("# check %d/9 x=%d y=%d %s\n", step - 2, pixel.x, pixel.y,
                  ok ? "OK" : "MISS");
    wait_release = true;
    if (!ok) {
      lcd.fillScreen(TFT_BLACK);
      lcd.drawString("MISS   RESET to repeat", 40, 100, 2);
      step = -1;
      return;
    }
    if (++step < 12) {
      prompt();
      return;
    }
    lcd.fillScreen(TFT_BLACK);
    lcd.drawString("PASS   Draw to test   RESET to repeat", 12, 8, 2);
  }
  if (pixel.x >= 0 && pixel.y >= 0 && pixel.x < lcd.width() && pixel.y < lcd.height()) {
    lcd.fillCircle(pixel.x, pixel.y, 3, TFT_GREEN);
  }
}
