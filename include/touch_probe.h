#pragma once
#include <stdint.h>

namespace xpt2046 {
struct Probe {
  static constexpr uint32_t kSlowGapUs = 40000, kSlowReadUs = 1000;
  uint32_t samples = 0, edges = 0, max_us = 0, max_gap_us = 0;
  uint32_t slow_reads = 0, slow_polls = 0, slow_edges = 0;
  uint32_t previous = 0;
  bool down = false, started = false;

  void observe(uint32_t start, uint32_t duration, bool contact) {
    if (started) {
      const uint32_t gap = start - previous;  // Unsigned delta across micros() wrap.
      if (gap > max_gap_us) max_gap_us = gap;
      if (gap > kSlowGapUs) ++slow_polls;
    }
    started = true;
    previous = start;
    ++samples;
    if (duration > max_us) max_us = duration;
    const bool slow = duration > kSlowReadUs;
    if (slow) ++slow_reads;
    if (contact && !down) {
      ++edges;
      if (slow) ++slow_edges;
    }
    down = contact;
  }

  template <class Log>
  void report(Log log) const {
    log("# touch: samples=%lu edges=%lu max_us=%lu down=%d slow_edges=%lu",
        (unsigned long)samples, (unsigned long)edges, (unsigned long)max_us,
        int(down), (unsigned long)slow_edges);
    log("# touch_time: max_gap_us=%lu slow_polls=%lu slow_reads=%lu",
        (unsigned long)max_gap_us, (unsigned long)slow_polls, (unsigned long)slow_reads);
  }
};
}  // namespace xpt2046
