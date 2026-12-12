#include "ble_central.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_timer.h>

#include <cstring>
#include <string>

#include "app_config.h"
#include "sample.h"
#include "storage.h"

namespace ble_central {
namespace {

const NimBLEUUID kHrService(static_cast<uint16_t>(0x180D));
const NimBLEUUID kHrMeasurement(static_cast<uint16_t>(0x2A37));

static_assert(kSensorCount <= CONFIG_BT_NIMBLE_MAX_CONNECTIONS,
              "kSensors больше, чем CONFIG_BT_NIMBLE_MAX_CONNECTIONS");

QueueHandle_t g_queue = nullptr;
// Пишется только из loop(), читается и задачей BLE.
// Отдельного флага «подключён» нет: состояние берём у клиента, чтобы разрыв
// в любой момент (в том числе во время subscribe) не оставлял слот занятым.
NimBLEClient* volatile g_clients[kSensorCount] = {};
uint32_t g_next_scan_ms = 0;  // когда можно начать следующую пачку сканирования

// Найденный при сканировании кандидат; передаётся из задачи BLE в loop()
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
NimBLEAddress g_pending_addr;
int g_pending_slot = -1;

bool slot_connected(size_t i) {
  NimBLEClient* client = g_clients[i];
  return client != nullptr && client->isConnected();
}

int match_slot(const NimBLEAdvertisedDevice* dev) {
  if (!dev->isAdvertisingService(kHrService)) return -1;
  const std::string name = dev->getName();
  const std::string addr = dev->getAddress().toString();
  for (size_t i = 0; i < kSensorCount; ++i) {
    if (slot_connected(i)) continue;
    const SensorSpec& s = kSensors[i];
    if (s.address != nullptr) {
      if (strcasecmp(addr.c_str(), s.address) == 0) return static_cast<int>(i);
      continue;
    }
    if (s.name_prefix != nullptr && name.rfind(s.name_prefix, 0) == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (!dev->isAdvertisingService(kHrService)) return;
    storage::log_event("# scan: %s \"%s\" rssi=%d", dev->getAddress().toString().c_str(),
                       dev->getName().c_str(), dev->getRSSI());
    const int slot = match_slot(dev);
    if (slot < 0) return;
    portENTER_CRITICAL(&g_mux);
    if (g_pending_slot < 0) {
      g_pending_addr = dev->getAddress();
      g_pending_slot = slot;
    }
    portEXIT_CRITICAL(&g_mux);
    NimBLEDevice::getScan()->stop();  // подключаться надёжнее без активного сканирования
  }
} g_scan_cb;

class ClientCallbacks : public NimBLEClientCallbacks {
 public:
  void onDisconnect(NimBLEClient* client, int reason) override {
    for (size_t i = 0; i < kSensorCount; ++i) {
      if (g_clients[i] == client) {
        storage::log_event("# disconnected: %s reason=%d", kSensors[i].label, reason);
      }
    }
  }
} g_client_cb;

void on_notify(size_t slot, const uint8_t* data, size_t len) {
  Sample s;
  s.t_us = esp_timer_get_time();  // единые часы для всех датчиков
  s.slot = static_cast<uint8_t>(slot);
  s.len = static_cast<uint8_t>(len < sizeof(s.data) ? len : sizeof(s.data));
  memcpy(s.data, data, s.len);
  xQueueSend(g_queue, &s, 0);  // очередь полна — пакет теряется, BLE не блокируем
}

bool connect_slot(size_t slot, const NimBLEAddress& addr) {
  NimBLEClient* client = g_clients[slot];
  if (client == nullptr) {
    client = NimBLEDevice::createClient();
    client->setClientCallbacks(&g_client_cb, false);
    // 30–50 мс достаточно для ЧСС и RR, таймаут супервизии 4 с
    client->setConnectionParams(24, 40, 0, 400);
    client->setConnectTimeout(5000);
    g_clients[slot] = client;
  }
  if (!client->connect(addr)) return false;

  NimBLERemoteService* svc = client->getService(kHrService);
  NimBLERemoteCharacteristic* chr = svc ? svc->getCharacteristic(kHrMeasurement) : nullptr;
  if (chr == nullptr || !chr->canNotify() ||
      !chr->subscribe(true, [slot](NimBLERemoteCharacteristic*, uint8_t* data, size_t len,
                                   bool) { on_notify(slot, data, len); })) {
    client->disconnect();
    return false;
  }
  // Разрыв мог прийти уже после subscribe(): тогда сканирование для слота
  // возобновится само, потому что slot_connected() вернёт false
  return client->isConnected();
}

bool all_connected() {
  for (size_t i = 0; i < kSensorCount; ++i) {
    if (!slot_connected(i)) return false;
  }
  return true;
}

bool any_connected() {
  for (size_t i = 0; i < kSensorCount; ++i) {
    if (slot_connected(i)) return true;
  }
  return false;
}

}  // namespace

void begin(QueueHandle_t samples) {
  g_queue = samples;
  NimBLEDevice::init("hr-logger");
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&g_scan_cb, false);
  scan->setActiveScan(true);
  scan->setInterval(kScanIntervalMs);
  scan->setWindow(kScanWindowSearchMs);
}

void poll() {
  int slot;
  NimBLEAddress addr;
  portENTER_CRITICAL(&g_mux);
  slot = g_pending_slot;
  addr = g_pending_addr;
  g_pending_slot = -1;
  portEXIT_CRITICAL(&g_mux);

  if (slot >= 0 && !slot_connected(static_cast<size_t>(slot))) {
    const bool ok = connect_slot(static_cast<size_t>(slot), addr);
    storage::log_event("# connect %s %s: %s", kSensors[slot].label, addr.toString().c_str(),
                       ok ? "ok" : "failed");
  }

  NimBLEScan* scan = NimBLEDevice::getScan();
  if (all_connected() || scan->isScanning()) return;

  const uint32_t now = millis();
  if (!any_connected()) {
    // Ещё ничего не пишем: ищем непрерывно с почти полным окном
    scan->setWindow(kScanWindowSearchMs);
    scan->start(0, false, true);  // 0 — без ограничения по времени
    g_next_scan_ms = now;
    return;
  }
  // Уже есть подключения: радио нужно им, поэтому ищем остальных пачками
  // с узким окном и паузами, чтобы не добавлять джиттер уведомлений
  if (static_cast<int32_t>(now - g_next_scan_ms) < 0) return;
  scan->setWindow(kScanWindowBackgroundMs);
  scan->start(kScanBurstMs, false, true);
  g_next_scan_ms = now + kScanBurstMs + kScanPauseMs;
}

bool is_connected(size_t slot) { return slot < kSensorCount && slot_connected(slot); }

}  // namespace ble_central
