#include "storage.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstdarg>
#include <cstring>

#include "app_config.h"
#include "csv_row.h"
#include "session_path.h"

namespace storage {
namespace {

struct LogLine {
  char text[96];
};

File g_file;
#ifdef HR_DISPLAY
SPIClass sd_bus(HSPI);  // FSPI belongs to TFT_eSPI.
#else
SPIClass& sd_bus = SPI;
#endif
bool g_sd = false;
uint32_t g_last_flush_ms = 0;
QueueHandle_t g_log_queue = nullptr;
portMUX_TYPE g_log_mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t g_log_dropped = 0;
uint32_t g_log_dropped_reported = 0;

// Строка вместе с '\n' одним вызовом: в USB CDC и на карту
void write_raw(const char* line, size_t len) {
  char buf[256];
  if (len > sizeof(buf) - 1) len = sizeof(buf) - 1;
  memcpy(buf, line, len);
  buf[len++] = '\n';
  Serial.write(reinterpret_cast<const uint8_t*>(buf), len);
  if (!g_sd) return;
  if (g_file.write(reinterpret_cast<const uint8_t*>(buf), len) != len) {
    // Карта вынута или заполнена: дальше пишем только в USB и сообщаем об этом
    g_sd = false;
    g_file.close();
    log_event("# sd: write failed, logging to USB only");
  }
}

void drain_log() {
  if (g_log_queue == nullptr) return;
  LogLine msg;
  while (xQueueReceive(g_log_queue, &msg, 0) == pdTRUE) {
    const size_t len = strnlen(msg.text, sizeof(msg.text));
    // Служебные строки — только в USB, формат CSV на карте не меняется
    Serial.write(reinterpret_cast<const uint8_t*>(msg.text), len);
    Serial.write('\n');
  }
  portENTER_CRITICAL(&g_log_mux);
  const uint32_t dropped = g_log_dropped;
  portEXIT_CRITICAL(&g_log_mux);
  if (dropped != g_log_dropped_reported) {
    Serial.printf("# log: %lu messages dropped\n", static_cast<unsigned long>(dropped));
    g_log_dropped_reported = dropped;
  }
}

}  // namespace

void begin() {
  g_log_queue = xQueueCreate(32, sizeof(LogLine));
  if (!g_log_queue) Serial.println("# log: event queue unavailable");
  sd_bus.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
  if (SD.begin(kSdCs, sd_bus)) {
    char name[16];
    if (hrlog::next_session_path(name, [](const char* path) { return SD.exists(path); })) {
      // Append mode protects existing bytes even if a directory lookup failed.
      g_file = SD.open(name, FILE_APPEND);
      if (g_file && g_file.size() != 0) {
        g_file.close();
        log_event("# sd: nonempty session file, logging to USB only");
      } else {
        g_sd = static_cast<bool>(g_file);
        log_event("# sd: %s", g_sd ? name : "open failed");
      }
    } else {
      log_event("# sd: no free session name, logging to USB only");
    }
  } else {
    log_event("# sd: not found, logging to USB only");
  }
  drain_log();
  write_raw(hrlog::kCsvHeader, strlen(hrlog::kCsvHeader));
}

void write_line(const char* line, size_t len) { write_raw(line, len); }

void log_event(const char* fmt, ...) {
  if (g_log_queue == nullptr) return;
  LogLine msg;
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg.text, sizeof(msg.text), fmt, args);
  va_end(args);
  if (xQueueSend(g_log_queue, &msg, 0) != pdTRUE) {
    // Счётчик меняют все отправители сообщений.
    portENTER_CRITICAL(&g_log_mux);
    g_log_dropped = g_log_dropped + 1;
    portEXIT_CRITICAL(&g_log_mux);
  }
}

void poll() {
  drain_log();
  if (!g_sd) return;
  const uint32_t now = millis();
  if (now - g_last_flush_ms >= kFlushIntervalMs) {
    g_file.flush();
    g_last_flush_ms = now;
  }
}

bool has_sd() { return g_sd; }

}  // namespace storage
