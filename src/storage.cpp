#include "storage.h"

#include <Arduino.h>
#ifdef HR_DISPLAY
#include <atomic>
#endif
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

struct LogLine {
  char text[Report::line_size];
};

constexpr char kMount[] = "/sd";
int g_fd = -1;
#ifdef HR_DISPLAY
char event_name_sd[20]{};
int event_fd = -1;
QueueHandle_t event_requests = nullptr, event_replies = nullptr;
std::atomic<bool> events_ready{false};
bool awaiting_reply = false;
hrlog::EventWriter event_writer;
hrlog::EventIoError event_error;

void record_event_error(const char* stage, int error, size_t expected = 0, size_t actual = 0) {
  event_error = {stage, error, expected, actual};
  log_event("# events: stage=%s errno=%d", stage, error);
}

ssize_t write_event_data(const char* stage, const char* data, size_t len) {
  const auto n = ::write(event_fd, data, len);
  const int error = n < 0 ? errno : 0;
  if (n < 0 || size_t(n) != len)
    record_event_error(stage, error, len, n < 0 ? 0 : size_t(n));
  return n;
}

bool sync_event_data(const char* stage) {
  if (::fsync(event_fd) == 0) return true;
  const int error = errno;
  record_event_error(stage, error);
  return false;
}

SPIClass sd_bus(HSPI);  // FSPI belongs to TFT_eSPI.
#else
SPIClass& sd_bus = SPI;
#endif
using hrlog::SdState;
hrlog::RecordingStats output;
hrlog::IoStats io;
Report report;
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
#ifdef HR_DISPLAY
  events_ready.store(false);
  if (event_fd >= 0) ::close(event_fd);
  event_fd = -1;
#endif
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
  const int error = result < 0 ? errno : 0;
  io.synced(start, esp_timer_get_time(), error);
  output.sync_result(result == 0);
  g_last_flush_ms = now;
  if (!has_sd()) stop_sd("sync");
}

// Emit a complete CSV line in a single call per output.
int64_t write_raw(const char* line, size_t len, bool header = false) {
  if (!header && !output.accept(len)) return -1;
  int64_t completed = -1;
  static_assert(std::char_traits<char>::length(hrlog::kCsvHeader) < hrlog::kCsvCapacity);
  char buf[hrlog::kCsvCapacity];
  memcpy(buf, line, len);
  buf[len++] = '\n';
  const auto* bytes = reinterpret_cast<const uint8_t*>(buf);
  if (has_sd()) {
    const auto start = esp_timer_get_time();
    const auto count = ::write(g_fd, bytes, len);
    const int error = count < 0 ? errno : 0;
    completed = io.written(start, esp_timer_get_time(), count, len, error);
    output.sd_result(count < 0 ? 0 : size_t(count), len, header);
    if (!has_sd()) stop_sd("write");
    else sync_sd(header);
  }
  const bool online = static_cast<bool>(Serial);
  output.usb_result(online, online ? send_usb(bytes, len) : 0, len, header);
  return completed;
}

// At most one diagnostic per writer pass. Reserve room before removing a line.
void service_log() {
  LogLine msg;
  if (!Serial) {
    report.next = report.count;  // Do not replay a stale report on reconnect.
    if (g_log_queue) xQueueReceive(g_log_queue, &msg, 0);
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
      if (send_usb(reinterpret_cast<const uint8_t*>(msg.text), n) == size_t(n))
        g_log_dropped_reported = dropped;
    }
    return;
  }
  if (!hrlog::diagnostic_fits(room, sizeof(msg.text), usb.interrupted)) return;
  if (const char* line = report.pop()) {
    memcpy(msg.text, line, sizeof(msg.text));
  } else if (!g_log_queue || xQueueReceive(g_log_queue, &msg, 0) != pdTRUE) {
    return;
  }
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
    const auto exists = [](const char* path) { return SD.exists(path); };
#ifdef HR_DISPLAY
    const bool found = hrlog::next_session_pair(name, event_name_sd, exists);
