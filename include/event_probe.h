#pragma once

#include "event_file.h"

namespace hrlog {

// Diagnostic profile only. The display task is the sole producer.
class EventProbe {
 public:
  static constexpr unsigned count = 100;
  static EventKind kind(unsigned index) {
    constexpr EventKind cycle[] = {EventKind::Rest, EventKind::Move, EventKind::Walk,
                                   EventKind::Adjust, EventKind::Artifact};
    return cycle[index % 5];
  }

  template <typename Submit, typename Receive>
  void poll(uint64_t ms, bool available, Submit submit, Receive receive) {
    if (done()) return;
    if (model_.pending()) {
      EventReply reply{};
      if (!receive(reply)) {
        delayed_ = ms - sent_ms_ >= 3000;
        return;
      }
      if (!model_.finish(reply.attempt, reply.result)) {
        failure_ = "BAD ACK";
        return;
      }
      delayed_ = false;
      if (reply.result != EventResult::Synced) {
        failure_ = reply.result == EventResult::Rejected ? "REJECTED" : "UNCERTAIN";
        return;
      }
      if (done()) return;
    }
    if (!started_) {
      started_ = true;
      start_ms_ = ms;
    }
    if (ms - start_ms_ < 5000) return;
    if (!available) {
      failure_ = "NO FILE";
      return;
    }
    EventRequest request{};
    if (!model_.begin(kind(saved()), ms, request) || !submit(model_, request)) {
      failure_ = "QUEUE";
      return;
    }
    sent_ms_ = ms;
  }

  unsigned saved() const { return static_cast<unsigned>(model_.saved()); }
  bool done() const { return failure_ || saved() == count; }
  const char* status() const {
    if (failure_) return failure_;
    if (saved() == count) return "SYNCED";
    if (delayed_) return "DELAYED";
    return model_.pending() ? "RUN" : "WAIT";
  }

 private:
  EventModel model_;
  uint64_t start_ms_ = 0, sent_ms_ = 0;
  bool started_ = false;
  bool delayed_ = false;
  const char* failure_ = nullptr;
};
}  // namespace hrlog
