// BLE central: сканирует, подключается к датчикам из kSensors и подписывается на 0x2A37.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace ble_central {

void begin(QueueHandle_t samples);
// Вызывать из loop(): подключает найденные датчики и перезапускает сканирование.
void poll();
bool is_connected(size_t slot);

}  // namespace ble_central
