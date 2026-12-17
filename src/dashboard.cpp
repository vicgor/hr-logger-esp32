#include "dashboard.h"

#include <Arduino.h>
#include "tft_driver.h"
#include <esp_timer.h>
#include <cstring>

#include "app_config.h"
#include "ble_central.h"
#include "storage.h"

namespace dashboard {
namespace {
static_assert(kSensorCount <= 5, "Dashboard supports five sensors");
constexpr int kRowHeight = 135 / kSensorCount;
constexpr int row_y(int index) { return 50 + index * kRowHeight + (kRowHeight - 16) / 2; }
constexpr int64_t kFreshUs = 3000000;
constexpr uint16_t kMuted = 0x9D36, kPanel = 0x10E4, kAccent = 0x47BA;
struct Row {
  bool online;
  int64_t since, received, rr_time;
  unsigned hr, rr;
};
struct State {
  Row rows[kSensorCount];
  uint32_t errors;
  bool sd;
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
  snprintf(buf, sizeof(buf), "REC %02u:%02u:%02u", sec / 3600, sec / 60 % 60, sec % 60);
  timer.draw(8, 7, 210, 2, kAccent, buf);
  output.draw(232, 10, 84, 1, TFT_WHITE, snapshot.sd ? "USB + SD" : "USB only");
  for (size_t i = 0; i < kSensorCount; ++i) {
    const Row& r = snapshot.rows[i];
    const int y = row_y(i);
    const bool fresh = r.online && r.received && now - r.received <= kFreshUs;
    const bool valid = fresh && r.hr;
    const char* label = !r.online ? "OFF" : !fresh ? "WAIT" : !r.hr ? "NO HR" : "LIVE";
    link[i].draw(103, y + 4, 54, 1, !r.online ? kMuted : valid ? kAccent : TFT_YELLOW, label);
    snprintf(buf, sizeof(buf), "%u", r.hr);
    bpm[i].draw(163, y, 66, 2, valid ? TFT_WHITE : kMuted, valid ? buf : "--");
    const bool show_rr = valid && r.rr_time && now - r.rr_time <= kFreshUs;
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

void display_task(void*) {
  layout();
  for (;;) {
    portENTER_CRITICAL(&mux);
    const State snapshot = state;
    portEXIT_CRITICAL(&mux);
    render(snapshot);
    delay(250);
  }
}
}  // namespace

void begin(int64_t start_us) {
  start = start_us;
  if (xTaskCreate(display_task, "hr_display", 6144, nullptr, 1, nullptr) != pdPASS) {
    storage::log_event("# TFT task unavailable, continuing without display");
  }
}

void connection(size_t slot, bool online) {
  const auto now = esp_timer_get_time();
  portENTER_CRITICAL(&mux);
  Row& row = state.rows[slot];
  row = {};
  row.online = online;
  row.since = now;
  portEXIT_CRITICAL(&mux);
}

void measurement(size_t slot, int64_t time_us, const hrlog::HrmPacket& packet) {
  // 0xFFFF in 1/1024 s units is the missing RR seen on Scosche.
  const float last = packet.rr_count ? packet.rr_ms[packet.rr_count - 1] : 0;
  const bool valid = last > 0 && last < 65535 * 1000.0f / 1024;
  const unsigned rounded = valid ? unsigned(last + 0.5f) : 0;
  portENTER_CRITICAL(&mux);
  Row& r = state.rows[slot];
  // Ignore queued samples belonging to a previous connection.
  if (r.online && time_us >= r.since) {
    r.received = time_us;
    r.hr = packet.hr;
    if (!r.hr || packet.rr_count) {
      r.rr = rounded;
      r.rr_time = r.hr && valid ? time_us : 0;
    }
  }
  portEXIT_CRITICAL(&mux);
}

void status(uint32_t errors, bool sd) {
  portENTER_CRITICAL(&mux);
  state.errors = errors;
  state.sd = sd;
  portEXIT_CRITICAL(&mux);
}
}  // namespace dashboard
