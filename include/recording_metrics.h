#pragma once
#include <stdint.h>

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
}  // namespace hrlog
