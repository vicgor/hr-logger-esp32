#include "storage.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>

#include "app_config.h"
#include "csv_row.h"

namespace storage {
namespace {

File g_file;
bool g_sd = false;
uint32_t g_last_flush_ms = 0;

// Первое свободное имя /hr_0001.csv … /hr_9999.csv
String next_file_name() {
  char name[16];
  for (int i = 1; i < 10000; ++i) {
    snprintf(name, sizeof(name), "/hr_%04d.csv", i);
    if (!SD.exists(name)) return String(name);
  }
  return String("/hr_last.csv");
}

}  // namespace

void begin() {
  SPI.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
  if (SD.begin(kSdCs)) {
    const String name = next_file_name();
    g_file = SD.open(name, FILE_WRITE);
    g_sd = static_cast<bool>(g_file);
    Serial.printf("# sd: %s\n", g_sd ? name.c_str() : "open failed");
  } else {
    Serial.println("# sd: not found, logging to USB only");
  }
  write_line(hrlog::kCsvHeader, strlen(hrlog::kCsvHeader));
}

void write_line(const char* line, size_t len) {
  Serial.write(reinterpret_cast<const uint8_t*>(line), len);
  Serial.write('\n');
  if (g_sd) {
    g_file.write(reinterpret_cast<const uint8_t*>(line), len);
    g_file.write('\n');
  }
}

void poll() {
  if (!g_sd) return;
  const uint32_t now = millis();
  if (now - g_last_flush_ms >= kFlushIntervalMs) {
    g_file.flush();
    g_last_flush_ms = now;
  }
}

bool has_sd() { return g_sd; }

}  // namespace storage
