#include "ble_central.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_timer.h>

#include <atomic>
#include <cstring>
#include <string>

#include "app_config.h"
#include "sample.h"
#include "retry.h"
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
// Clients live for the session. A disconnect cancels an in-flight subscription.
std::atomic<NimBLEClient*> g_clients[kSensorCount] = {};
hrlog::LinkState g_link[kSensorCount];
int64_t g_next_scan_ms = 0;
hrlog::Retry g_retry[kSensorCount];  // protected by g_mux

// Счётчики потерь: увеличивает задача BLE, читает hr_writer
std::atomic<uint32_t> g_queue_dropped{0};
std::atomic<uint32_t> g_truncated{0};
struct SensorCounters {
  std::atomic<uint32_t> queue_dropped{0};
  std::atomic<uint32_t> early{0}, disconnects{0}, connect_failures{0}, subscribe_failures{0};
  std::atomic<int> last_reason{0};
  std::atomic<uint32_t> max_gap_ms{0};
  int64_t previous_us = 0;  // NimBLE notification task only
  std::atomic<uint32_t> packets{0};
  std::atomic<uint32_t> subscriptions{0};
};
SensorCounters g_counters[kSensorCount];

// Найденный при сканировании кандидат; передаётся из задачи BLE в loop()
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
NimBLEAddress g_pending_addr;
int g_pending_slot = -1;
hrlog::Bindings<kSensorCount> g_bindings;
uint32_t g_epoch = 0;  // odd while loop() handles a candidate, protected by g_mux

hrlog::Peer identity(const NimBLEAddress& addr) {
  return {hrlog::address_from_le(addr.getBase()->val), addr.getType()};
}

bool slot_connected(size_t i) {
  return g_link[i].active();
}

int match_slot(const NimBLEAdvertisedDevice* dev, uint32_t& epoch) {
  const std::string name = dev->getName();
  const auto peer = identity(dev->getAddress());
  const int64_t now = esp_timer_get_time() / 1000;
  bool available[kSensorCount];
  portENTER_CRITICAL(&g_mux);
  epoch = g_epoch;
  for (size_t i = 0; i < kSensorCount; ++i)
    available[i] = !(epoch & 1) && !slot_connected(i) && !g_retry[i].waiting(now);
  const auto bindings = g_bindings;
  portEXIT_CRITICAL(&g_mux);
  return bindings.select(kSensors, peer, name.c_str(), available);
}

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (!dev->isAdvertisingService(kHrService)) return;
    uint32_t epoch = 0;
    const int slot = match_slot(dev, epoch);
    storage::log_event("# scan: %s rssi=%d", slot < 0 ? "-" : kSensors[slot].label,
                       dev->getRSSI());
    if (slot < 0) return;
    // Копия адреса до stop(): stop() может очистить результаты сканирования
    const NimBLEAddress addr = dev->getAddress();
    // Сначала останавливаем скан, потом публикуем кандидата: иначе loop()
    // на другом ядре может начать connect() при ещё активном сканировании
    if (!NimBLEDevice::getScan()->stop()) return;
    portENTER_CRITICAL(&g_mux);
    if (g_pending_slot < 0 && epoch == g_epoch) {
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
        g_link[i].cancel();
        ++g_counters[i].disconnects;
        g_counters[i].last_reason = reason;
#ifdef HR_DISPLAY
        dashboard::connection(i, false);
#endif
        storage::log_event("# disconnected: %s reason=%d", kSensors[i].label, reason);
      }
    }
  }
} g_client_cb;

void on_notify(size_t slot, const uint8_t* data, size_t len) {
  // A callback that started before confirmation stays early even if preempted.
  const bool active = g_link[slot].active();
  Sample s;
  s.t_us = esp_timer_get_time();  // единые часы для всех датчиков
  g_counters[slot].packets.fetch_add(1, std::memory_order_relaxed);
  // NimBLE installs the callback before acknowledging the CCCD write.
  auto& counters = g_counters[slot];
  const auto gap = hrlog::gap_ms(counters.previous_us, s.t_us);
  counters.previous_us = s.t_us;
  if (gap > counters.max_gap_ms) counters.max_gap_ms = gap;
  if (len > sizeof(s.data)) ++g_truncated;
  if (!active) {
    ++g_counters[slot].early;
    return;
  }
  s.slot = static_cast<uint8_t>(slot);
  s.original_len = static_cast<uint16_t>(len);
  if (len > sizeof(s.data)) len = sizeof(s.data);
  s.len = static_cast<uint8_t>(len);
  memcpy(s.data, data, s.len);
  // Очередь полна — пакет теряется, BLE не блокируем, но потерю считаем
  if (xQueueSend(g_queue, &s, 0) != pdTRUE) {
    counters.queue_dropped.fetch_add(1, std::memory_order_relaxed);
    g_queue_dropped.fetch_add(1, std::memory_order_relaxed);
  }
}

