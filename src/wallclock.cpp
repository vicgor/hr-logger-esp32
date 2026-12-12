#include "wallclock.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <sys/time.h>

#if __has_include("secrets.h")
#include "secrets.h"
#endif

namespace wallclock {

int64_t sync_utc_at_boot_ms() {
#if defined(WIFI_SSID) && defined(NTP_SERVER)
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  const uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(100);
  int64_t result = 0;
  if (WiFi.status() == WL_CONNECTED) {
    configTime(0, 0, NTP_SERVER);
    struct tm tm_now;
    if (getLocalTime(&tm_now, 10000)) {
      struct timeval tv;
      gettimeofday(&tv, nullptr);
      const int64_t now_ms = static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
      result = now_ms - esp_timer_get_time() / 1000;
    }
  }
  // Wi-Fi делит радио с BLE: после синхронизации выключаем
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  Serial.printf("# time: %s\n", result ? "synced via SNTP" : "sync failed");
  return result;
#else
  Serial.println("# time: no secrets.h, wall_time will be empty");
  return 0;
#endif
}

}  // namespace wallclock
