#include "dashboard.h"

#include <Arduino.h>
#include "tft_driver.h"
#include "tft_notice.h"
#include <esp_timer.h>
#include <cstring>
#include <atomic>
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
struct Metrics {
  hrlog::Recorder recorder;
  tft_ui::Loss loss;
  bool events_available;
};

// One status producer (setup, then hr_writer), one display consumer.
// Rotate buffers so neither formatting nor copying metrics holds the row mux.
Metrics buffers[3]{};
uint8_t staging = 1;
uint8_t displayed = 0;

struct Shared {
  hrlog::Row rows[kSensorCount];
  hrlog::Startup phase{};
  uint8_t published = 0;
};
Shared state{};

struct State {
  const Shared& frame;
  const Metrics& metrics;
};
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

template <size_t Capacity = 32>
struct Field {
  char previous[Capacity]{};
  uint16_t color = 0;
  void draw(Rect box, const char* text, uint16_t ink, int size, uint16_t bg = TFT_BLACK) {
    if (ink == color && !strncmp(previous, text, Capacity - 1)) return;
    const auto length = strnlen(text, Capacity - 1);
    if (strlen(previous) != length || tft_ui::scale(box, length, size) == 1)
      lcd.fillRect(box.x, box.y, box.w, box.h, bg);
    color = ink;
    memcpy(previous, text, length);
    previous[length] = '\0';
    text_box(box, previous, ink, bg, size);
  }
};

void fill_band(Rect band) {
  lcd.fillRect(band.x, band.y, band.w, band.h, tft_ui::kPanel);
}

void layout() {
  lcd.init();
  lcd.setRotation(1);
  lcd.fillScreen(TFT_BLACK);
  fill_band(tft_ui::headings());
  const auto titles = tft_ui::columns(tft_ui::headings(), true);
  text_box(titles.name, "SENSOR", TFT_WHITE, tft_ui::kPanel, 1, true);
  text_box(titles.ble, "BLE", TFT_WHITE, tft_ui::kPanel, 1);
  text_box(titles.bpm, "BPM", TFT_WHITE, tft_ui::kPanel, 1);
  text_box(titles.rr, "RR ms", TFT_WHITE, tft_ui::kPanel, 1);
  for (size_t i = 0; i < kSensorCount; ++i) {
    const auto r = tft_ui::row(i, kSensorCount);
    const auto field = tft_ui::columns(r).name;
    char name[17];
    tft_ui::clipped_name(name, field, kSensors[i].label);
    text_box(field, name, TFT_WHITE, TFT_BLACK, 1, true);
    lcd.fillRect(2, r.y + r.h - 1, 316, 1, tft_ui::kPanel);
  }
  fill_band(tft_ui::message_bar());
  // Stage F: all six controls are visual only. No selection until a saved event.
  for (int i = 0; i < 6; ++i) {
    const auto b = tft_ui::button(i);
    const auto ink = tft_ui::accents[i];
    const uint16_t tint = tft_ui::button_tint(ink);
    lcd.fillRect(b.x, b.y, b.w, b.h, tint);
    lcd.drawRect(b.x, b.y, b.w, b.h, tft_ui::button_border(ink));
    text_box(b, tft_ui::buttons[i], ink, tint, 2);
  }
}

void render(const State& snapshot) {
  static Field<> link[kSensorCount], bpm[kSensorCount], rr[kSensorCount];
  static Field<> status, timer, output;
  static Field<sizeof(tft_ui::Notice::text)> message;
  const int64_t now = esp_timer_get_time();
  char buf[32];
  const unsigned sec = (now - start) / 1000000;
  const auto& metrics = snapshot.metrics;
  auto recorder = metrics.recorder;
  recorder.startup = snapshot.frame.phase;
  const bool ready = recorder.startup == hrlog::Startup::Ready;
  const bool error = !ready || recorder.no_output();
  const bool warn = !strcmp(recorder.title(), "WARN");
  const auto ink = recorder.startup == hrlog::Startup::Init ? tft_ui::kMuted :
                   error ? tft_ui::kError : warn ? tft_ui::kWarn : tft_ui::kLive;
  if (status.color != ink) lcd.fillCircle(7, 12, 4, ink);
  status.draw(tft_ui::status_box(), recorder.title(), ink, 2);
  snprintf(buf, sizeof(buf), "%02u:%02u:%02u", sec / 3600, sec / 60 % 60, sec % 60);
  timer.draw(tft_ui::timer_box(), buf, error ? tft_ui::kMuted : TFT_WHITE, 2);
  output.draw(tft_ui::output_box(), recorder.output(), TFT_WHITE, 2);
  for (size_t i = 0; i < kSensorCount; ++i) {
    const auto& r = snapshot.frame.rows[i];
    const auto box = tft_ui::row(i, kSensorCount);
    const auto cells = tft_ui::columns(box);
    const bool valid = r.fresh(now) && r.hr;
    const bool show_rr = r.show_rr(now);
    link[i].draw(cells.ble, r.label(now),
                 !r.online ? tft_ui::kMuted : valid ? tft_ui::kLive : tft_ui::kWarn, 1);
    snprintf(buf, sizeof(buf), "%u", r.hr);
    bpm[i].draw(cells.bpm, valid ? buf : "--", valid ? TFT_WHITE : tft_ui::kMuted, 3);
    snprintf(buf, sizeof(buf), "%u", r.rr);
    rr[i].draw(cells.rr, show_rr ? buf : "--", show_rr ? tft_ui::kRr : tft_ui::kMuted, 3);
  }

#ifdef HR_EVENT_PROBE
  static hrlog::EventProbe probe;
  static uint64_t last_report = 0;
  const uint64_t ms = now / 1000;
  const bool finished = probe.done();
  const unsigned before = probe.saved();
  if (ready) {
    probe.poll(ms, metrics.events_available, storage::submit_event, storage::receive_event);
  }
  snprintf(buf, sizeof(buf), "EV %u/100 %s", probe.saved(), probe.status());
  message.draw(tft_ui::message_box(), buf, probe.done() && probe.saved() != probe.count ?
               tft_ui::kError : tft_ui::kLive, 2, tft_ui::kPanel);
  if ((!finished && probe.done()) || (before != probe.saved() && probe.saved() % 10 == 0) ||
      ms - last_report >= 5000) {
    storage::log_event("# event_probe: %s", buf);
    last_report = ms;
  }
#else
  const auto line = tft_ui::notice(recorder, metrics.events_available, metrics.loss);
  message.draw(tft_ui::message_box(), line.text, line.color, 2, tft_ui::kPanel);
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
    const Shared snapshot = state;
    displayed = snapshot.published;
    portEXIT_CRITICAL(&mux);
    render({snapshot, buffers[snapshot.published]});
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
  auto& next = buffers[staging];
  next.recorder.update(stats);
  next.loss = {ble.queue_dropped, ble.truncated, parse_errors};
  next.events_available = storage::events_available();
  portENTER_CRITICAL(&mux);
  state.published = staging;
  const auto pinned = displayed;
  portEXIT_CRITICAL(&mux);
  // Until the next publish, the reader can pin only the old or the new slot.
  do {
    staging = (staging + 1) % 3;
  } while (staging == pinned);
}
}  // namespace dashboard
