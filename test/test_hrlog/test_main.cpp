#include <unity.h>

#include <cstdlib>
#include <cstring>

#include "csv_row.h"
#include "hrm.h"
#include "recording.h"
#include "display_model.h"
#include "sensors.h"
#include "retry.h"
#include "session_path.h"
#include "session_file.h"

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

static void test_energy_expended_truncated() {
  // Флаг Energy Expended есть, а байтов под него нет: пакет длиной 2–3 байта.
  // Разбор не выходит за границу буфера, пульс берётся, RR нет.
  HrmPacket p;
  const uint8_t ee_only[] = {0x08, 60};
  TEST_ASSERT_TRUE(parse_hrm(ee_only, sizeof(ee_only), p));
  TEST_ASSERT_EQUAL_UINT16(60, p.hr);
  TEST_ASSERT_EQUAL_UINT8(0, p.rr_count);

  const uint8_t ee_half[] = {0x08, 61, 0x10};
  TEST_ASSERT_TRUE(parse_hrm(ee_half, sizeof(ee_half), p));
  TEST_ASSERT_EQUAL_UINT16(61, p.hr);
  TEST_ASSERT_EQUAL_UINT8(0, p.rr_count);

  // То же с флагом RR: байты после пульса не принимаются за RR
  const uint8_t ee_rr[] = {0x18, 62, 0x10};
  TEST_ASSERT_TRUE(parse_hrm(ee_rr, sizeof(ee_rr), p));
  TEST_ASSERT_EQUAL_UINT16(62, p.hr);
  TEST_ASSERT_EQUAL_UINT8(0, p.rr_count);

  // Пульс 16 бит + Energy Expended без байтов: длина 3
  const uint8_t hr16_ee[] = {0x09, 0x2C, 0x01};
  TEST_ASSERT_TRUE(parse_hrm(hr16_ee, sizeof(hr16_ee), p));
  TEST_ASSERT_EQUAL_UINT16(300, p.hr);
  TEST_ASSERT_EQUAL_UINT8(0, p.rr_count);
}

static void test_rr_odd_tail_ignored() {
  // Один полный RR (1024 -> 1000 мс) и лишний байт: хвост отбрасывается
  const uint8_t data[] = {0x10, 60, 0x00, 0x04, 0x7F};
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_EQUAL_UINT8(1, p.rr_count);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, p.rr_ms[0]);

  // Только один байт RR: ни одного значения
  const uint8_t one_byte[] = {0x10, 60, 0x00};
  TEST_ASSERT_TRUE(parse_hrm(one_byte, sizeof(one_byte), p));
  TEST_ASSERT_EQUAL_UINT8(0, p.rr_count);
}

