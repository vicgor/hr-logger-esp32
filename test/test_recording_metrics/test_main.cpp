#include <unity.h>
#include <cerrno>
#include <climits>
#include <cstring>
#include "recording.h"
#include <recording_metrics.h>

void setUp() {}
void tearDown() {}

void queue_bounds() {
  hrlog::QueueMetrics q{256};
  TEST_ASSERT_EQUAL_UINT32(256, q.min_free());
  q.observe(18);
  q.observe(2);
  q.observe(257);
  TEST_ASSERT_EQUAL_UINT32(238, q.min_free());
  q.observe(256);
  TEST_ASSERT_EQUAL_UINT32(0, q.min_free());
}

void independent_stages() {
  hrlog::StageMetrics notify, sd;
  for (int i = 0; i <= 5; ++i) {
    notify.record(i * 1000000);
    if (i < 2 || i == 5) sd.record(i * 1000000);
  }
  TEST_ASSERT_EQUAL_UINT32(3, sd.count);
  TEST_ASSERT_TRUE(notify.gap.us == 1000000);
  TEST_ASSERT_TRUE(sd.gap.us == 4000000);
}

void long_session() {
  hrlog::MaxDuration m;
  m.observe(0, 5000000000LL);
  m.observe(9, 1);
  TEST_ASSERT_TRUE(m.us == 5000000000LL);
}

void independent_pipelines() {
  hrlog::Pipeline p[2]{};
  p[0].dequeued.record(1000);
  p[0].dequeued.record(4000);
  p[0].sd.record(2000);
  p[0].sd.record(9000);
  p[1].dequeued.record(5000);
  ++p[1].invalid;
  hrlog::Report<2> report;
  report.sensor(0, p[0], 3);
  report.sensor(1, p[1], 0);
  TEST_ASSERT_EQUAL_STRING("# pipeline: slot=0 dequeued=2 invalid=0 sd=2 drops=3", report.pop());
  TEST_ASSERT_EQUAL_STRING("# gaps: slot=0 dequeued_ms=3 sd_ms=7", report.pop());
  TEST_ASSERT_EQUAL_STRING("# pipeline: slot=1 dequeued=1 invalid=1 sd=0 drops=0", report.pop());
  TEST_ASSERT_EQUAL_STRING("# gaps: slot=1 dequeued_ms=0 sd_ms=0", report.pop());
}

void write_and_sync_failures() {
  hrlog::IoStats io;
  hrlog::RecordingStats output;
  output.sd = hrlog::SdState::Active;
  const auto completed = io.written(10, 45, 12, 12, 0);
  TEST_ASSERT_TRUE(completed == 45);
  output.sd_result(12, 12, false);
  io.synced(45, 105, EIO);
  output.sync_result(false);
  TEST_ASSERT_TRUE(output.sd == hrlog::SdState::WriteFailed);
  TEST_ASSERT_EQUAL_UINT32(1, output.sd_rows);
  TEST_ASSERT_EQUAL_UINT32(0, output.sd_synced);
  TEST_ASSERT_TRUE(io.write.us == 35 && io.sync.us == 60);
  TEST_ASSERT_EQUAL_INT(EIO, io.sync_errno);
  TEST_ASSERT_TRUE(io.written(200, 201, -1, 12, ENOSPC) == -1);
  TEST_ASSERT_EQUAL_INT(ENOSPC, io.write_errno);
  TEST_ASSERT_TRUE(io.expected == 0);
}

void short_write_diagnostics() {
  hrlog::IoStats io;
  TEST_ASSERT_TRUE(io.written(0, 4, 0, 9, 0) == -1);
  TEST_ASSERT_TRUE(io.expected == 9 && io.actual == 0);
  TEST_ASSERT_TRUE(io.written(10, 12, 4, 9, 0) == -1);
  io.close_errno = EIO;
  io.usb.observe(0, 5000000000LL);
  hrlog::Report<1> report;
  report.io(io);
  TEST_ASSERT_EQUAL_STRING("# io_sd: write_max_us=4 sync_max_us=0", report.pop());
  TEST_ASSERT_EQUAL_STRING("# io_usb: write_max_us=5000000000", report.pop());
  TEST_ASSERT_TRUE(strstr(report.pop(), "close_errno=") != nullptr);
  TEST_ASSERT_EQUAL_STRING("# io_short: expected=9 actual=4", report.pop());
}

