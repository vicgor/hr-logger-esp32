// hr-logger-esp32: одновременная запись ЧСС и RR с нескольких BLE-датчиков.
// Формат вывода совпадает с `hr-compare record`.
#include <Arduino.h>
#include <esp_timer.h>

#include "app_config.h"
#include "ble_central.h"
#include "csv_row.h"
#include "hrm.h"
#include "sample.h"
#include "storage.h"
#include "wallclock.h"

namespace {

QueueHandle_t g_samples = nullptr;
int64_t g_utc_at_boot_ms = 0;
int64_t g_session_start_us = 0;
uint32_t g_parse_errors = 0;  // пакеты короче минимального для 0x2A37
uint32_t g_last_stats_ms = 0;

void write_sample(const Sample& s) {
  hrlog::HrmPacket pkt;
  if (!hrlog::parse_hrm(s.data, s.len, pkt)) {
    ++g_parse_errors;
    return;
  }
  char line[192];
  const size_t n = hrlog::format_csv_row(s.t_us - g_session_start_us,
                                         hrlog::wall_time_ms(s.t_us, g_utc_at_boot_ms),
                                         kSensors[s.slot].label, pkt, line, sizeof(line));
  if (n > 0) storage::write_line(line, n);
}

// Периодическая служебная строка: потери видны в длительной записи
void report_stats() {
  const uint32_t now = millis();
  if (now - g_last_stats_ms < kStatsIntervalMs) return;
  g_last_stats_ms = now;
  const ble_central::Stats s = ble_central::stats();
  storage::log_event("# stats: queue_dropped=%lu truncated=%lu parse_errors=%lu",
                     static_cast<unsigned long>(s.queue_dropped),
                     static_cast<unsigned long>(s.truncated),
                     static_cast<unsigned long>(g_parse_errors));
}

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
  storage::begin();

  g_samples = xQueueCreate(256, sizeof(Sample));
  g_session_start_us = esp_timer_get_time();
  ble_central::begin(g_samples);
}

void loop() {
  ble_central::poll();
  Sample s;
  // Разбираем пакеты, пока они приходят. 20 мс — ожидание каждого следующего
  // пакета, а не длительность прохода: цикл выходит, когда очередь пуста 20 мс
  while (xQueueReceive(g_samples, &s, pdMS_TO_TICKS(20)) == pdTRUE) {
    write_sample(s);
  }
  report_stats();
  storage::poll();
}
