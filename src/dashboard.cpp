#include "dashboard.h"

#include <Arduino.h>
#include "tft_driver.h"
#include <esp_timer.h>
#include <cstring>
#include <atomic>
#ifdef HR_TOUCH_PROBE
#include "touch_gpio.h"
#endif

#include "app_config.h"
#include "ble_central.h"
#include "storage.h"

namespace dashboard {
namespace {
static_assert(kSensorCount <= 5, "Dashboard supports five sensors");
constexpr int kRowHeight = 135 / kSensorCount;
constexpr int row_y(int index) { return 50 + index * kRowHeight + (kRowHeight - 16) / 2; }
constexpr uint16_t kMuted = 0x9D36, kPanel = 0x10E4, kAccent = 0x47BA;
using hrlog::Row;
struct State {
  Row rows[kSensorCount];
  uint32_t errors;
  hrlog::Recorder recorder;
};
State state{};
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
int64_t start;
TFT_eSPI lcd;

// Fixed-width font. Only repaint a field when its text or color changes.
struct Field {
  char previous[24]{};
  uint16_t color = 0;
  void draw(int x, int y, int width, int size, uint16_t ink, const char* text) {
    if (ink == color && strcmp(previous, text) == 0) return;
    color = ink;
    snprintf(previous, sizeof(previous), "%s", text);
    lcd.setTextSize(size);
    lcd.setTextColor(ink, TFT_BLACK);
    lcd.drawString(previous, x, y, 1);
    const int used = 6 * size * strlen(previous);
    if (used < width) lcd.fillRect(x + used, y, width - used, 8 * size, TFT_BLACK);
  }
};

void layout() {
  lcd.init();
  lcd.setRotation(1);
  lcd.fillScreen(TFT_BLACK);
  lcd.fillRect(0, 29, 320, 21, kPanel);
  lcd.setTextColor(kMuted, kPanel);
  lcd.drawString("SENSOR", 8, 36, 1);
  lcd.drawString("BLE", 103, 36, 1);
  lcd.drawString("BPM", 163, 36, 1);
  lcd.drawString("RR ms", 237, 36, 1);
  for (size_t i = 0; i < kSensorCount; ++i) {
    const int y = row_y(i);
    lcd.setTextColor(TFT_WHITE, TFT_BLACK);
    char name[16];
    snprintf(name, sizeof(name), "%.15s", kSensors[i].label);
    lcd.drawString(name, 8, y + 4, 1);
    lcd.fillRect(8, 49 + (i + 1) * kRowHeight, 304, 1, kPanel);
  }
}

void render(const State& snapshot) {
  static Field link[kSensorCount], bpm[kSensorCount], rr[kSensorCount];
  static Field timer, output, heap, lost, cut, errors;
  const int64_t now = esp_timer_get_time();
  char buf[32];
  const unsigned sec = (now - start) / 1000000;
  const auto& recorder = snapshot.recorder;
  const bool ready = recorder.startup == hrlog::Startup::Ready;
  if (ready) {
    snprintf(buf, sizeof(buf), "%s %02u:%02u:%02u", recorder.title(),
             sec / 3600, sec / 60 % 60, sec % 60);
  }
  const bool error = !ready || recorder.no_output();
  const bool warn = strcmp(recorder.title(), "WARN") == 0;
  timer.draw(8, 7, 210, 2, error ? TFT_RED : warn ? TFT_YELLOW : kAccent,
             ready ? buf : recorder.title());
  output.draw(232, 10, 84, 1, TFT_WHITE, recorder.output());
  for (size_t i = 0; i < kSensorCount; ++i) {
    const Row& r = snapshot.rows[i];
    const int y = row_y(i);
    const bool valid = r.fresh(now) && r.hr;
    const char* label = r.label(now);
    link[i].draw(103, y + 4, 54, 1, !r.online ? kMuted : valid ? kAccent : TFT_YELLOW, label);
    snprintf(buf, sizeof(buf), "%u", r.hr);
    bpm[i].draw(163, y, 66, 2, valid ? TFT_WHITE : kMuted, valid ? buf : "--");
    const bool show_rr = r.show_rr(now);
    snprintf(buf, sizeof(buf), "%u", r.rr);
    rr[i].draw(237, y, 72, 2, show_rr ? kAccent : kMuted, show_rr ? buf : "--");
  }
  const auto stats = ble_central::stats();
  auto counter = [&](Field& field, int x, int y, const char* name, unsigned n) {
    snprintf(buf, sizeof(buf), "%s %u", name, n);
    field.draw(x, y, 150, 1, n ? TFT_YELLOW : kMuted, buf);
  };
  counter(lost, 8, 196, "Queue drops", stats.queue_dropped);
  counter(cut, 164, 196, "Truncated", stats.truncated);
  counter(errors, 8, 217, "Parse errors", snapshot.errors);
  snprintf(buf, sizeof(buf), "Free heap %u KiB", unsigned(ESP.getFreeHeap() / 1024));
  heap.draw(164, 217, 150, 1, TFT_WHITE, buf);
}

std::atomic<int> stack_free{-1};

void display_task(void*) {
  layout();
#ifdef HR_TOUCH_PROBE
  xpt2046::Gpio pins;
  pins.begin();
  xpt2046::Driver<xpt2046::Gpio> touch(pins);
  uint32_t samples = 0, contacts = 0, max_us = 0;
  uint32_t last_log = millis(), last_frame = last_log - 250;
  bool was_down = false;
#endif
  for (;;) {
#ifdef HR_TOUCH_PROBE
    if (samples) delay(20);
    const uint32_t before = micros();
    const auto sample = touch.read();
    const uint32_t duration = micros() - before;
    if (duration > max_us) max_us = duration;
    ++samples;
    if (sample.down && !was_down) ++contacts;
    was_down = sample.down;
    const uint32_t now = millis();
    if (now - last_log >= 5000) {
      storage::log_event("# touch: samples=%lu edges=%lu max_us=%lu down=%d",
                         (unsigned long)samples, (unsigned long)contacts,
                         (unsigned long)max_us, int(sample.down));
      last_log = now;
    }
    if (now - last_frame < 250) continue;
    last_frame = now;
#endif
    portENTER_CRITICAL(&mux);
    const State snapshot = state;
    portEXIT_CRITICAL(&mux);
    render(snapshot);
    stack_free.store(uxTaskGetStackHighWaterMark(nullptr), std::memory_order_relaxed);
#ifndef HR_TOUCH_PROBE
    delay(250);
#endif
  }
}
}  // namespace

int stack_min_free() { return stack_free.load(std::memory_order_relaxed); }

void begin(int64_t start_us) {
  start = start_us;
  if (xTaskCreate(display_task, "hr_display", 6144, nullptr, 1, nullptr) != pdPASS) {
    storage::log_event("# TFT task unavailable, continuing without display");
  }
}

void connection(size_t slot, bool online) {
  const auto now = esp_timer_get_time();
  portENTER_CRITICAL(&mux);
  // A disconnect that already cleared the row must not be undone by a late setup.
  state.rows[slot].connect(online && ble_central::is_connecting(slot), now);
  portEXIT_CRITICAL(&mux);
}

void measurement(size_t slot, int64_t time_us, const hrlog::HrmPacket& packet) {
  portENTER_CRITICAL(&mux);
  state.rows[slot].measure(time_us, packet);
  portEXIT_CRITICAL(&mux);
}

void startup(hrlog::Startup phase) {
  portENTER_CRITICAL(&mux);
  state.recorder.startup = phase;
  portEXIT_CRITICAL(&mux);
}

void status(uint32_t errors, const hrlog::RecordingStats& stats) {
  portENTER_CRITICAL(&mux);
  state.errors = errors;
  state.recorder.update(stats);
  portEXIT_CRITICAL(&mux);
}
}  // namespace dashboard
