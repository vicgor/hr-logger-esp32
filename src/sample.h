// Сырой пакет уведомления: callback BLE только кладёт его в очередь.
#pragma once

#include <cstdint>

struct Sample {
  int64_t t_us;  // esp_timer_get_time() в момент приёма
  uint8_t slot;  // индекс в kSensors
  uint8_t len;
  uint8_t data[32];
};
