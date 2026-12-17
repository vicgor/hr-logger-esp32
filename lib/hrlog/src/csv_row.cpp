#include "csv_row.h"

#include <cinttypes>
#include <cstdio>

namespace hrlog {
namespace {

// Дни от 1970-01-01 в гражданскую дату (алгоритм Howard Hinnant).
void civil_from_days(int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yoe + era * 400 + (m <= 2 ? 1 : 0));
}

bool append(size_t size, size_t& pos, int n) {
  if (n < 0 || pos + static_cast<size_t>(n) >= size) return false;
  pos += static_cast<size_t>(n);
  return true;
}

}  // namespace

int64_t wall_time_ms(int64_t t_us, int64_t utc_at_boot_ms) {
  if (utc_at_boot_ms <= 0) return 0;
  if (utc_at_boot_ms > kMaxUtcMs - t_us / 1000) return kMaxUtcMs + 1;
  return utc_at_boot_ms + t_us / 1000;
}

size_t format_iso_utc(int64_t utc_ms, char* buf, size_t size) {
  if (!buf || size == 0) return 0;
  buf[0] = '\0';
  if (utc_ms <= 0 || utc_ms > kMaxUtcMs) return 0;
  const int64_t days = utc_ms / 86400000;
  const int64_t rem = utc_ms % 86400000;
  int y;
  unsigned m, d;
  civil_from_days(days, y, m, d);
  const int n = std::snprintf(buf, size, "%04d-%02u-%02uT%02d:%02d:%02d.%03d+00:00", y, m, d,
                              static_cast<int>(rem / 3600000), static_cast<int>(rem / 60000 % 60),
                              static_cast<int>(rem / 1000 % 60), static_cast<int>(rem % 1000));
  if (n < 0 || static_cast<size_t>(n) >= size) {
    buf[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(n);
}

size_t format_csv_row(int64_t t_session_us, int64_t utc_ms, const char* device,
                      const HrmPacket& pkt, char* buf, size_t size) {
  if (!buf || !size || !device || pkt.rr_count > kMaxRr) return 0;
  char iso[40];
  if (!format_iso_utc(utc_ms, iso, sizeof(iso)) && utc_ms > 0) return 0;

  size_t pos = 0;
  // Целая и дробная части отдельно: без double и с ровно 4 знаками, как в hr-compare
  const int64_t t_100us = t_session_us / 100;
  if (!append(size, pos,
              std::snprintf(buf, size, "%" PRId64 ".%04" PRId64 ",%s,%s,%u,", t_100us / 10000,
                            t_100us % 10000, iso, device, static_cast<unsigned>(pkt.hr)))) {
    return 0;
  }
  for (uint8_t i = 0; i < pkt.rr_count; ++i) {
    if (!append(size, pos,
                std::snprintf(buf + pos, size - pos, "%s%.1f", i ? ";" : "",
                              static_cast<double>(pkt.rr_ms[i])))) {
      return 0;
    }
  }
  const char* contact = pkt.contact == Contact::Unknown ? ""
                        : pkt.contact == Contact::Ok    ? "1"
                                                        : "0";
  if (!append(size, pos, std::snprintf(buf + pos, size - pos, ",%s", contact))) {
    return 0;
  }
  return pos;
}

}  // namespace hrlog
