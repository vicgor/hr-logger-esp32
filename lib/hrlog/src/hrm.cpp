#include "hrm.h"

namespace hrlog {

bool parse_hrm(const uint8_t* data, size_t len, HrmPacket& out, size_t original_len) {
  out = HrmPacket{};
  if (data == nullptr || len < 2) return false;

  if (original_len < len) original_len = len;
  if (len > kMaxHrmPayload) len = kMaxHrmPayload;
  out.partial = original_len > len;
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

  if (idx > len) {
    out.partial = true;
    return true;
  }
  if (flags & 0x10) {
    const size_t complete = (original_len - idx) / 2;
    if (idx == len || (len - idx) % 2) out.partial = true;
    while (idx + 1 < len && out.rr_count < kMaxRr) {
      const uint16_t raw = static_cast<uint16_t>(data[idx] | (data[idx + 1] << 8));
      out.rr_ms[out.rr_count++] = raw * 1000.0f / 1024.0f;
      idx += 2;
    }
    out.rr_dropped = complete - out.rr_count;
  } else if (idx != len) {
    out.partial = true;
  }
  return true;
}

}  // namespace hrlog
