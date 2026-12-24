#include "dashboard.h"

#include <Arduino.h>
#include "tft_driver.h"
#include "tft_layout.h"
#include <esp_timer.h>
#include <cstring>
#include <atomic>
#include <utility>
#ifdef HR_TOUCH_PROBE
#include "touch_gpio.h"
#include "touch_probe.h"
#endif

#include "app_config.h"
#include "ble_central.h"
#include "storage.h"
#ifdef HR_EVENT_PROBE
#include "event_probe.h"
#endif

namespace dashboard {
namespace {
static_assert(kSensorCount <= 5, "Dashboard supports five sensors");
using hrlog::Row;
struct Metrics {
  hrlog::Recorder recorder;
  uint32_t dropped, truncated, errors;
};

// One status producer (setup, then hr_writer), one display consumer.
// Rotate buffers so neither formatting nor copying metrics holds the row mux.
Metrics buffers[3]{};
Metrics* staging = &buffers[0];
Metrics* published = &buffers[1];
Metrics* displayed = &buffers[2];
bool updated = false;

struct State {
  Row rows[kSensorCount];
  hrlog::Startup phase{};
  Metrics* metrics = nullptr;
};
State state{};
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
int64_t start;
TFT_eSPI lcd;

// All dynamic fields have fixed bounds. Only clear when the text footprint changes.
using tft_ui::Rect;
void text_box(Rect box, const char* text, uint16_t ink, uint16_t bg, int preferred,
              bool left = false) {
  const int length = strlen(text);
  const int size = tft_ui::scale(box, length, preferred);
  lcd.setTextSize(size);
  const int font = size == 1 && box.h >= 16 && lcd.textWidth(text, 2) <= box.w ? 2 : 1;
  const int width = font == 2 ? lcd.textWidth(text, 2) : length * 6 * size;
  const int height = font == 2 ? 16 : 8 * size;
  lcd.setTextColor(ink, bg);
  lcd.drawString(text, box.x + (left ? 0 : (box.w - width) / 2),
                 box.y + (box.h - height) / 2, font);
}

struct Field {
  char previous[48]{};
  uint16_t color = 0;
  void draw(Rect box, const char* text, uint16_t ink, int size, uint16_t bg = TFT_BLACK) {
    if (ink == color && !strcmp(previous, text)) return;
    if (strlen(previous) != strlen(text) ||
        tft_ui::scale(box, strlen(text), size) == 1)
      lcd.fillRect(box.x, box.y, box.w, box.h, bg);
    color = ink;
    snprintf(previous, sizeof(previous), "%s", text);
    text_box(box, previous, ink, bg, size);
  }
};

void layout() {
  lcd.init();
  lcd.setRotation(1);
  lcd.fillScreen(TFT_BLACK);
  lcd.fillRect(0, 26, 320, 14, tft_ui::panel);
  text_box({6, 26, 100, 14}, "SENSOR", TFT_WHITE, tft_ui::panel, 1, true);
  text_box({106, 26, 56, 14}, "BLE", TFT_WHITE, tft_ui::panel, 1);
  text_box({162, 26, 64, 14}, "BPM", TFT_WHITE, tft_ui::panel, 1);
  text_box({226, 26, 94, 14}, "RR ms", TFT_WHITE, tft_ui::panel, 1);
  for (size_t i = 0; i < kSensorCount; ++i) {
    const auto r = tft_ui::row(i, kSensorCount);
    text_box({5, r.y, 100, r.h - 1}, tft_ui::sensor_name(kSensors[i].label),
             TFT_WHITE, TFT_BLACK, 1, true);
    lcd.fillRect(2, r.y + r.h - 1, 316, 1, tft_ui::panel);
  }
  lcd.fillRect(0, 140, 320, 20, tft_ui::panel);
  // Stage F: all six controls are visual only. No selection until a saved event.
  for (int i = 0; i < 6; ++i) {
    const auto b = tft_ui::button(i);
    const auto ink = tft_ui::accents[i];
    const uint16_t tint = (ink & 0xc718) >> 3;
    lcd.fillRect(b.x, b.y, b.w, b.h, tint);
    lcd.drawRect(b.x, b.y, b.w, b.h, (ink & 0xf7de) >> 1);
    text_box(b, tft_ui::buttons[i], ink, tint, 2);
  }
}

void render(const State& snapshot) {
  static Field link[kSensorCount], bpm[kSensorCount], rr[kSensorCount];
  static Field status, timer, output, message;
  const int64_t now = esp_timer_get_time();
  char buf[32];
  const unsigned sec = (now - start) / 1000000;
  const auto& metrics = *snapshot.metrics;
  auto recorder = metrics.recorder;
  recorder.startup = snapshot.phase;
  const bool ready = recorder.startup == hrlog::Startup::Ready;
  const bool error = !ready || recorder.no_output();
  const bool warn = !strcmp(recorder.title(), "WARN");
  const auto ink = recorder.startup == hrlog::Startup::Init ? tft_ui::muted :
                   error ? tft_ui::error : warn ? tft_ui::warn : tft_ui::live;
  if (status.color != ink) lcd.fillCircle(7, 12, 4, ink);
  status.draw({15, 0, 69, 26}, recorder.title(), ink, 2);
  snprintf(buf, sizeof(buf), "%02u:%02u:%02u", sec / 3600, sec / 60 % 60, sec % 60);
  timer.draw({84, 0, 112, 26}, buf, TFT_WHITE, 2);
  output.draw({196, 0, 124, 26}, recorder.output(), TFT_WHITE, 2);
  for (size_t i = 0; i < kSensorCount; ++i) {
    const Row& r = snapshot.rows[i];
    const auto box = tft_ui::row(i, kSensorCount);
    const int y = box.y, h = box.h - 1;
    const bool valid = r.fresh(now) && r.hr;
    const bool show_rr = r.show_rr(now);
    link[i].draw({106, y, 56, h}, r.label(now),
                 !r.online ? tft_ui::muted : valid ? tft_ui::live : tft_ui::warn, 2);
    snprintf(buf, sizeof(buf), "%u", r.hr);
    bpm[i].draw({162, y, 64, h}, valid ? buf : "--", valid ? TFT_WHITE : tft_ui::muted, 3);
    snprintf(buf, sizeof(buf), "%u", r.rr);
    rr[i].draw({226, y, 94, h}, show_rr ? buf : "--", show_rr ? tft_ui::rr : tft_ui::muted, 3);
  }

#ifdef HR_EVENT_PROBE
  static hrlog::EventProbe probe;
  static uint64_t last_report = 0;
  const uint64_t ms = now / 1000;
  const bool finished = probe.done();
  const unsigned before = probe.saved();
  if (ready) {
    probe.poll(ms, storage::events_available(), storage::submit_event, storage::receive_event);
  }
  snprintf(buf, sizeof(buf), "EV %u/100 %s", probe.saved(), probe.status());
  message.draw({4, 140, 312, 20}, buf, probe.done() && probe.saved() != probe.count ?
               tft_ui::error : tft_ui::live, 2, tft_ui::panel);
  if ((!finished && probe.done()) || (before != probe.saved() && probe.saved() % 10 == 0) ||
      ms - last_report >= 5000) {
    storage::log_event("# event_probe: %s", buf);
    last_report = ms;
  }
#else
  if (!ready) {
    const bool init = recorder.startup == hrlog::Startup::Init;
    message.draw({4, 140, 312, 20}, init ? "STARTING" : recorder.title(),
                 init ? tft_ui::muted : tft_ui::error, 2, tft_ui::panel);
    return;
  }
  const bool stopped = recorder.no_output();
  if (!stopped && ready && (metrics.dropped || metrics.truncated || metrics.errors)) {
    char loss[48];
    snprintf(loss, sizeof(loss), "LOSS q:%lu t:%lu p:%lu",
             (unsigned long)metrics.dropped, (unsigned long)metrics.truncated,
             (unsigned long)metrics.errors);
    message.draw({4, 140, 312, 20}, loss, tft_ui::warn, 2, tft_ui::panel);
    return;
  }
  const bool no_card = recorder.sd == hrlog::SdState::Unavailable;
  const bool markers_off = ready && !storage::events_available();
  const char* notice = stopped ? "NOT RECORDING" :
                       !markers_off ? "Events: 00" :
                       no_card ? "NO SD - MARKERS OFF" :
                       recorder.sd != hrlog::SdState::Active ? "USB ONLY - MARKERS OFF" :
                       "MARKERS OFF";
  message.draw({4, 140, 312, 20}, notice, stopped ? tft_ui::error :
               markers_off ? tft_ui::warn : TFT_WHITE, 2, tft_ui::panel);
#endif
}

std::atomic<int> stack_free{-1};

void display_task(void*) {
  layout();
#ifdef HR_TOUCH_PROBE
  xpt2046::Gpio pins;
  pins.begin();
  xpt2046::Driver<xpt2046::Gpio> touch(pins);
  xpt2046::Probe probe;
  uint32_t last_log = millis(), last_frame = last_log - 250;
#endif
  for (;;) {
#ifdef HR_TOUCH_PROBE
    if (probe.started) delay(20);
    const uint32_t before = micros();
    const auto sample = touch.read();
    const uint32_t duration = micros() - before;
    probe.observe(before, duration, sample.down);
    const uint32_t now = millis();
    if (now - last_log >= 5000) {
      probe.report(storage::log_event);
      last_log = now;
    }
    if (now - last_frame < 250) continue;
    last_frame = now;
#endif
    portENTER_CRITICAL(&mux);
    if (updated) {
      std::swap(published, displayed);
      updated = false;
    }
    State snapshot = state;
    portEXIT_CRITICAL(&mux);
    snapshot.metrics = displayed;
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
  state.phase = phase;
  portEXIT_CRITICAL(&mux);
}

void status(const hrlog::RecordingStats& stats, uint32_t parse_errors) {
  const auto ble = ble_central::stats();
  staging->recorder.update(stats);
  staging->dropped = ble.queue_dropped;
  staging->truncated = ble.truncated;
  staging->errors = parse_errors;
  portENTER_CRITICAL(&mux);
  std::swap(staging, published);
  updated = true;
  portEXIT_CRITICAL(&mux);
}
}  // namespace dashboard
