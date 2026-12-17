#include "ble_central.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_timer.h>

#include <atomic>
#include <cstring>
#include <string>

#include "app_config.h"
#include "sample.h"
#include "storage.h"
#ifdef HR_DISPLAY
#include "dashboard.h"
#endif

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
std::atomic<NimBLEClient*> g_clients[kSensorCount] = {};
uint32_t g_next_scan_ms = 0;  // когда можно начать следующую пачку сканирования

// Backoff после неудачного подключения: пока не наступит g_retry_at_ms,
// слот не выбирается при сканировании и не мешает остальным датчикам.
// g_retry_at_ms пишет loop(), читает задача BLE; g_backoff_ms — только loop().
std::atomic<uint32_t> g_retry_at_ms[kSensorCount] = {};
uint32_t g_backoff_ms[kSensorCount] = {};

// Счётчики потерь: увеличивает задача BLE, читает hr_writer
std::atomic<uint32_t> g_queue_dropped{0};
std::atomic<uint32_t> g_truncated{0};
struct SensorCounters {
  std::atomic<uint32_t> early{0};
  std::atomic<uint32_t> packets{0};
  std::atomic<uint32_t> subscriptions{0};
};
SensorCounters g_counters[kSensorCount];

// Найденный при сканировании кандидат; передаётся из задачи BLE в loop()
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
NimBLEAddress g_pending_addr;
int g_pending_slot = -1;
hrlog::Bindings<kSensorCount> g_bindings;
std::atomic<bool> g_subscribed[kSensorCount] = {};

hrlog::Peer identity(const NimBLEAddress& addr) {
  return {hrlog::mac(addr.toString().c_str()), addr.getType()};
}

bool slot_connected(size_t i) {
  NimBLEClient* client = g_clients[i];
  return client != nullptr && client->isConnected();
}

bool in_backoff(size_t i, uint32_t now) {
  return static_cast<int32_t>(now - g_retry_at_ms[i]) < 0;
}

int match_slot(const NimBLEAdvertisedDevice* dev) {
  if (!dev->isAdvertisingService(kHrService)) return -1;
  const std::string name = dev->getName();
  const auto peer = identity(dev->getAddress());
  const uint32_t now = millis();
  bool available[kSensorCount];
  for (size_t i = 0; i < kSensorCount; ++i)
    available[i] = !slot_connected(i) && !in_backoff(i, now);
  portENTER_CRITICAL(&g_mux);
  const auto bindings = g_bindings;
  portEXIT_CRITICAL(&g_mux);
  return bindings.select(kSensors, peer, name.c_str(), available);
}

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (!dev->isAdvertisingService(kHrService)) return;
    const int slot = match_slot(dev);
    storage::log_event("# scan: %s rssi=%d", slot < 0 ? "-" : kSensors[slot].label,
                       dev->getRSSI());
    if (slot < 0) return;
    // Копия адреса до stop(): stop() может очистить результаты сканирования
    const NimBLEAddress addr = dev->getAddress();
    // Сначала останавливаем скан, потом публикуем кандидата: иначе loop()
    // на другом ядре может начать connect() при ещё активном сканировании
    if (!NimBLEDevice::getScan()->stop()) return;
    portENTER_CRITICAL(&g_mux);
    if (g_pending_slot < 0) {
      g_pending_addr = addr;
      g_pending_slot = slot;
    }
    portEXIT_CRITICAL(&g_mux);
  }
} g_scan_cb;

class ClientCallbacks : public NimBLEClientCallbacks {
 public:
  void onDisconnect(NimBLEClient* client, int reason) override {
    for (size_t i = 0; i < kSensorCount; ++i) {
      if (g_clients[i] == client) {
        g_subscribed[i] = false;
#ifdef HR_DISPLAY
        dashboard::connection(i, false);
#endif
        storage::log_event("# disconnected: %s reason=%d", kSensors[i].label, reason);
      }
    }
  }
} g_client_cb;

void on_notify(size_t slot, const uint8_t* data, size_t len) {
  Sample s;
  s.t_us = esp_timer_get_time();  // единые часы для всех датчиков
  g_counters[slot].packets.fetch_add(1, std::memory_order_relaxed);
  // NimBLE installs the callback before acknowledging the CCCD write.
  if (!g_subscribed[slot]) {
    ++g_counters[slot].early;
    return;
  }
  s.slot = static_cast<uint8_t>(slot);
  s.original_len = static_cast<uint16_t>(len);
  if (len > sizeof(s.data)) {
    g_truncated.fetch_add(1, std::memory_order_relaxed);
    len = sizeof(s.data);
  }
  s.len = static_cast<uint8_t>(len);
  memcpy(s.data, data, s.len);
  // Очередь полна — пакет теряется, BLE не блокируем, но потерю считаем
  if (xQueueSend(g_queue, &s, 0) != pdTRUE) {
    g_queue_dropped.fetch_add(1, std::memory_order_relaxed);
  }
}