static void test_rr_more_than_max() {
  // 15 RR — столько помещается в Sample::data (32 байта) при пульсе 8 бит.
  // All complete intervals must survive serialization.
  constexpr size_t kRr = 15;
  uint8_t data[2 + 2 * kRr];
  data[0] = 0x10;
  data[1] = 70;
  for (size_t i = 0; i < kRr; ++i) {
    const uint16_t raw = static_cast<uint16_t>(1024 + 64 * i);  // 1000 мс + 62,5 мс * i
    data[2 + 2 * i] = static_cast<uint8_t>(raw & 0xFF);
    data[3 + 2 * i] = static_cast<uint8_t>(raw >> 8);
  }
  static_assert(sizeof(data) == 32, "пакет должен совпадать с Sample::data");
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_EQUAL_UINT8(kMaxRr, p.rr_count);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, p.rr_ms[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f + 62.5f * (kMaxRr - 1), p.rr_ms[kMaxRr - 1]);

  TEST_ASSERT_EQUAL(15, p.rr_count);
  TEST_ASSERT_FALSE(p.partial);
  char buf[kCsvCapacity];
  const size_t n = format_csv_row(359999999900LL, 1797066902483LL, "apple_watch", p, buf,
                                  sizeof(buf));
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_EQUAL_STRING(
      "359999.9999,2026-12-12T09:15:02.483+00:00,apple_watch,70,"
      "1000.0;1062.5;1125.0;1187.5;1250.0;1312.5;1375.0;1437.5;1500.0;1562.5;1625.0;1687.5;1750.0;1812.5;1875.0,",
      buf);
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

static void test_session_path_first_gap() {
  char path[16];
  TEST_ASSERT_TRUE(next_session_path(path, [](const char* p) {
    return std::strcmp(p, "/hr_0002.csv") != 0;
  }));
  TEST_ASSERT_EQUAL_STRING("/hr_0002.csv", path);
}

static void test_session_path_full() {
  char path[16];
  int checked = 0;
  TEST_ASSERT_FALSE(next_session_path(path, [&](const char*) {
    ++checked;
    return true;
  }));
  TEST_ASSERT_EQUAL_INT(9999, checked);
  TEST_ASSERT_EQUAL_STRING("", path);
}

static void test_payload_limits() {
  uint8_t data[36] = {0x10, 70};
  HrmPacket p;
  for (int n = 9; n <= 10; ++n) {
    TEST_ASSERT_TRUE(parse_hrm(data, 2 + 2 * n, p));
    TEST_ASSERT_EQUAL(n, p.rr_count);
    TEST_ASSERT_FALSE(p.partial);
  }
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  TEST_ASSERT_TRUE(p.partial);
  TEST_ASSERT_EQUAL(2, p.rr_dropped);
  data[0] = 0x11;
  data[1] = data[2] = 255;
  TEST_ASSERT_TRUE(parse_hrm(data, 31, p));
  TEST_ASSERT_EQUAL(65535, p.hr);
  TEST_ASSERT_EQUAL(14, p.rr_count);
  TEST_ASSERT_FALSE(p.partial);
  TEST_ASSERT_TRUE(parse_hrm(data, 32, p, 33));
  TEST_ASSERT_EQUAL(1, p.rr_dropped);
  data[0] = 0x19;
  data[7] = data[8] = 255;
  TEST_ASSERT_TRUE(parse_hrm(data, 9, p));
  TEST_ASSERT_EQUAL(2, p.rr_count);
  char line[kCsvCapacity];
  TEST_ASSERT_TRUE(format_csv_row(0, 0, "x", p, line, sizeof(line)));
  TEST_ASSERT_EQUAL_STRING("0.0000,,x,65535,0.0;63999.0,", line);
}

static void test_partial_fields() {
  const uint8_t data[][3] = {{8,60}, {16,60,0}, {24,62,16}, {16,60}};
  HrmPacket p;
  for (unsigned i = 0; i < 4; ++i) {
    TEST_ASSERT_TRUE(parse_hrm(data[i], i == 0 || i == 3 ? 2 : 3, p));
    TEST_ASSERT_TRUE(p.partial);
    TEST_ASSERT_EQUAL(0, p.rr_count);
    TEST_ASSERT_EQUAL(0, p.rr_dropped);
  }
}

static void test_csv_boundary() {
  HrmPacket p;
  p.hr = UINT16_MAX;
  p.contact = Contact::Ok;
  p.rr_count = kMaxRr;
  for (float& rr : p.rr_ms) rr = 65535 * 1000.0f / 1024;
  char buf[kCsvCapacity];
  auto format = [&](size_t n) {
    return format_csv_row(INT64_MAX, kMaxUtcMs, "abcdefghijklmno", p, buf, n);
  };
  const auto len = format(sizeof(buf));
  TEST_ASSERT_EQUAL(192, len);
  TEST_ASSERT_EQUAL(len, format(len + 1));
  TEST_ASSERT_EQUAL(0, format(len));
  ++p.rr_count;
  TEST_ASSERT_EQUAL(0, format(sizeof(buf)));
}

static void test_output_failures() {
  RecordingStats w;
  TEST_ASSERT_FALSE(w.accept(0));
  TEST_ASSERT_FALSE(w.accept(kCsvCapacity));
  TEST_ASSERT_EQUAL(2, w.format_errors);
  TEST_ASSERT_TRUE(w.accept(kCsvCapacity - 1));
  TEST_ASSERT_EQUAL(1, w.rows);
  w.sd = SdState::Active;
  w.sd_result(4, 4, true);
  TEST_ASSERT_EQUAL(0, w.sd_rows);
  w.sd_result(4, 4, false);
  w.usb_result(false, 0, 4, false);
  TEST_ASSERT_EQUAL(1, w.usb_offline);
  TEST_ASSERT_EQUAL(1, w.sd_rows);
  w.sd_result(3, 4, false);
  TEST_ASSERT_TRUE(w.sd == SdState::WriteFailed);
  TEST_ASSERT_EQUAL(1, w.sd_errors);
  TEST_ASSERT_EQUAL(1, w.sd_rows);
  w.usb_result(true, 3, 4, false);
  TEST_ASSERT_EQUAL(1, w.usb_short);
  TEST_ASSERT_EQUAL(0, w.usb_rows);
  w.usb_result(true, 4, 4, false);
  TEST_ASSERT_EQUAL(1, w.usb_rows);
}

static void test_sensor_config() {
  constexpr SensorSpec duplicate[] = {{"x","a",nullptr},{"x","b",nullptr}};
  constexpr SensorSpec missing[] = {{"x","",nullptr}};
  constexpr SensorSpec same[] = {{"a",nullptr,"aa:00:00:00:00:00"},
                                 {"b",nullptr,"AA:00:00:00:00:00"}};
  TEST_ASSERT_FALSE(valid_sensors(duplicate));
  TEST_ASSERT_FALSE(valid_sensors(missing));
  TEST_ASSERT_FALSE(valid_sensors(same));
  TEST_ASSERT_FALSE(valid_label(""));
  TEST_ASSERT_FALSE(valid_label("a,b"));
  TEST_ASSERT_FALSE(valid_label("a\nb"));
  TEST_ASSERT_FALSE(valid_label("1234567890123456"));
  TEST_ASSERT_TRUE(mac("bad") == kInvalidMac);
}

static void test_session_binding() {
  constexpr SensorSpec spec[] = {{"a","H",nullptr},{"b","H","00:00:00:00:00:02"}};
  static_assert(valid_sensors(spec));
  Bindings<2> bindings;
  bool free[] = {true,true};
  Peer first{1,0}, other{3,0};
  TEST_ASSERT_EQUAL(1, bindings.select(spec, {2,1}, "H", free));
  TEST_ASSERT_EQUAL(0, bindings.select(spec, first, "H1", free));
  bindings.subscribed(0, first, false);
  TEST_ASSERT_EQUAL(0, bindings.select(spec, other, "H2", free));
  bindings.subscribed(0, first, true);
  free[0] = false;
  TEST_ASSERT_EQUAL(-1, bindings.select(spec, first, "H", free));
  free[0] = true;
  TEST_ASSERT_EQUAL(0, bindings.select(spec, first, "", free));
  TEST_ASSERT_EQUAL(-1, bindings.select(spec, other, "H", free));
  TEST_ASSERT_EQUAL(-1, bindings.select(spec, {1,1}, "H", free));
  bindings.subscribed(1, {2,0}, true);
  TEST_ASSERT_EQUAL(-1, bindings.select(spec, {2,1}, "H", free));
  bindings = Bindings<2>{};
  TEST_ASSERT_EQUAL(0, bindings.select(spec, other, "H", free));
}

static void test_dashboard_fatal_error() {
  Recorder model;
  TEST_ASSERT_EQUAL_STRING("INIT", model.title());
  RecordingStats w;
  w.sd = SdState::Active;
  w.usb = UsbState::Active;
  model.update(w);
  model.startup = Startup::Ready;
  TEST_ASSERT_EQUAL_STRING("READY", model.title());
  w.sd_rows = 1;
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("REC", model.title());
  model.startup = Startup::WriterError;
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("ERR WRITER", model.title());
  model.startup = Startup::QueueError;
  TEST_ASSERT_EQUAL_STRING("ERR QUEUE", model.title());
  model.startup = Startup::BleError;
  TEST_ASSERT_EQUAL_STRING("ERR BLE", model.title());
}

static void test_dashboard_degraded() {
  Recorder model;
  model.startup = Startup::Ready;
  model.usb = UsbState::Active;
  TEST_ASSERT_EQUAL_STRING("WARN", model.title());
  TEST_ASSERT_EQUAL_STRING("USB only", model.output());
  model.sd = SdState::OpenFailed;
  TEST_ASSERT_EQUAL_STRING("SD OPEN ERR", model.output());
  model.sd = SdState::WriteFailed;
  TEST_ASSERT_EQUAL_STRING("SD ERROR", model.output());
  model.sd = SdState::Active;
  model.usb = UsbState::Offline;
  TEST_ASSERT_EQUAL_STRING("SD only", model.output());
  TEST_ASSERT_EQUAL_STRING("READY", model.title());
}

static void test_dashboard_freshness_and_reconnect() {
  Row r;
  HrmPacket p;
  p.hr = 60;
  TEST_ASSERT_EQUAL_STRING("OFF", r.label(1));
  r.connect(true, 10);
  TEST_ASSERT_EQUAL_STRING("WAIT", r.label(10));
  r.measure(11, p);
  TEST_ASSERT_EQUAL_STRING("LIVE", r.label(11));
  TEST_ASSERT_FALSE(r.show_rr(11));
  TEST_ASSERT_EQUAL_STRING("WAIT", r.label(3000012));
  p.hr = 0;
  r.measure(12, p);
  TEST_ASSERT_EQUAL_STRING("NO HR", r.label(12));
  r.connect(false, 13);
  r.connect(true, 15);
  r.measure(14, p);
  TEST_ASSERT_EQUAL_STRING("WAIT", r.label(16));
}

static void test_first_sample_after_subscription() {
  LinkState link;
  Row row;
  HrmPacket packet;
  packet.hr = 72;
  link.begin();
  row.connect(link.connecting(), 10);
  TEST_ASSERT_TRUE(link.confirm());
  row.measure(10, packet);
  TEST_ASSERT_EQUAL_STRING("LIVE", row.label(10));
  TEST_ASSERT_EQUAL(72, row.hr);
  link.cancel();
  link.begin();
  link.cancel();
  row.connect(link.connecting(), 20);
  TEST_ASSERT_FALSE(link.confirm());
  TEST_ASSERT_EQUAL_STRING("OFF", row.label(20));
}

static void test_dashboard_last_rr() {
  Row r;
  r.connect(true, 1);
  uint8_t data[32] = {16, 60};
  data[31] = 4;
  HrmPacket p;
  TEST_ASSERT_TRUE(parse_hrm(data, sizeof(data), p));
  r.measure(2, p);
  TEST_ASSERT_TRUE(r.show_rr(2));
  TEST_ASSERT_EQUAL(1000, r.rr);
  p.rr_count = 0;
  r.measure(3, p);
  TEST_ASSERT_TRUE(r.show_rr(3));
  TEST_ASSERT_FALSE(r.show_rr(3000003));
  p.rr_count = 1;
  r.measure(4, p);
  TEST_ASSERT_FALSE(r.show_rr(4));
  p.rr_ms[0] = 65535 * 1000.0f / 1024;
  r.measure(5, p);
  TEST_ASSERT_FALSE(r.show_rr(5));
}

static void test_backoff_long_uptime() {
  Retry r;
  int64_t now = UINT32_MAX - 1000;
  TEST_ASSERT_FALSE(r.waiting(now));
  r.update(now, false, 2000, 60000);
  TEST_ASSERT_TRUE(r.waiting(now + 1999));
  TEST_ASSERT_FALSE(r.waiting(now + 2000));
  for (int i = 0; i < 10; ++i) {
    now = r.until_ms;
    r.update(now, false, 2000, 60000);
  }
  TEST_ASSERT_EQUAL(60000, r.delay_ms);
  TEST_ASSERT_FALSE(r.waiting(now + UINT32_MAX));
  r.update(now, true, 2000, 60000);
  TEST_ASSERT_FALSE(r.waiting(now));
  TEST_ASSERT_EQUAL(0, r.delay_ms);
  TEST_ASSERT_EQUAL(0, gap_ms(0, 10000000));
  TEST_ASSERT_EQUAL(37550, gap_ms(1, 37550001));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, gap_ms(1, INT64_MAX));
}

