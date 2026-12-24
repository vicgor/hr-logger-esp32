#pragma once
#include <stdint.h>
#include <cstdarg>
#include <cstdio>

namespace hrlog {
// Single owner per instance. Queue depth is sampled, not an exact high-water mark.
struct QueueMetrics {
  const uint32_t capacity;
  uint32_t peak = 0;
  void observe(uint32_t depth) {
    if (depth <= capacity && depth > peak) peak = depth;
  }
  uint32_t min_free() const { return capacity - peak; }
};

struct MaxDuration {
  int64_t us = 0;
  void observe(int64_t start, int64_t end) {
    if (start >= 0 && end >= start && end - start > us) us = end - start;
  }
};

// Feed only successful events for the selected stage and sensor.
struct StageMetrics {
  uint32_t count = 0;
  int64_t previous = -1;
  MaxDuration gap;
  void record(int64_t sample_us) {
    ++count;
    gap.observe(previous, sample_us);
    if (sample_us > previous) previous = sample_us;
  }
};

struct Pipeline {
  StageMetrics dequeued, sd;
  uint32_t invalid = 0;
};

// Writer-only. Timestamps are captured immediately after each syscall.
struct IoStats {
  MaxDuration write, sync, usb;
  int write_errno = 0, sync_errno = 0, close_errno = 0;
  size_t expected = 0, actual = 0;

  int64_t written(int64_t start, int64_t end, int count, size_t length, int error) {
    write.observe(start, end);
    if (count < 0) write_errno = error;
    else if (size_t(count) == length) return end;
    else {
      expected = length;
      actual = size_t(count);
    }
    return -1;
  }

  void synced(int64_t start, int64_t end, int error) {
    sync.observe(start, end);
    if (error) sync_errno = error;
  }
};

// Last event-file failure in this session. Stage names are string literals.
struct EventIoError {
  const char* stage = "";
  int error = 0;
  size_t expected = 0, actual = 0;
};

// One writer owns both ends. BLE events use a separate FreeRTOS queue.
// Seven legacy lines, five per sensor, three task/queue, four I/O and one event error line.
template <size_t Sensors>
struct Report {
  static constexpr size_t capacity = 7 + 5 * Sensors + 3 + 4 + 1;
  static constexpr size_t line_size = 96;
  char lines[capacity][line_size]{};
  size_t next = 0, count = 0;
  uint32_t skipped = 0, rejected = 0;

  bool begin() {
    if (next != count) {
      ++skipped;
      return false;
    }
    next = count = 0;
    return true;
  }

  void add(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
    if (count == capacity) {
      ++rejected;
      return;
    }
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(lines[count], sizeof(lines[count]), fmt, args);
    va_end(args);
    if (n < 0 || size_t(n) >= sizeof(lines[count])) ++rejected;
    else ++count;
  }

  const char* pop() { return next < count ? lines[next++] : nullptr; }

  void sensor(size_t slot, const Pipeline& p, uint32_t dropped) {
    add("# pipeline: slot=%u dequeued=%lu invalid=%lu sd=%lu drops=%lu",
        unsigned(slot), (unsigned long)p.dequeued.count, (unsigned long)p.invalid,
        (unsigned long)p.sd.count, (unsigned long)dropped);
    add("# gaps: slot=%u dequeued_ms=%lld sd_ms=%lld", unsigned(slot),
        (long long)(p.dequeued.gap.us / 1000), (long long)(p.sd.gap.us / 1000));
  }

  void events_io(const EventIoError& v) {
    if (v.stage[0])
      add("# events_io: stage=%s errno=%d expected=%llu actual=%llu",
          v.stage, v.error, static_cast<unsigned long long>(v.expected),
          static_cast<unsigned long long>(v.actual));
  }

  void io(const IoStats& v) {
    add("# io_sd: write_max_us=%lld sync_max_us=%lld",
        (long long)v.write.us, (long long)v.sync.us);
    add("# io_usb: write_max_us=%lld", (long long)v.usb.us);
    if (v.write_errno || v.sync_errno || v.close_errno)
      add("# io_errors: write_errno=%d sync_errno=%d close_errno=%d",
          v.write_errno, v.sync_errno, v.close_errno);
    if (v.expected) add("# io_short: expected=%zu actual=%zu", v.expected, v.actual);
  }
};
}  // namespace hrlog