bool connect_slot(size_t slot, const NimBLEAddress& addr) {
  NimBLEClient* client = g_clients[slot];
  if (client == nullptr) {
    client = NimBLEDevice::createClient();
    if (!client) return false;
    client->setClientCallbacks(&g_client_cb, false);
    // 30–50 мс достаточно для ЧСС и RR, таймаут супервизии 4 с
    client->setConnectionParams(24, 40, 0, 400);
    client->setConnectTimeout(5000);
    g_clients[slot] = client;
  }
  g_subscribed[slot] = false;
  if (!client->connect(addr)) return false;
#ifdef HR_DISPLAY
  dashboard::connection(slot, true);
  if (!client->isConnected()) {
    dashboard::connection(slot, false);
    return false;
  }
#endif

  NimBLERemoteService* svc = client->getService(kHrService);
  NimBLERemoteCharacteristic* chr = svc ? svc->getCharacteristic(kHrMeasurement) : nullptr;
  if (chr == nullptr || !chr->canNotify() ||
      !chr->getDescriptor(NimBLEUUID(static_cast<uint16_t>(0x2902))) ||
      !chr->subscribe(true, [slot](NimBLERemoteCharacteristic*, uint8_t* data, size_t len,
                                   bool) { on_notify(slot, data, len); }, true)) {
    client->disconnect();
    return false;
  }
  const auto peer = identity(addr);
  portENTER_CRITICAL(&g_mux);
  g_bindings.subscribed(slot, peer, true);
  portEXIT_CRITICAL(&g_mux);
  g_subscribed[slot] = true;
  return client->isConnected();
}

// Удвоение паузы после каждой неудачи, сброс после успешного подключения
void update_backoff(size_t slot, bool ok) {
  if (ok) {
    g_backoff_ms[slot] = 0;
    g_retry_at_ms[slot] = millis();
    return;
  }
  uint32_t next = g_backoff_ms[slot] == 0 ? kConnectBackoffMinMs : g_backoff_ms[slot] * 2;
  if (next > kConnectBackoffMaxMs) next = kConnectBackoffMaxMs;
  g_backoff_ms[slot] = next;
  g_retry_at_ms[slot] = millis() + next;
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

bool begin(QueueHandle_t samples) {
  g_queue = samples;
  if (!NimBLEDevice::init("hr-logger")) return false;
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&g_scan_cb, false);
  scan->setActiveScan(true);
  scan->setInterval(kScanIntervalMs);
  scan->setWindow(kScanWindowSearchMs);
  return true;
}

void poll() {
  int slot;
  NimBLEAddress addr;
  portENTER_CRITICAL(&g_mux);
  slot = g_pending_slot;
  addr = g_pending_addr;
  g_pending_slot = -1;
  portEXIT_CRITICAL(&g_mux);

  NimBLEScan* scan = NimBLEDevice::getScan();
  if (slot >= 0 && !slot_connected(static_cast<size_t>(slot))) {
    if (scan->isScanning()) scan->stop();  // страховка: подключаемся только без скана
    const bool ok = connect_slot(static_cast<size_t>(slot), addr);
    update_backoff(static_cast<size_t>(slot), ok);
    if (ok) {
      g_counters[slot].subscriptions.fetch_add(1, std::memory_order_relaxed);
      storage::log_event("# connect %s: ok", kSensors[slot].label);
    } else {
      storage::log_event("# connect %s: failed, retry in %lu ms", kSensors[slot].label,
                         static_cast<unsigned long>(g_backoff_ms[slot]));
    }
  }

  if (all_connected() || scan->isScanning()) return;

  const uint32_t now = millis();
  if (!any_connected()) {
    // Конечные проходы без паузы. isContinue=false очищает результаты,
    // а новый запуск разрешает повторное обнаружение после backoff.
    scan->setWindow(kScanWindowSearchMs);
    scan->start(kScanSearchMs, false, true);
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

SensorStats sensor_stats(size_t slot) {
  if (slot >= kSensorCount) return {};
  const auto& counters = g_counters[slot];
  const uint32_t subscriptions = counters.subscriptions.load(std::memory_order_relaxed);
  return {counters.packets.load(std::memory_order_relaxed),
          subscriptions > 0 ? subscriptions - 1 : 0};
}

Stats stats() {
  return Stats{g_queue_dropped.load(std::memory_order_relaxed),
               g_truncated.load(std::memory_order_relaxed)};
}

}  // namespace ble_central
