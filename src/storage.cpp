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

namespace storage {
namespace {

struct LogLine {
  char text[96];
};

File g_file;
bool g_sd = false;
uint32_t g_last_flush_ms = 0;
QueueHandle_t g_log_queue = nullptr;
portMUX_TYPE g_log_mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t g_log_dropped = 0;
uint32_t g_log_dropped_reported = 0;

// Первое свободное имя /hr_0001.csv … /hr_9999.csv
String next_file_name() {
  char name[16];
  for (int i = 1; i < 10000; ++i) {
    snprintf(name, sizeof(name), "/hr_%04d.csv", i);
    if (!SD.exists(name)) return String(name);
  }
  return String("/hr_last.csv");
}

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
  const uint32_t dropped = g_log_dropped;
  if (dropped != g_log_dropped_reported) {
    Serial.printf("# log: %lu messages dropped\n", static_cast<unsigned long>(dropped));
    g_log_dropped_reported = dropped;
  }
}

}  // namespace

void begin() {
  g_log_queue = xQueueCreate(32, sizeof(LogLine));
  SPI.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
  if (SD.begin(kSdCs)) {
    const String name = next_file_name();
    g_file = SD.open(name, FILE_WRITE);
    g_sd = static_cast<bool>(g_file);
    log_event("# sd: %s", g_sd ? name.c_str() : "open failed");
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
    // Счётчик меняют и задача BLE, и loop()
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
