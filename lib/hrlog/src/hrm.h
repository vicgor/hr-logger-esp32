// Разбор Heart Rate Measurement (характеристика 0x2A37).
// Платформенно-независимый код: собирается и на ESP32-S3, и в native-тестах.
#pragma once

#include <cstddef>
#include <cstdint>

namespace hrlog {

constexpr size_t kMaxHrmPayload = 32;
constexpr size_t kMaxRr = (kMaxHrmPayload - 2) / 2;

enum class Contact : int8_t { Unknown = -1, Lost = 0, Ok = 1 };

struct HrmPacket {
  uint16_t hr = 0;
  float rr_ms[kMaxRr] = {};
  uint8_t rr_count = 0;
  Contact contact = Contact::Unknown;
  bool partial = false;
  size_t rr_dropped = 0;
};

// Разбирает пакет по спецификации Bluetooth Heart Rate Service.
// Флаги: бит 0 — пульс 16 бит, биты 1–2 — контакт с кожей,
// бит 3 — есть Energy Expended, бит 4 — есть RR (единица 1/1024 с).
// Возвращает false, если пакет короче минимального.
bool parse_hrm(const uint8_t* data, size_t len, HrmPacket& out,
               size_t original_len = 0);

}  // namespace hrlog