void events_io_without_error() {
  hrlog::Report<1> report;
  report.events_io({});
  TEST_ASSERT_NULL(report.pop());
  TEST_ASSERT_TRUE(report.count == 0 && report.rejected == 0);
}

void events_io_repeated() {
  hrlog::Report<1> report;
  const hrlog::EventIoError error{"sync", 5};
  for (int i = 0; i < 2; ++i) {
    TEST_ASSERT_TRUE(report.begin());
    report.events_io(error);
    TEST_ASSERT_EQUAL_STRING("# events_io: stage=sync errno=5 expected=0 actual=0", report.pop());
    TEST_ASSERT_NULL(report.pop());
  }
  TEST_ASSERT_TRUE(report.begin());
  report.events_io({"write", 0, 32, 7});
  TEST_ASSERT_EQUAL_STRING("# events_io: stage=write errno=0 expected=32 actual=7", report.pop());
}

void events_io_line_limit() {
  hrlog::Report<5> report;
  const int limits[] = {INT_MIN, INT_MAX};
  for (int error : limits) {
    char expected[128];
    const int n = std::snprintf(expected, sizeof(expected),
        "# events_io: stage=header_write errno=%d expected=999 actual=998", error);
    TEST_ASSERT_TRUE(n > 0 && size_t(n) < report.line_size);
    report.events_io({"header_write", error, 999, 998});
    TEST_ASSERT_EQUAL_UINT32(0, report.rejected);
    TEST_ASSERT_EQUAL_STRING(expected, report.pop());
  }
}

void full_report_and_backpressure() {
  hrlog::Report<5> report;
  TEST_ASSERT_TRUE(report.begin());
  for (int i = 0; i < 7; ++i) report.add("legacy %d", i);
  hrlog::Pipeline p;
  p.dequeued.count = p.invalid = p.sd.count = UINT32_MAX;
  for (int slot = 0; slot < 5; ++slot) {
    for (int j = 0; j < 3; ++j) report.add("sensor %d", slot);
    report.sensor(slot, p, UINT32_MAX);
  }
  for (int i = 0; i < 3; ++i) report.add("task %d", i);
  hrlog::IoStats io;
  io.close_errno = EIO;
  io.expected = 256;
  report.io(io);
  report.events_io({"header_write", INT_MIN, 999, 998});
  TEST_ASSERT_TRUE(report.count == report.capacity && report.rejected == 0);
  report.add("overflow");
  TEST_ASSERT_EQUAL_UINT32(1, report.rejected);
  TEST_ASSERT_FALSE(report.begin());
  TEST_ASSERT_EQUAL_UINT32(1, report.skipped);
  TEST_ASSERT_EQUAL_STRING("legacy 0", report.pop());
  for (size_t i = 1; i < report.capacity; ++i) TEST_ASSERT_NOT_NULL(report.pop());
  TEST_ASSERT_NULL(report.pop());
  TEST_ASSERT_TRUE(report.begin());
  report.add("%0100d", 1);
  TEST_ASSERT_EQUAL_UINT32(2, report.rejected);
  TEST_ASSERT_NULL(report.pop());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(queue_bounds);
  RUN_TEST(independent_stages);
  RUN_TEST(long_session);
  RUN_TEST(independent_pipelines);
  RUN_TEST(write_and_sync_failures);
  RUN_TEST(short_write_diagnostics);
  RUN_TEST(events_io_without_error);
  RUN_TEST(events_io_repeated);
  RUN_TEST(events_io_line_limit);
  RUN_TEST(full_report_and_backpressure);
  return UNITY_END();
}
