// BLE central: сканирует, подключается к датчикам из kSensors и подписывается на 0x2A37.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstddef>
#include <cstdint>

namespace ble_central {

void begin(QueueHandle_t samples);
// Вызывать из loop(): подключает найденные датчики и перезапускает сканирование.
void poll();
bool is_connected(size_t slot);

// Счётчики с момента старта
struct Stats {
  uint32_t queue_dropped;  // уведомления, не поместившиеся в очередь
  uint32_t truncated;      // уведомления длиннее Sample::data, обрезаны
};
Stats stats();

}  // namespace ble_central