static void test_usb_boundary_after_short_write() {
  LineWriter usb;
  uint8_t bytes[] = {'x','y','\n'};
  char received[8]{};
  size_t used = 0, limit = 1;
  auto write = [&](const uint8_t* data, size_t n) {
    if (n > limit) n = limit;
    memcpy(received + used, data, n);
    used += n;
    return n;
  };
  TEST_ASSERT_EQUAL(1, usb.send(bytes, 3, write));
  limit = 0;
  TEST_ASSERT_EQUAL(0, usb.send(bytes, 3, write));
  TEST_ASSERT_TRUE(usb.interrupted);
  limit = 3;
  TEST_ASSERT_EQUAL(3, usb.send(bytes, 3, write));
  TEST_ASSERT_EQUAL_STRING("x\nxy\n", received);
  TEST_ASSERT_FALSE(usb.interrupted);
}

static void test_disconnect_during_subscription() {
  LinkState link;
  link.begin();
  link.cancel();
  TEST_ASSERT_FALSE(link.confirm());
  TEST_ASSERT_FALSE(link.active());
  link.begin();
  TEST_ASSERT_TRUE(link.confirm());
  TEST_ASSERT_TRUE(link.active());
  link.cancel();
  TEST_ASSERT_FALSE(link.active());
}