#else
    const bool found = hrlog::next_session_path(name, exists);
#endif
    if (found) {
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

#ifdef HR_DISPLAY
const hrlog::EventIoError& events_io_error() { return event_error; }

void begin_events() {
  if (!has_sd()) return;
  event_requests = xQueueCreate(1, sizeof(hrlog::EventRequest));
  event_replies = xQueueCreate(1, sizeof(hrlog::EventReply));
  if (!event_requests || !event_replies) {
    if (event_requests) vQueueDelete(event_requests);
    if (event_replies) vQueueDelete(event_replies);
    event_requests = event_replies = nullptr;
    record_event_error("queue", 0);  // FreeRTOS queues do not report errno.
    return;
  }
  char path[sizeof(kMount) + sizeof(event_name_sd)];
  snprintf(path, sizeof(path), "%s%s", kMount, event_name_sd);
  errno = 0;
  event_fd = hrlog::create_session(path);
  if (event_fd < 0) {
    const int error = errno;
    record_event_error("open", error);
    return;
  }
  constexpr size_t len = sizeof(hrlog::kEventHeader) - 1;
  if (write_event_data("header_write", hrlog::kEventHeader, len) != ssize_t(len) ||
      !sync_event_data("header_sync")) {
    ::close(event_fd);
    event_fd = -1;
    return;
  }
  log_event("# events: %s", event_name_sd);
  events_ready.store(true);
}

bool events_available() { return events_ready.load(); }

// Only the UI task submits and receives. Keep one slot reserved for its reply.
bool submit_event(hrlog::EventModel& model, const hrlog::EventRequest& request) {
  return hrlog::enqueue_event(model, request, awaiting_reply, [](const hrlog::EventRequest& r) {
    if (!events_available()) return false;
    awaiting_reply = xQueueSend(event_requests, &r, 0) == pdTRUE;
    return awaiting_reply;
  });
}

bool receive_event(hrlog::EventReply& reply) {
  if (!awaiting_reply || xQueueReceive(event_replies, &reply, 0) != pdTRUE) return false;
  awaiting_reply = false;
  return true;
}

void service_events(int64_t start_us, int64_t utc_boot_ms) {
  hrlog::EventRequest request{};
  if (!event_requests || xQueueReceive(event_requests, &request, 0) != pdTRUE) return;
  hrlog::EventReply reply{request.attempt, hrlog::EventResult::Rejected};
  if (events_available()) {
    reply.result = event_writer.append(request, start_us, utc_boot_ms,
        [](const char* row, size_t len) { return write_event_data("write", row, len); },
        [] { return sync_event_data("sync"); });
    if (reply.result == hrlog::EventResult::Uncertain) {
      events_ready.store(false);
      ::close(event_fd);
      event_fd = -1;
    }
  }
  xQueueOverwrite(event_replies, &reply);
}
#endif

Report* begin_report() {
  return Serial && report.begin() ? &report : nullptr;
}

int64_t write_line(const char* line, size_t len) { return write_raw(line, len); }

void log_event(const char* fmt, ...) {
  if (g_log_queue == nullptr) return;
  LogLine msg;
  va_list args;
  va_start(args, fmt);
  const int count = vsnprintf(msg.text, sizeof(msg.text), fmt, args);
  va_end(args);
  if (count < 0 || static_cast<size_t>(count) >= sizeof(msg.text) ||
      xQueueSend(g_log_queue, &msg, 0) != pdTRUE) {
    // All producers share this counter.
    portENTER_CRITICAL(&g_log_mux);
    g_log_dropped = g_log_dropped + 1;
    portEXIT_CRITICAL(&g_log_mux);
  }
}

void poll() {
  sync_sd();
  service_log();
}

bool has_sd() { return output.sd == SdState::Active; }
const hrlog::RecordingStats& stats() { return output; }
const hrlog::IoStats& io_stats() { return io; }
}  // namespace storage
