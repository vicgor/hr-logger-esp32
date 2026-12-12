#include <unity.h>

#include <cstring>

#include "csv_row.h"
#include "hrm.h"

using namespace hrlog;

void setUp() {}
void tearDown() {}

static void test_hr8_without_rr() {
  const uint8_t data[] = {0x00, 72};
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_EQUAL_UINT16(72, p.hr);
  TEST_ASSERT_EQUAL_UINT8(0, p.rr_count);
  TEST_ASSERT_EQUAL_INT8(static_cast<int8_t>(Contact::Unknown), static_cast<int8_t>(p.contact));
}

static void test_hr16_contact_and_rr() {
  // флаги: 16 бит, контакт поддерживается и есть, RR; 1024 -> 1000 мс, 512 -> 500 мс
  const uint8_t data[] = {0x17, 0x2C, 0x01, 0x00, 0x04, 0x00, 0x02};
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_EQUAL_UINT16(300, p.hr);
  TEST_ASSERT_EQUAL_INT8(1, static_cast<int8_t>(p.contact));
  TEST_ASSERT_EQUAL_UINT8(2, p.rr_count);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, p.rr_ms[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 500.0f, p.rr_ms[1]);
}

static void test_energy_expended_skipped() {
  const uint8_t data[] = {0x18, 60, 0x10, 0x00, 0x00, 0x04};
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_EQUAL_UINT16(60, p.hr);
  TEST_ASSERT_EQUAL_UINT8(1, p.rr_count);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, p.rr_ms[0]);
}

static void test_contact_lost() {
  const uint8_t data[] = {0x04, 0};
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_EQUAL_INT8(0, static_cast<int8_t>(p.contact));
}

static void test_too_short() {
  const uint8_t one[] = {0x00};
  const uint8_t hr16[] = {0x01, 0x10};
  HrmPacket p;
  TEST_ASSERT_FALSE(parse_hrm(one, sizeof(one), p));
  TEST_ASSERT_FALSE(parse_hrm(hr16, sizeof(hr16), p));
}

static void test_iso_time() {
  char buf[40];
  // 2026-12-12T09:15:02.483Z
  TEST_ASSERT_GREATER_THAN(0, format_iso_utc(1797066902483LL, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("2026-12-12T09:15:02.483+00:00", buf);
  TEST_ASSERT_EQUAL(0, format_iso_utc(0, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("", buf);
}

static void test_csv_row_with_rr() {
  HrmPacket p;
  p.hr = 128;
  p.rr_ms[0] = 468.75f;
  p.rr_ms[1] = 470.7f;
  p.rr_count = 2;
  p.contact = Contact::Ok;
  char buf[160];
  TEST_ASSERT_GREATER_THAN(0, format_csv_row(12483400, 1797066902483LL, "h10", p, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("12.4834,2026-12-12T09:15:02.483+00:00,h10,128,468.8;470.7,1", buf);
}

static void test_csv_row_unsynced_no_rr() {
  HrmPacket p;
  p.hr = 126;
  char buf[160];
  TEST_ASSERT_GREATER_THAN(0, format_csv_row(500, 0, "scosche", p, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("0.0005,,scosche,126,,", buf);
}

static void test_csv_row_small_buffer() {
  HrmPacket p;
  p.hr = 60;
  char buf[8];
  TEST_ASSERT_EQUAL(0, format_csv_row(1000000, 0, "verity", p, buf, sizeof(buf)));
}

static void test_wall_time() {
  TEST_ASSERT_EQUAL_INT64(0, wall_time_ms(5000000, 0));
  TEST_ASSERT_EQUAL_INT64(1005000, wall_time_ms(5000000, 1000000));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_hr8_without_rr);
  RUN_TEST(test_hr16_contact_and_rr);
  RUN_TEST(test_energy_expended_skipped);
  RUN_TEST(test_contact_lost);
  RUN_TEST(test_too_short);
  RUN_TEST(test_iso_time);
  RUN_TEST(test_csv_row_with_rr);
  RUN_TEST(test_csv_row_unsynced_no_rr);
  RUN_TEST(test_csv_row_small_buffer);
  RUN_TEST(test_wall_time);
  return UNITY_END();
}
