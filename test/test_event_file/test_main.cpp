#include <unity.h>
#include <cstdio>
#include <cstring>
#include "event_file.h"
#include "event_probe.h"

using namespace hrlog;
void setUp() {}
void tearDown() {}

namespace {
void paired_names() {
  char hr[16], events[20];
  TEST_ASSERT_TRUE(next_session_pair(hr, events, [](const char* path) {
    return !strcmp(path, "/events_0001.csv") || !strcmp(path, "/hr_0002.csv");
  }));
  TEST_ASSERT_EQUAL_STRING("/hr_0003.csv", hr);
  TEST_ASSERT_EQUAL_STRING("/events_0003.csv", events);
  TEST_ASSERT_FALSE(next_session_pair(hr, events, [](const char*) { return true; }));
  TEST_ASSERT_TRUE(!*hr && !*events);
}

void event_times() {
  char buf[96];
  EventRequest r{EventKind::Walk, 2000, 7, 9};
  TEST_ASSERT_TRUE(format_event(r, 1000123, 0, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("0.9998,,WALK,7\n", buf);
  TEST_ASSERT_TRUE(format_event(r, 1000000, 1704067200000LL, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("1.0000,2024-01-01T00:00:02.000+00:00,WALK,7\n", buf);
  TEST_ASSERT_FALSE(format_event(r, 0, 0, buf, 5));
  TEST_ASSERT_FALSE(format_event(r, 2000001, 0, buf, sizeof(buf)));
  r.contact_ms = UINT64_MAX;
  TEST_ASSERT_FALSE(format_event(r, 0, 0, buf, sizeof(buf)));
}

void hundred_events() {
  FILE* file = std::tmpfile();
  TEST_ASSERT_NOT_NULL(file);
  EventModel model;
  EventWriter writer;
  EventRequest r{};
  auto write = [&](const char* row, size_t len) { return std::fwrite(row, 1, len, file); };
  int syncs = 0;
  auto sync = [&]() { ++syncs; return std::fflush(file) == 0; };
  TEST_ASSERT_EQUAL_INT(sizeof(kEventHeader) - 1, write(kEventHeader, sizeof(kEventHeader) - 1));
  for (int i = 1; i <= 100; ++i) {
    TEST_ASSERT_TRUE(model.begin(EventKind::Rest, i * 1000, r));
    const auto result = writer.append(r, 0, 0, write, sync);
    TEST_ASSERT_TRUE(result == EventResult::Synced);
    TEST_ASSERT_TRUE(model.finish(r.attempt, result));
    TEST_ASSERT_TRUE(writer.append(r, 0, 0, write, sync) == EventResult::Rejected);
  }
  TEST_ASSERT_TRUE(model.saved() == 100 && model.failed() == 0 && syncs == 100);
  std::rewind(file);
  char line[96], expected[96];
  TEST_ASSERT_EQUAL_STRING("t,wall_time,event,seq\n", std::fgets(line, sizeof(line), file));
  for (int i = 1; i <= 100; ++i) {
    std::snprintf(expected, sizeof(expected), "%d.0000,,REST,%d\n", i, i);
    TEST_ASSERT_EQUAL_STRING(expected, std::fgets(line, sizeof(line), file));
  }
  TEST_ASSERT_EQUAL_INT(EOF, std::fgetc(file));
  std::fclose(file);
}

void queue_full() {
  EventModel model;
  EventRequest r{};
  TEST_ASSERT_TRUE(model.begin(EventKind::Move, 100, r));
  TEST_ASSERT_FALSE(enqueue_event(model, r, false, [](const EventRequest&) { return false; }));
  TEST_ASSERT_TRUE(!model.pending() && model.failed() == 1 && model.saved() == 0);
  TEST_ASSERT_TRUE(model.begin(EventKind::Walk, 500, r));
  TEST_ASSERT_TRUE(r.seq == 1);
}

void repeated_submit() {
  EventModel model;
  EventRequest r{};
  TEST_ASSERT_TRUE(model.begin(EventKind::Move, 100, r));
  int sends = 0;
  auto send = [&](const EventRequest&) { ++sends; return true; };
  TEST_ASSERT_TRUE(enqueue_event(model, r, false, send));
  TEST_ASSERT_FALSE(enqueue_event(model, r, true, send));
  TEST_ASSERT_TRUE(sends == 1 && model.pending() && !model.failed());
  TEST_ASSERT_TRUE(model.finish(r.attempt, EventResult::Synced));
}

void probe_cycle() {
  EventProbe probe;
  EventReply reply{};
  int calls = 0;
  const char* names[] = {"REST", "MOVE", "WALK", "ADJUST", "ARTIFACT"};
  auto submit = [&](EventModel&, const EventRequest& r) {
    TEST_ASSERT_EQUAL_STRING(names[calls % 5], event_name(r.kind));
    ++calls;
    TEST_ASSERT_TRUE(r.seq == unsigned(calls));
    reply = {r.attempt, EventResult::Synced};
    return true;
  };
  auto receive = [&](EventReply& out) { out = reply; return true; };
  for (uint64_t t = 60000; t < 65000; t += 250) probe.poll(t, false, submit, receive);
  TEST_ASSERT_EQUAL_INT(0, calls);
  for (uint64_t t = 65000; t < 110000; t += 250) probe.poll(t, true, submit, receive);
  TEST_ASSERT_EQUAL_INT(100, calls);
  TEST_ASSERT_EQUAL_INT(100, probe.saved());
  TEST_ASSERT_EQUAL_STRING("SYNCED", probe.status());
}

void probe_delay_and_failure() {
  EventProbe probe;
  unsigned sent = 0;
  auto submit = [&](EventModel&, const EventRequest&) { ++sent; return true; };
  auto wait = [](EventReply&) { return false; };
  probe.poll(0, true, submit, wait);
  probe.poll(5000, true, submit, wait);
  probe.poll(7999, true, submit, wait);
  TEST_ASSERT_EQUAL_STRING("RUN", probe.status());
  probe.poll(8000, true, submit, wait);
  TEST_ASSERT_EQUAL_STRING("DELAYED", probe.status());
  probe.poll(9000, false, submit, [](EventReply& out) {
    out = {1, EventResult::Uncertain};
    return true;
  });
  probe.poll(12000, true, submit, wait);
  TEST_ASSERT_EQUAL_STRING("UNCERTAIN", probe.status());
  TEST_ASSERT_TRUE(probe.done() && !probe.saved() && sent == 1);
}

void write_failures() {
  for (int mode = 0; mode < 4; ++mode) {
    EventModel model;
    EventWriter writer;
    EventRequest r{};
    int writes = 0, syncs = 0;
    auto write = [&](const char*, size_t len) -> int {
      ++writes;
      if (mode == 3) return -1;
      return mode == 0 ? 0 : int(len) - (mode == 1);
    };
    auto sync = [&]() { ++syncs; return false; };
    TEST_ASSERT_TRUE(model.begin(EventKind::Adjust, 500, r));
    const auto result = writer.append(r, 0, 0, write, sync);
    TEST_ASSERT_TRUE(model.finish(r.attempt, result));
    TEST_ASSERT_TRUE(model.failed() == 1 && !model.saved());
    TEST_ASSERT_TRUE(model.blocked() == (mode != 0));
    TEST_ASSERT_EQUAL_INT(mode == 2 ? 1 : 0, syncs);
    if (mode != 0) {
      TEST_ASSERT_TRUE(writer.append(r, 0, 0, write, sync) == EventResult::Rejected);
      TEST_ASSERT_EQUAL_INT(1, writes);
    } else {
      TEST_ASSERT_TRUE(writer.append(r, 0, 0, [](const char*, size_t n) { return n; },
                                     [] { return true; }) == EventResult::Synced);
    }
  }
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(paired_names);
  RUN_TEST(event_times);
  RUN_TEST(hundred_events);
  RUN_TEST(queue_full);
  RUN_TEST(repeated_submit);
  RUN_TEST(probe_cycle);
  RUN_TEST(probe_delay_and_failure);
  RUN_TEST(write_failures);
  return UNITY_END();
}
