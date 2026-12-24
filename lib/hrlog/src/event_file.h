#pragma once

#include <cinttypes>
#include <cstdio>
#include "csv_row.h"
#include "event_model.h"

namespace hrlog {

constexpr char kEventHeader[] = "t,wall_time,event,seq\n";

struct EventReply {
  uint64_t attempt = 0;
  EventResult result = EventResult::Uncertain;
};

template <typename Exists>
bool next_session_pair(char (&hr)[16], char (&events)[20], Exists exists) {
  for (int i = 1; i <= 9999; ++i) {
    std::snprintf(hr, sizeof(hr), "/hr_%04d.csv", i);
    std::snprintf(events, sizeof(events), "/events_%04d.csv", i);
    if (!exists(hr) && !exists(events)) return true;
  }
  hr[0] = events[0] = '\0';
  return false;
}

// A failed enqueue cannot produce a writer reply.
template <typename Send>
bool enqueue_event(EventModel& model, const EventRequest& request, bool awaiting_reply, Send send) {
  if (awaiting_reply) return false;  // A repeated submit must not settle a live request.
  if (send(request)) return true;
  model.finish(request.attempt, EventResult::Rejected);
  return false;
}

inline size_t format_event(const EventRequest& r, int64_t start_us, int64_t utc_boot_ms,
                           char* buf, size_t size) {
  const char* name = event_name(r.kind);
  if (!name || !buf || !size || !r.seq || start_us < 0 ||
      r.contact_ms > uint64_t(INT64_MAX / 1000)) return 0;
  const int64_t us = int64_t(r.contact_ms) * 1000;
  if (us < start_us) return 0;
  const int64_t t = (us - start_us) / 100;
  const int64_t utc = wall_time_ms(us, utc_boot_ms);
  char iso[40]{};
  if (utc && !format_iso_utc(utc, iso, sizeof(iso))) return 0;
  const int n = std::snprintf(buf, size, "%" PRId64 ".%04" PRId64 ",%s,%s,%" PRIu64 "\n",
                              t / 10000, t % 10000, iso, name, r.seq);
  return n > 0 && size_t(n) < size ? size_t(n) : 0;
}

// A short write may leave a partial row. Never append after an uncertain result.
class EventWriter {
 public:
  template <typename Write, typename Sync>
  EventResult append(const EventRequest& r, int64_t start_us, int64_t utc_boot_ms,
                     Write write, Sync sync) {
    if (blocked_ || r.seq != next_) return EventResult::Rejected;
    char row[96];
    const auto len = format_event(r, start_us, utc_boot_ms, row, sizeof(row));
    if (!len) return EventResult::Rejected;
    const auto n = write(row, len);
    if (n == 0) return EventResult::Rejected;  // Negative VFS errors give no byte count.
    if (size_t(n) != len || !sync()) {
      blocked_ = true;
      return EventResult::Uncertain;
    }
    ++next_;
    return EventResult::Synced;
  }

 private:
  uint64_t next_ = 1;
  bool blocked_ = false;
};
}  // namespace hrlog