static void test_duplicate_peer_reserved() {
  const uint8_t bytes[6] = {2,0,0,0,0,0};
  TEST_ASSERT_TRUE(address_from_le(bytes) == mac("00:00:00:00:00:02"));
  constexpr SensorSpec spec[] = {{"a","H",nullptr},{"b","H",nullptr}};
  Bindings<2> bindings;
  bool free[] = {false,true};
  bindings.subscribed(0, {1,0}, true);
  TEST_ASSERT_EQUAL(-1, bindings.select(spec, {1,0}, "H", free));
  TEST_ASSERT_EQUAL(1, bindings.select(spec, {2,0}, "H", free));
}

static void test_sync_failure_preserves_checkpoint() {
  RecordingStats w;
  w.sd = SdState::Active;
  w.sd_result(12, 12, true);
  w.sync_result(true);
  TEST_ASSERT_EQUAL(0, w.sd_synced);
  w.sd_result(12, 12, false);
  w.sync_result(true);
  w.sd_result(10, 10, false);
  w.sync_result(false);
  TEST_ASSERT_EQUAL(2, w.sd_rows);
  TEST_ASSERT_EQUAL(1, w.sd_synced);
  TEST_ASSERT_EQUAL(1, w.sd_errors);
  TEST_ASSERT_EQUAL(1, w.sync_errors);
  TEST_ASSERT_TRUE(w.sd == SdState::WriteFailed);
  w.usb_result(true, 10, 10, false);
  TEST_ASSERT_EQUAL(1, w.usb_rows);
  Recorder model;
  model.startup = Startup::Ready;
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("WARN", model.title());
  TEST_ASSERT_EQUAL_STRING("SD ERROR", model.output());
}