bool connect_slot(size_t slot, const NimBLEAddress& addr) {
  NimBLEClient* client = g_clients[slot];
  if (client == nullptr) {
    client = NimBLEDevice::createClient();
    if (!client) {
      ++g_counters[slot].connect_failures;
      return false;
    }
    client->setClientCallbacks(&g_client_cb, false);
    // 30–50 мс достаточно для ЧСС и RR, таймаут супервизии 4 с
    client->setConnectionParams(24, 40, 0, 400);
    client->setConnectTimeout(5000);
    g_clients[slot] = client;
  }
  g_link[slot].begin();
  if (!client->connect(addr)) {
    g_link[slot].cancel();
    ++g_counters[slot].connect_failures;
    return false;
  }
  NimBLERemoteService* svc = client->getService(kHrService);
  NimBLERemoteCharacteristic* chr = svc ? svc->getCharacteristic(kHrMeasurement) : nullptr;
  if (chr == nullptr || !chr->canNotify() ||
      !chr->getDescriptor(NimBLEUUID(static_cast<uint16_t>(0x2902))) ||
      !chr->subscribe(true, [slot](NimBLERemoteCharacteristic*, uint8_t* data, size_t len,
                                   bool) { on_notify(slot, data, len); }, true)) {
    ++g_counters[slot].subscribe_failures;
    g_link[slot].cancel();
    client->disconnect();
    return false;
  }
  const auto peer = identity(addr);
#ifdef HR_DISPLAY
  // Initialize the row before Active lets the writer receive the first sample.
  dashboard::connection(slot, true);
#endif
  portENTER_CRITICAL(&g_mux);
  const bool confirmed = g_bindings.confirm(slot, peer, g_link[slot]);
  portEXIT_CRITICAL(&g_mux);
  return confirmed;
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
  if (slot >= 0) ++g_epoch;
  portEXIT_CRITICAL(&g_mux);

  NimBLEScan* scan = NimBLEDevice::getScan();
  if (slot >= 0) {
    if (scan->isScanning()) scan->stop();  // страховка: подключаемся только без скана
    const bool ok = connect_slot(static_cast<size_t>(slot), addr);
    const auto finished = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&g_mux);
    g_retry[slot].update(finished, ok, kConnectBackoffMinMs, kConnectBackoffMaxMs);
    const auto wait = g_retry[slot].delay_ms;
    ++g_epoch;
    portEXIT_CRITICAL(&g_mux);
    if (ok) {
      g_counters[slot].subscriptions.fetch_add(1, std::memory_order_relaxed);
      storage::log_event("# connect %s: ok", kSensors[slot].label);
    } else {
      storage::log_event("# connect %s: failed, retry in %lu ms", kSensors[slot].label,
                         static_cast<unsigned long>(wait));
    }
  }

  if (all_connected() || scan->isScanning()) return;

  const int64_t now = esp_timer_get_time() / 1000;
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
  if (now < g_next_scan_ms) return;
  scan->setWindow(kScanWindowBackgroundMs);
  scan->start(kScanBurstMs, false, true);
  g_next_scan_ms = now + kScanBurstMs + kScanPauseMs;
}

bool is_connecting(size_t slot) { return slot < kSensorCount && g_link[slot].connecting(); }

SensorStats sensor_stats(size_t slot) {
  if (slot >= kSensorCount) return {};
  const auto& counters = g_counters[slot];
  const uint32_t subscriptions = counters.subscriptions.load(std::memory_order_relaxed);
  return {counters.packets.load(std::memory_order_relaxed),
          subscriptions > 0 ? subscriptions - 1 : 0,
          counters.disconnects.load(), counters.connect_failures.load(),
          counters.subscribe_failures.load(), counters.max_gap_ms.load(),
          counters.early.load(), counters.last_reason.load(),
          counters.queue_dropped.load(std::memory_order_relaxed)};
}

Stats stats() {
  return Stats{g_queue_dropped.load(std::memory_order_relaxed),
               g_truncated.load(std::memory_order_relaxed)};
}

}  // namespace ble_central
