#pragma once
#include <cstddef>
#include "recording.h"
#include "recording_metrics.h"

namespace storage {
// Writer-owned session maxima and last failures. USB includes diagnostics.
struct IoStats {
  hrlog::MaxDuration write, sync, usb;
  int write_errno = 0, sync_errno = 0, close_errno = 0;
  size_t expected = 0, actual = 0;  // Last short SD write only.
};
const IoStats& io_stats();  // Writer only.
void begin();
// Only hr_writer writes CSV after initialization.
void write_line(const char* line, size_t len);
// Nonblocking diagnostics from any task.
void log_event(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void poll();
bool has_sd();
const hrlog::RecordingStats& stats();  // Writer only.
}  // namespace storage
