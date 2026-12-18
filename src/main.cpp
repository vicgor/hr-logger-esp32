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
#include "recording_metrics.h"
#ifdef HR_DISPLAY
#include "dashboard.h"
#endif

namespace {
QueueHandle_t g_samples = nullptr;
int64_t g_utc_at_boot_ms = 0;
int64_t g_session_start_us = 0;
uint32_t g_parse_errors = 0;
uint32_t g_partial_packets = 0;
uint32_t g_rr_dropped = 0;
uint32_t g_last_stats_ms = 0;
constexpr uint32_t kDepth = 256;
hrlog::QueueMetrics depth{kDepth};
hrlog::MaxDuration latency;
struct Pipeline {
  hrlog::StageMetrics received, sd;
  uint32_t invalid = 0;
};
Pipeline pipeline[kSensorCount]{};

void write_sample(const Sample& s) {
  auto& p = pipeline[s.slot];
  p.received.record(s.t_us);
  hrlog::HrmPacket pkt;
  if (!hrlog::parse_hrm(s.data, s.len, pkt, s.original_len)) {
    ++p.invalid;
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
      hrlog::wall_time_ms(s.t_us, g_utc_at_boot_ms), kSensors[s.slot].label, pkt, line, sizeof(line));
  const auto before = storage::stats().sd_rows;
  storage::write_line(line, n);
  // Full write, not necessarily synced.
  if (storage::stats().sd_rows != before) p.sd.record(s.t_us);
}

void report_stats() {
  const uint32_t now = millis();
  if (now - g_last_stats_ms < kStatsIntervalMs) return;
  g_last_stats_ms = now;
  const auto s = ble_central::stats();
  storage::log_event("# stats: queue_dropped=%lu truncated=%lu parse_errors=%lu", (unsigned long)s.queue_dropped, (unsigned long)s.truncated, (unsigned long)g_parse_errors);
  storage::log_event("# rr: dropped=%lu partial=%lu", (unsigned long)g_rr_dropped, (unsigned long)g_partial_packets);
  const auto& w = storage::stats();
  storage::log_event("# writer: rows=%lu format_errors=%lu", (unsigned long)w.rows, (unsigned long)w.format_errors);
  storage::log_event("# sd: rows=%lu errors=%lu", (unsigned long)w.sd_rows, (unsigned long)w.sd_errors);
  storage::log_event("# sync: rows=%lu errors=%lu", (unsigned long)w.sd_synced, (unsigned long)w.sync_errors);
  storage::log_event("# usb: rows=%lu short_writes=%lu offline=%lu", (unsigned long)w.usb_rows, (unsigned long)w.usb_short, (unsigned long)w.usb_offline);
  storage::log_event("# heap: free=%lu min_free=%lu t_s=%lu", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(), (unsigned long)((esp_timer_get_time()-g_session_start_us)/1000000));
  for (size_t i = 0; i < kSensorCount; ++i) {
    const auto sensor = ble_central::sensor_stats(i);
    storage::log_event("# sensor: %s packets=%lu reconnects=%lu", kSensors[i].label, (unsigned long)sensor.packets, (unsigned long)sensor.reconnects);
    storage::log_event("# link: %s disconnects=%lu reason=%d max_gap_ms=%lu", kSensors[i].label, (unsigned long)sensor.disconnects, sensor.last_reason, (unsigned long)sensor.max_gap_ms);
    storage::log_event("# attempts: %s connect=%lu subscribe=%lu early=%lu", kSensors[i].label, (unsigned long)sensor.connect_failures, (unsigned long)sensor.subscribe_failures, (unsigned long)sensor.early);
  }
  storage::log_event("# queue: current=%u peak=%u min_free=%u capacity=%u", (unsigned)uxQueueMessagesWaiting(g_samples), (unsigned)depth.peak, (unsigned)depth.min_free(), (unsigned)kDepth);
  storage::log_event("# writer_diag: latency_max_us=%lld stack_min_free=%u", (long long)latency.us, (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  // Rotate one slot per report to limit pressure on the diagnostic queue.
  static size_t slot = 0;
  const auto& p = pipeline[slot];
  storage::log_event("# pipeline: slot=%u dequeued=%lu invalid=%lu sd=%lu", (unsigned)slot, (unsigned long)p.received.count, (unsigned long)p.invalid, (unsigned long)p.sd.count);
  storage::log_event("# gaps: slot=%u dequeued_ms=%lld sd_ms=%lld", (unsigned)slot, (long long)(p.received.gap.us/1000), (long long)(p.sd.gap.us/1000));
  slot = (slot + 1) % kSensorCount;
}

void writer_task(void*) {
  for (;;) {
    Sample s;
    depth.observe(uxQueueMessagesWaiting(g_samples));
    if (xQueueReceive(g_samples, &s, pdMS_TO_TICKS(20)) == pdTRUE) {
      latency.observe(s.t_us, esp_timer_get_time());
      depth.observe(1);
      write_sample(s);
    }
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
  delay(1500);
  Serial.println("# hr-logger-esp32");
  Serial.printf("# Flash: %u bytes\n", ESP.getFlashChipSize());
  const uint32_t psram_size = ESP.getPsramSize();
  if (psram_size > 0) {
    Serial.printf("# PSRAM: %u bytes total, %u bytes free\n", psram_size, ESP.getFreePsram());
  } else {
    Serial.println("# PSRAM unavailable");
  }
  g_utc_at_boot_ms = wallclock::sync_utc_at_boot_ms();
#ifdef HR_DISPLAY
  pinMode(1, OUTPUT);
  digitalWrite(1, HIGH);
#endif
  storage::begin();
  g_samples = xQueueCreate(kDepth, sizeof(Sample));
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
