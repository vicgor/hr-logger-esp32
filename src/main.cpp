// hr-logger-esp32: одновременная запись ЧСС и RR с нескольких BLE-датчиков.
// Формат вывода совпадает с `hr-compare record`.
#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "app_config.h"
#include "ble_central.h"
#include "csv_row.h"
#include "hrm.h"
#include "sample.h"
#include "storage.h"
#include "wallclock.h"
#ifdef HR_DISPLAY
#include "dashboard.h"
#endif

namespace {

QueueHandle_t g_samples = nullptr;
int64_t g_utc_at_boot_ms = 0;
int64_t g_session_start_us = 0;
uint32_t g_parse_errors = 0;  // пакеты короче минимального для 0x2A37
uint32_t g_partial_packets = 0;
uint32_t g_rr_dropped = 0;
uint32_t g_last_stats_ms = 0;

void write_sample(const Sample& s) {
  hrlog::HrmPacket pkt;
  if (!hrlog::parse_hrm(s.data, s.len, pkt, s.original_len)) {
    ++g_parse_errors;
    return;
  }
  g_partial_packets += pkt.partial;
  g_rr_dropped += pkt.rr_dropped;
#ifdef HR_DISPLAY
  dashboard::measurement(s.slot, s.t_us, pkt);
#endif
  char line[hrlog::kCsvCapacity];
  const size_t n = hrlog::format_csv_row(s.t_us - g_session_start_us,
                                         hrlog::wall_time_ms(s.t_us, g_utc_at_boot_ms),
                                         kSensors[s.slot].label, pkt, line, sizeof(line));
  storage::write_line(line, n);
}

// Periodic USB diagnostics. Keep the existing stats line for log parsers.
void report_stats() {
  const uint32_t now = millis();
  if (now - g_last_stats_ms < kStatsIntervalMs) return;
  g_last_stats_ms = now;
  const ble_central::Stats s = ble_central::stats();
  storage::log_event("# stats: queue_dropped=%lu truncated=%lu parse_errors=%lu",
                     static_cast<unsigned long>(s.queue_dropped),
                     static_cast<unsigned long>(s.truncated),
                     static_cast<unsigned long>(g_parse_errors));
  storage::log_event("# rr: dropped=%lu partial=%lu", (unsigned long)g_rr_dropped,
                     (unsigned long)g_partial_packets);
  const auto& w = storage::stats();
  storage::log_event("# writer: rows=%lu format_errors=%lu", (unsigned long)w.rows,
                     (unsigned long)w.format_errors);
  storage::log_event("# sd: rows=%lu errors=%lu", (unsigned long)w.sd_rows,
                     (unsigned long)w.sd_errors);
  storage::log_event("# sync: rows=%lu errors=%lu", (unsigned long)w.sd_synced,
                     (unsigned long)w.sync_errors);
  storage::log_event("# usb: rows=%lu short_writes=%lu offline=%lu", (unsigned long)w.usb_rows,
                     (unsigned long)w.usb_short, (unsigned long)w.usb_offline);
  const auto elapsed = (esp_timer_get_time() - g_session_start_us) / 1000000;
  storage::log_event("# heap: free=%lu min_free=%lu t_s=%lu",
                     static_cast<unsigned long>(ESP.getFreeHeap()),
                     static_cast<unsigned long>(ESP.getMinFreeHeap()),
                     static_cast<unsigned long>(elapsed));
  for (size_t i = 0; i < kSensorCount; ++i) {
    const auto sensor = ble_central::sensor_stats(i);
    storage::log_event("# sensor: %s packets=%lu reconnects=%lu", kSensors[i].label,
                       static_cast<unsigned long>(sensor.packets),
                       static_cast<unsigned long>(sensor.reconnects));
    storage::log_event("# link: %s disconnects=%lu reason=%d max_gap_ms=%lu", kSensors[i].label,
                       (unsigned long)sensor.disconnects, sensor.last_reason,
                       (unsigned long)sensor.max_gap_ms);
    storage::log_event("# attempts: %s connect=%lu subscribe=%lu early=%lu", kSensors[i].label,
                       (unsigned long)sensor.connect_failures,
                       (unsigned long)sensor.subscribe_failures, (unsigned long)sensor.early);
  }
}

// После setup() только эта задача пишет в Serial и на карту.
void writer_task(void*) {
  for (;;) {
    Sample s;
    if (xQueueReceive(g_samples, &s, pdMS_TO_TICKS(20)) == pdTRUE) {
      write_sample(s);
    }
    // Не ждём опустошения очереди для сброса файла.
    report_stats();
    storage::poll();
#ifdef HR_DISPLAY
    dashboard::status(g_parse_errors, storage::stats());
#endif
  }
}

bool g_ready = false;

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(1500);  // время открыть монитор порта
  Serial.println("# hr-logger-esp32");
  Serial.printf("# Flash: %u bytes\n", ESP.getFlashChipSize());
  const uint32_t psram_size = ESP.getPsramSize();
  if (psram_size > 0) {
    Serial.printf("# PSRAM: %u bytes total, %u bytes free\n",
                  psram_size, ESP.getFreePsram());
  } else {
    Serial.println("# PSRAM unavailable");
  }

  g_utc_at_boot_ms = wallclock::sync_utc_at_boot_ms();
#ifdef HR_DISPLAY
  // Keep the touch controller deselected while the logger is running.
  pinMode(1, OUTPUT);
  digitalWrite(1, HIGH);
#endif
  storage::begin();

  g_samples = xQueueCreate(256, sizeof(Sample));
  g_session_start_us = esp_timer_get_time();
#ifdef HR_DISPLAY
  dashboard::status(0, storage::stats());
  dashboard::begin(g_session_start_us);
#endif
  if (g_samples == nullptr) {
#ifdef HR_DISPLAY
    dashboard::startup(hrlog::Startup::QueueError);
#endif
    Serial.println("# fatal: sample queue allocation failed");
    return;
  }
  if (xTaskCreate(writer_task, "hr_writer", 8192, nullptr, 1, nullptr) != pdPASS) {
#ifdef HR_DISPLAY
    dashboard::startup(hrlog::Startup::WriterError);
#endif
    Serial.println("# fatal: writer task allocation failed");
    return;
  }
  g_ready = ble_central::begin(g_samples);
#ifdef HR_DISPLAY
  dashboard::startup(g_ready ? hrlog::Startup::Ready : hrlog::Startup::BleError);
#endif
  if (!g_ready) storage::log_event("# fatal: BLE init failed");
}

void loop() {
  if (g_ready) ble_central::poll();
  delay(20);
}
