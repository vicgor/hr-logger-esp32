// BLE central: сканирует, подключается к датчикам из kSensors и подписывается на 0x2A37.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstddef>
#include <cstdint>

namespace ble_central {

bool begin(QueueHandle_t samples);
// Вызывать из loop(): подключает найденные датчики и перезапускает сканирование.
void poll();
bool is_connecting(size_t slot);

// Счётчики с момента старта
struct Stats {
  uint32_t queue_dropped;  // уведомления, не поместившиеся в очередь
  uint32_t truncated;      // уведомления длиннее Sample::data, обрезаны
};
Stats stats();

struct SensorStats {
  uint32_t packets;     // Received notifications before queueing.
  uint32_t reconnects;  // Successful subscriptions after the first.
  uint32_t disconnects, connect_failures, subscribe_failures;
  uint32_t max_gap_ms, early;
  int last_reason;
  uint32_t queue_dropped;
};
SensorStats sensor_stats(size_t slot);

}  // namespace ble_central
