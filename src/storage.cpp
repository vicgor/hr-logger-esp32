#include "storage.h"
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <cerrno>
#include <cstdarg>
#include <cstring>
#include <string>
#include "app_config.h"
#include "csv_row.h"
#include "session_path.h"
#include "session_file.h"

namespace storage {
namespace {
struct LogLine { char text[96]; };
constexpr char kMount[] = "/sd";
int g_fd = -1;
#ifdef HR_DISPLAY
SPIClass sd_bus(HSPI);  // FSPI belongs to TFT_eSPI.
#else
SPIClass& sd_bus = SPI;
#endif
using hrlog::SdState;
hrlog::RecordingStats output;
IoStats io;
uint32_t g_last_flush_ms = 0;
QueueHandle_t g_log_queue = nullptr;
portMUX_TYPE g_log_mux = portMUX_INITIALIZER_UNLOCKED;
uint32_t g_log_dropped = 0;
uint32_t g_log_dropped_reported = 0;
hrlog::LineWriter usb;

size_t send_usb(const uint8_t* bytes, size_t length) {
  return usb.send(bytes, length, [](const uint8_t* data, size_t len) {
    const auto start = esp_timer_get_time();
    const auto n = Serial.write(data, len);
    io.usb.observe(start, esp_timer_get_time());
    return n;
  });
}

void stop_sd(const char* operation) {
  if (::close(g_fd) < 0) io.close_errno = errno;
  g_fd = -1;
  log_event("# sd: %s failed, logging to USB only", operation);
}

void sync_sd(bool header = false) {
  if (!has_sd()) return;
  const uint32_t now = millis();
  if (!header && (output.sd_rows == output.sd_synced ||
                  now - g_last_flush_ms < kFlushIntervalMs)) return;
  const auto start = esp_timer_get_time();
  const int result = ::fsync(g_fd);
  if (result < 0) io.sync_errno = errno;
  io.sync.observe(start, esp_timer_get_time());
  output.sync_result(result == 0);
  g_last_flush_ms = now;
  if (!has_sd()) stop_sd("sync");
}

void write_raw(const char* line, size_t len, bool header = false) {
  if (!header && !output.accept(len)) return;
  static_assert(std::char_traits<char>::length(hrlog::kCsvHeader) < hrlog::kCsvCapacity);
  char buf[hrlog::kCsvCapacity];
  memcpy(buf, line, len);
  buf[len++] = '\n';
  const auto* bytes = reinterpret_cast<const uint8_t*>(buf);
  if (has_sd()) {
    const auto start = esp_timer_get_time();
    const auto count = ::write(g_fd, bytes, len);
    if (count < 0) io.write_errno = errno;
    io.write.observe(start, esp_timer_get_time());
    if (count >= 0 && size_t(count) < len) {
      io.expected = len;
      io.actual = size_t(count);
    }
    output.sd_result(count < 0 ? 0 : size_t(count), len, header);
    if (!has_sd()) stop_sd("write");
    else sync_sd(header);
  }
  const bool online = static_cast<bool>(Serial);
  output.usb_result(online, online ? send_usb(bytes, len) : 0, len, header);
}

void report_io() {
  static uint32_t last = 0;
  const uint32_t now = millis();
  if (now - last < kStatsIntervalMs) return;
  last = now;
  if (!Serial) return;
  log_event("# io_sd: write_max_us=%lld sync_max_us=%lld",
            (long long)io.write.us, (long long)io.sync.us);
  log_event("# io_usb: write_max_us=%lld", (long long)io.usb.us);
  if (io.write_errno || io.sync_errno || io.close_errno)
    log_event("# io_errors: write_errno=%d sync_errno=%d close_errno=%d",
              io.write_errno, io.sync_errno, io.close_errno);
  if (io.expected)
    log_event("# io_short: expected=%zu actual=%zu", io.expected, io.actual);
}

// One diagnostic per writer pass.
void service_log() {
  if (!g_log_queue) return;
  LogLine msg;
  if (!Serial) {
    xQueueReceive(g_log_queue, &msg, 0);
    return;
  }
  const int room = Serial.availableForWrite();
  portENTER_CRITICAL(&g_log_mux);
  const uint32_t dropped = g_log_dropped;
  portEXIT_CRITICAL(&g_log_mux);
  static uint32_t last_report = 0;
  const uint32_t now = millis();
  if (dropped != g_log_dropped_reported && now - last_report >= 1000) {
    const int n = snprintf(msg.text, sizeof(msg.text), "# log: %lu messages dropped\n",
                           static_cast<unsigned long>(dropped));
    if (n > 0 && size_t(n) < sizeof(msg.text) &&
        hrlog::diagnostic_fits(room, n, usb.interrupted)) {
      last_report = now;
      g_log_dropped_reported = dropped;
      send_usb(reinterpret_cast<const uint8_t*>(msg.text), n);
    }
    return;
  }
  if (!hrlog::diagnostic_fits(room, sizeof(msg.text), usb.interrupted)) return;
  if (xQueueReceive(g_log_queue, &msg, 0) != pdTRUE) return;
  const size_t len = strnlen(msg.text, sizeof(msg.text));
  if (len < sizeof(msg.text)) {
    msg.text[len] = '\n';
    if (send_usb(reinterpret_cast<const uint8_t*>(msg.text), len + 1) == len + 1) return;
  }
  portENTER_CRITICAL(&g_log_mux);
  ++g_log_dropped;
  portEXIT_CRITICAL(&g_log_mux);
}
}  // namespace

void begin() {
  g_log_queue = xQueueCreate(32, sizeof(LogLine));
  if (!g_log_queue) Serial.println("# log: event queue unavailable");
  sd_bus.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
  if (SD.begin(kSdCs, sd_bus, 4000000, kMount)) {
    output.sd = SdState::OpenFailed;
    char name[16];
    if (hrlog::next_session_path(name, [](const char* path) { return SD.exists(path); })) {
      char path[sizeof(kMount) + sizeof(name)];
      const int n = snprintf(path, sizeof(path), "%s%s", kMount, name);
      if (n > 0 && size_t(n) < sizeof(path)) g_fd = hrlog::create_session(path);
      if (g_fd >= 0) output.sd = SdState::Active;
      log_event("# sd: %s", has_sd() ? name : "open failed");
    } else {
      log_event("# sd: no free session name, logging to USB only");
    }
  } else {
    log_event("# sd: not found, logging to USB only");
  }
  write_raw(hrlog::kCsvHeader, strlen(hrlog::kCsvHeader), true);
  service_log();
}

void write_line(const char* line, size_t len) { write_raw(line, len); }

void log_event(const char* fmt, ...) {
  if (g_log_queue == nullptr) return;
  LogLine msg;
  va_list args;
  va_start(args, fmt);
  const int count = vsnprintf(msg.text, sizeof(msg.text), fmt, args);
  va_end(args);
  if (count < 0 || static_cast<size_t>(count) >= sizeof(msg.text) ||
      xQueueSend(g_log_queue, &msg, 0) != pdTRUE) {
    portENTER_CRITICAL(&g_log_mux);
    g_log_dropped = g_log_dropped + 1;
    portEXIT_CRITICAL(&g_log_mux);
  }
}

void poll() {
  sync_sd();
  report_io();
  service_log();
}

bool has_sd() { return output.sd == SdState::Active; }
const hrlog::RecordingStats& stats() { return output; }
const IoStats& io_stats() { return io; }
}  // namespace storage
