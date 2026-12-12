#include "hrm.h"

namespace hrlog {

bool parse_hrm(const uint8_t* data, size_t len, HrmPacket& out) {
  out = HrmPacket{};
  if (data == nullptr || len < 2) return false;

  const uint8_t flags = data[0];
  size_t idx = 1;
  if (flags & 0x01) {
    if (len < 3) return false;
    out.hr = static_cast<uint16_t>(data[1] | (data[2] << 8));
    idx = 3;
  } else {
    out.hr = data[1];
    idx = 2;
  }

  if (flags & 0x04) {  // датчик поддерживает определение контакта
    out.contact = (flags & 0x02) ? Contact::Ok : Contact::Lost;
  }

  if (flags & 0x08) idx += 2;  // Energy Expended не используем

  if (flags & 0x10) {
    while (idx + 1 < len && out.rr_count < kMaxRr) {
      const uint16_t raw = static_cast<uint16_t>(data[idx] | (data[idx + 1] << 8));
      out.rr_ms[out.rr_count++] = raw * 1000.0f / 1024.0f;
      idx += 2;
    }
  }
  return true;
}

}  // namespace hrlog
