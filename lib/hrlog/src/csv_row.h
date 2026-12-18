// Строки CSV в формате `hr-compare record`:
// t,wall_time,device,hr,rr_ms,contact
#pragma once

#include <cstddef>
#include <cstdint>

#include "hrm.h"

namespace hrlog {

// Includes space for the terminating NUL or wire newline.
constexpr size_t kCsvCapacity = 256;
constexpr const char* kCsvHeader = "t,wall_time,device,hr,rr_ms,contact";

// Время UTC в мс с эпохи Unix для момента t_us (монотонный таймер, мкс).
// utc_at_boot_ms = 0 означает, что время ещё не синхронизировано.
int64_t wall_time_ms(int64_t t_us, int64_t utc_at_boot_ms);

constexpr int64_t kMaxUtcMs = 253402300799999LL;  // 9999-12-31T23:59:59.999Z

// ISO 8601 с миллисекундами, как datetime.isoformat(timespec="milliseconds"):
// 2026-12-12T09:15:02.483+00:00. Пустая строка, если время неизвестно.
size_t format_iso_utc(int64_t utc_ms, char* buf, size_t size);

// Формирует строку CSV без перевода строки. Возвращает длину или 0,
// если буфер мал. t_session_us — время от начала сессии.
size_t format_csv_row(int64_t t_session_us, int64_t utc_ms, const char* device,
                      const HrmPacket& pkt, char* buf, size_t size);

}  // namespace hrlog