static void test_reject_existing_session() {
  char path[] = "hrlog-test-XXXXXX";
  const int fd = ::mkstemp(path);
  TEST_ASSERT_TRUE(fd >= 0);
  const int empty = create_session(path);
  if (empty >= 0) ::close(empty);
  constexpr char data[] = "t,device\n1.0000,sensor\n";
  const auto written = ::write(fd, data, sizeof(data) - 1);
  const int existing = create_session(path);
  if (existing >= 0) ::close(existing);
  ::close(fd);
  const int check = ::open(path, O_RDONLY);
  char actual[sizeof(data)]{};
  const auto count = ::read(check, actual, sizeof(actual));
  if (check >= 0) ::close(check);
  const int cleanup = ::unlink(path);  // Only the fixture created by mkstemp.
  TEST_ASSERT_EQUAL(0, cleanup);
  TEST_ASSERT_EQUAL(-1, empty);
  TEST_ASSERT_EQUAL(sizeof(data) - 1, written);
  TEST_ASSERT_EQUAL(-1, existing);
  TEST_ASSERT_EQUAL(written, count);
  TEST_ASSERT_EQUAL_MEMORY(data, actual, sizeof(data) - 1);
}

static void test_diagnostic_capacity() {
  TEST_ASSERT_FALSE(diagnostic_fits(-1, 96, false));
  TEST_ASSERT_FALSE(diagnostic_fits(0, 96, false));
  TEST_ASSERT_FALSE(diagnostic_fits(95, 96, false));
  TEST_ASSERT_TRUE(diagnostic_fits(96, 96, false));
  TEST_ASSERT_FALSE(diagnostic_fits(96, 96, true));
  TEST_ASSERT_TRUE(diagnostic_fits(97, 96, true));
}

