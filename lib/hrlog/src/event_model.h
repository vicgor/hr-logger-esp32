#pragma once

#include <cstdint>

namespace hrlog {

enum class EventKind : uint8_t { None, Rest, Move, Walk, Adjust, Artifact };
enum class EventResult : uint8_t { Synced, Rejected, Uncertain };

inline const char* event_name(EventKind kind) {
  switch (kind) {
    case EventKind::Rest: return "REST";
    case EventKind::Move: return "MOVE";
    case EventKind::Walk: return "WALK";
    case EventKind::Adjust: return "ADJUST";
    case EventKind::Artifact: return "ARTIFACT";
    case EventKind::None: return nullptr;
  }
  return nullptr;
}

struct EventRequest {
  EventKind kind;
  // First contact in esp_timer milliseconds since boot, not since session start.
  // Session time in microseconds = contact_ms * 1000 - session_start_us.
  uint64_t contact_ms;
  uint64_t seq;
  uint64_t attempt;
};

// One owner per session. Pass a copy of the request to the writer.
class EventModel {
 public:
  bool begin(EventKind kind, uint64_t contact_ms, EventRequest& request) {
    if (blocked_ || pending() || !event_name(kind)) return false;
    current_ = {kind, contact_ms, saved_ + 1, ++attempts_};
    request = current_;
    return true;
  }

  // Rejected guarantees no write. Partial writes and failed sync are uncertain.
  bool finish(uint64_t attempt, EventResult result) {
    if (!pending() || attempt != current_.attempt) return false;
    if (result == EventResult::Synced) {
      last_ = current_;
      ++saved_;
      const auto kind = current_.kind;
      if (kind == EventKind::Rest || kind == EventKind::Move || kind == EventKind::Walk)
        activity_ = kind;
    } else {
      ++failed_;
      blocked_ = result != EventResult::Rejected;
    }
    current_ = {};
    return true;
  }

  bool pending() const { return current_.kind != EventKind::None; }
  bool blocked() const { return blocked_; }
  uint64_t saved() const { return saved_; }
  uint64_t failed() const { return failed_; }
  EventKind activity() const { return activity_; }
  EventRequest last_saved() const { return last_; }

 private:
  EventRequest current_{}, last_{};
  EventKind activity_ = EventKind::None;
  uint64_t attempts_ = 0, saved_ = 0, failed_ = 0;
  bool blocked_ = false;
};

}  // namespace hrlog
