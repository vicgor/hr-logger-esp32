#include <unity.h>
#include <recording_metrics.h>

void setUp() {}
void tearDown() {}

void queue_bounds() {
  hrlog::QueueMetrics q{256};
  TEST_ASSERT_EQUAL_UINT32(256, q.min_free());
  q.observe(18); q.observe(2); q.observe(257);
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

int main() {
  UNITY_BEGIN();
  RUN_TEST(queue_bounds);
  RUN_TEST(independent_stages);
  RUN_TEST(long_session);
  return UNITY_END();
}