static void test_binding_commits_only_on_confirm() {
  constexpr SensorSpec spec[] = {{"x","H",nullptr}};
  const bool available[] = {true};
  LinkState link;
  Bindings<1> bindings;
  const Peer first{1,1}, second{2,1};
  link.begin();
  link.cancel();
  TEST_ASSERT_FALSE(bindings.confirm(0, first, link));
  TEST_ASSERT_EQUAL(0, bindings.select(spec, second, "H", available));
  link.begin();
  TEST_ASSERT_TRUE(bindings.confirm(0, first, link));
  link.cancel();
  link.begin();
  link.cancel();
  TEST_ASSERT_FALSE(bindings.confirm(0, first, link));
  TEST_ASSERT_EQUAL(-1, bindings.select(spec, second, "H", available));
  TEST_ASSERT_EQUAL(0, bindings.select(spec, first, "", available));
}

static void test_autonomous_sd_and_usb_recovery() {
  RecordingStats w;
  Recorder model;
  model.startup = Startup::Ready;
  w.sd = SdState::Active;
  w.usb_result(false, 0, 10, true);
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("READY", model.title());
  w.sd_result(10, 10, false);
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("REC", model.title());
  TEST_ASSERT_EQUAL_STRING("SD only", model.output());
  w.usb_result(true, 5, 10, false);
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("WARN", model.title());
  TEST_ASSERT_EQUAL_STRING("USB ERROR", model.output());
  w.usb_result(true, 10, 10, false);
  model.update(w);
  TEST_ASSERT_EQUAL_STRING("REC", model.title());
  TEST_ASSERT_EQUAL_STRING("USB + SD", model.output());
}

static void test_output_priority() {
  Recorder model;
  model.startup = Startup::Ready;
  model.sd = SdState::WriteFailed;
  TEST_ASSERT_EQUAL_STRING("ERROR", model.title());
  TEST_ASSERT_EQUAL_STRING("NO OUTPUT", model.output());
  model.format_error = true;
  model.usb = UsbState::ShortWrite;
  TEST_ASSERT_EQUAL_STRING("NO OUTPUT", model.output());
  model.sd = SdState::Unavailable;
  model.usb = UsbState::Active;
  TEST_ASSERT_EQUAL_STRING("WARN", model.title());
  TEST_ASSERT_EQUAL_STRING("CSV ERROR", model.output());
  model.startup = Startup::BleError;
  TEST_ASSERT_EQUAL_STRING("ERR BLE", model.title());
}

