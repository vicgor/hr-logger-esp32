// CSV goes to USB CDC and the optional SD card. After setup only hr_writer
// writes to Serial. Other tasks enqueue events to preserve CSV line boundaries.
#pragma once
#include <cstddef>
#include "app_config.h"
#include "recording.h"
#include "recording_metrics.h"

#ifdef HR_DISPLAY
#include "event_file.h"
#endif

namespace storage {
#ifdef HR_DISPLAY
// Writer task only.
const hrlog::EventIoError& events_io_error();
void begin_events();
void service_events(int64_t start_us, int64_t utc_boot_ms);
// UI task only. Submit once after a successful begin(). Failure settles the attempt.
bool events_available();
bool submit_event(hrlog::EventModel& model, const hrlog::EventRequest& request);
bool receive_event(hrlog::EventReply& reply);
#endif

// Only hr_writer produces and drains periodic reports.
using Report = hrlog::Report<kSensorCount>;
Report* begin_report();
const hrlog::IoStats& io_stats();

void begin();
// Only hr_writer writes CSV after initialization.
// Completion time of a full SD write in us, or -1. Durability requires fsync.
int64_t write_line(const char* line, size_t len);

// Nonblocking diagnostics from any task. Overflow is counted by the writer log.
void log_event(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void poll();  // Sync due writes and service at most one diagnostic.
bool has_sd();
const hrlog::RecordingStats& stats();  // Writer only.
}  // namespace storage
