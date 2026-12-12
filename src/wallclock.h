// Время UTC: один раз при старте по SNTP (если есть include/secrets.h).
#pragma once

#include <cstdint>

namespace wallclock {

// Возвращает UTC в мс, соответствующее esp_timer = 0, или 0 без синхронизации.
int64_t sync_utc_at_boot_ms();

}  // namespace wallclock