static void test_calendar_boundaries() {
  char iso[30];
  TEST_ASSERT_EQUAL(29, format_iso_utc(1709164800000LL, iso, sizeof(iso)));
  TEST_ASSERT_EQUAL_STRING("2024-02-29T00:00:00.000+00:00", iso);
  TEST_ASSERT_EQUAL(29, format_iso_utc(1735689599999LL, iso, sizeof(iso)));
  TEST_ASSERT_EQUAL_STRING("2024-12-31T23:59:59.999+00:00", iso);
  TEST_ASSERT_EQUAL(29, format_iso_utc(1735689600000LL, iso, sizeof(iso)));
  TEST_ASSERT_EQUAL_STRING("2025-01-01T00:00:00.000+00:00", iso);
  TEST_ASSERT_EQUAL(29, format_iso_utc(kMaxUtcMs, iso, sizeof(iso)));
  TEST_ASSERT_EQUAL_STRING("9999-12-31T23:59:59.999+00:00", iso);
  TEST_ASSERT_EQUAL(0, format_iso_utc(kMaxUtcMs, iso, 29));
  TEST_ASSERT_EQUAL_STRING("", iso);
  TEST_ASSERT_EQUAL(0, format_iso_utc(kMaxUtcMs + 1, iso, sizeof(iso)));
  TEST_ASSERT_EQUAL(0, format_iso_utc(INT64_MAX, iso, sizeof(iso)));
  char row[kCsvCapacity];
  const int64_t invalid = wall_time_ms(INT64_MAX, INT64_MAX);
  TEST_ASSERT_EQUAL(0, format_csv_row(0, invalid, "x", HrmPacket{}, row, sizeof(row)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_calendar_boundaries);
  RUN_TEST(test_autonomous_sd_and_usb_recovery);
  RUN_TEST(test_output_priority);
  RUN_TEST(test_binding_commits_only_on_confirm);
  RUN_TEST(test_diagnostic_capacity);
  RUN_TEST(test_sync_failure_preserves_checkpoint);
  RUN_TEST(test_reject_existing_session);
  RUN_TEST(test_disconnect_during_subscription);
  RUN_TEST(test_duplicate_peer_reserved);
  RUN_TEST(test_usb_boundary_after_short_write);
  RUN_TEST(test_backoff_long_uptime);
  RUN_TEST(test_dashboard_fatal_error);
  RUN_TEST(test_dashboard_degraded);
  RUN_TEST(test_dashboard_freshness_and_reconnect);
  RUN_TEST(test_first_sample_after_subscription);
  RUN_TEST(test_dashboard_last_rr);
  RUN_TEST(test_sensor_config);
  RUN_TEST(test_session_binding);
  RUN_TEST(test_csv_boundary);
  RUN_TEST(test_output_failures);
  RUN_TEST(test_payload_limits);
  RUN_TEST(test_partial_fields);
  RUN_TEST(test_session_path_first_gap);
  RUN_TEST(test_session_path_full);
  RUN_TEST(test_hr8_without_rr);
  RUN_TEST(test_hr16_contact_and_rr);
  RUN_TEST(test_energy_expended_skipped);
  RUN_TEST(test_energy_expended_truncated);
  RUN_TEST(test_rr_odd_tail_ignored);
  RUN_TEST(test_rr_more_than_max);
  RUN_TEST(test_contact_lost);
  RUN_TEST(test_too_short);
  RUN_TEST(test_iso_time);
  RUN_TEST(test_csv_row_with_rr);
  RUN_TEST(test_csv_row_unsynced_no_rr);
  RUN_TEST(test_csv_row_small_buffer);
  RUN_TEST(test_wall_time);
  return UNITY_END();
}
