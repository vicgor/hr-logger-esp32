// Standalone Goouuu display and touch diagnostic. No BLE or SD access.
#include <Arduino.h>
#include "touch_gpio.h"
#include "touch_calibration.h"
#include "tft_driver.h"

namespace {
TFT_eSPI lcd;
xpt2046::Gpio pins;
xpt2046::Driver<xpt2046::Gpio> touch(pins);
using namespace xpt2046;
Point raw[kFitCount];
Calibration calibration;
int step = 0;
constexpr int kDone = kFitCount + kChecks;

void prompt() {
  lcd.fillScreen(TFT_BLACK);
  lcd.drawRect(0, 0, lcd.width(), lcd.height(), TFT_WHITE);
  lcd.setTextColor(TFT_WHITE, TFT_BLACK);
  const bool calibrating = step < kFitCount;
  Point target{};
  if (calibrating) target = kFit[step];
  else if (!check_target(step - kFitCount, target)) return;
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
  if (lcd.width() != kWidth || lcd.height() != kHeight) {
    Serial.println("# expected 320x240");
    lcd.drawString("Expected 320x240", 12, 8, 2);
    step = -1;
    return;
  }
  prompt();
}

void loop() {
  static Point window[kWindow];
  static int hits = 0, misses = 0;
  static bool wait_release = true;
  static uint32_t last_report = 0;
  delay(20);
  const auto reading = touch.read();
  Point p = reading.raw;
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
  if (step < kDone) {
    window[hits++] = p;
    if (hits < kWindow) return;
    wait_release = true;
    hits = 0;
    if (!stable_median(window, p)) {
      Serial.println("# unstable contact, repeat target");
      lcd.drawString("Release and retry", 40, 145, 2);
      return;
    }
  }
  if (step < kFitCount) {
    raw[step++] = p;
    if (step == kFitCount && !calibration.fit(raw)) {
      Serial.println("# calibration invalid, retry");
      step = 0;
    }
    prompt();
    return;
  }
  Pixel mapped{};
  if (!calibration.map(p, mapped)) return;
  if (step < kDone) {
    Point target{};
    if (!check_target(step - kFitCount, target)) return;
    const bool ok = within_tolerance(mapped, target);
    Serial.printf("# check %d/9 x=%.3f y=%.3f %s\n", step - kFitCount + 1,
                  mapped.x, mapped.y, ok ? "OK" : "MISS");
    if (!ok) {
      lcd.fillScreen(TFT_BLACK);
      lcd.drawString("MISS   RESET to repeat", 40, 100, 2);
      step = -1;
      return;
    }
    if (++step < kDone) {
      prompt();
      return;
    }
    lcd.fillScreen(TFT_BLACK);
    lcd.drawString("PASS   Draw to test   RESET to repeat", 12, 8, 2);
  }
  const auto pixel = mapped.rounded();
  if (pixel.x >= 0 && pixel.y >= 0 && pixel.x < lcd.width() && pixel.y < lcd.height()) {
    lcd.fillCircle(pixel.x, pixel.y, 3, TFT_GREEN);
  }
}
