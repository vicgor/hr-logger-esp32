// Standalone Goouuu display and touch diagnostic. No BLE or SD access.
#include <Arduino.h>
#include <SPI.h>
#include "tft_driver.h"

namespace {
TFT_eSPI lcd;
SPIClass touch(HSPI);
constexpr int kClock = 42, kMiso = 41, kMosi = 2, kCs = 1;
constexpr int kMargin = 24;
struct Point {
  int x, y;
};
Point targets[4];
Point raw[3];
int step = 0;
int determinant = 0;

// XPT2046 differential conversions, 12 bits. Keep ADC on until the last read.
int read_adc(uint8_t command) {
  touch.transfer(command);
  return (touch.transfer16(0) >> 3) & 0xFFF;
}

bool sample(Point& p, int& pressure) {
  touch.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kCs, LOW);
  const int z1 = read_adc(0xB1);
  const int z2 = read_adc(0xC1);
  read_adc(0xD1);
  p.x = read_adc(0xD1);
  read_adc(0x91);
  p.y = read_adc(0x90);
  digitalWrite(kCs, HIGH);
  touch.endTransaction();
  pressure = z1 + 4095 - z2;
  return z1 > 0 && z2 < 4095 && pressure > 350 &&
         p.x > 0 && p.x < 4095 && p.y > 0 && p.y < 4095;
}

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
  lcd.drawString(step < 3 ? "Tap each ring and release" : "Check bottom right", 40, 82, 2);
  lcd.drawString(step < 3 ? "Calibration" : "Then draw to test", 40, 105, 2);
  lcd.drawCircle(targets[step].x, targets[step].y, 12, TFT_CYAN);
  lcd.fillCircle(targets[step].x, targets[step].y, 2, TFT_WHITE);
  Serial.printf("# target %d: %d,%d\n", step + 1, targets[step].x, targets[step].y);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(1200);
  Serial.println("# TFT ILI9341 FSPI / touch XPT2046 HSPI");
  pinMode(kCs, OUTPUT);
  digitalWrite(kCs, HIGH);
  lcd.init();
  Serial.println("# lcd.init returned");
  touch.begin(kClock, kMiso, kMosi, kCs);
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
  targets[3] = {right, bottom};
  prompt();
}

void loop() {
  static int hits = 0, misses = 0;
  static bool wait_release = true;
  static uint32_t last_report = 0;
  delay(20);
  Point p;
  int pressure;
  const bool down = sample(p, pressure);
  const uint32_t now = millis();
  if (now - last_report >= (down ? 150u : 2000u)) {
    Serial.printf("# raw x=%d y=%d z=%d down=%d\n", p.x, p.y, pressure, down);
    last_report = now;
  }
  if (!down) {
    hits = 0;
    if (++misses >= 4) wait_release = false;
    return;
  }
  misses = 0;
  if (wait_release || ++hits < 3) return;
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
  if (step == 3) {
    const Point error = delta(pixel, targets[3]);
    const bool ok = error.x * error.x + error.y * error.y <= 12 * 12;
    Serial.printf("# check x=%d y=%d %s\n", pixel.x, pixel.y, ok ? "PASS" : "MISS");
    wait_release = true;
    if (!ok) {
      lcd.drawString("Miss: retry or RESET", 40, 130, 2);
      return;
    }
    ++step;
    lcd.fillScreen(TFT_BLACK);
    lcd.drawString("PASS   Draw to test   RESET to repeat", 12, 8, 2);
  }
  if (pixel.x >= 0 && pixel.y >= 0 && pixel.x < lcd.width() && pixel.y < lcd.height()) {
    lcd.fillCircle(pixel.x, pixel.y, 3, TFT_GREEN);
  }
}
