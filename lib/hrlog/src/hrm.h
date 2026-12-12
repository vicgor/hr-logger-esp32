// Разбор Heart Rate Measurement (характеристика 0x2A37).
// Платформенно-независимый код: собирается и на ESP32-S3, и в native-тестах.
#pragma once

#include <cstddef>
#include <cstdint>

namespace hrlog {

constexpr size_t kMaxRr = 9;  // больше RR в одном пакете при MTU 23 не помещается

enum class Contact : int8_t { Unknown = -1, Lost = 0, Ok = 1 };

struct HrmPacket {
  uint16_t hr = 0;
  float rr_ms[kMaxRr] = {};
  uint8_t rr_count = 0;
  Contact contact = Contact::Unknown;
};

// Разбирает пакет по спецификации Bluetooth Heart Rate Service.
// Флаги: бит 0 — пульс 16 бит, биты 1–2 — контакт с кожей,
// бит 3 — есть Energy Expended, бит 4 — есть RR (единица 1/1024 с).
// Возвращает false, если пакет короче минимального.
bool parse_hrm(const uint8_t* data, size_t len, HrmPacket& out);

}  // namespace hrlog
