// Настройки регистратора: список датчиков и выводы microSD.
#pragma once

#include <cstddef>
#include <cstdint>

struct SensorSpec {
  const char* label;        // метка в колонке device (как в hr-compare)
  const char* name_prefix;  // начало имени в рекламе BLE; nullptr — не проверять
  const char* address;      // MAC "aa:bb:cc:dd:ee:ff"; nullptr — любой с подходящим именем
};

// Датчик подключается, если объявляет Heart Rate Service (0x180D)
// и совпадает по address (если задан), иначе по name_prefix.
// Оставьте только датчики, которые реально участвуют в записи: пока хотя бы
// один слот не подключён, регистратор продолжает фоновое сканирование.
inline constexpr SensorSpec kSensors[] = {
    {"h10", "Polar H10", nullptr},
#ifdef HR_SENSOR_TRIO
    {"oh1", "Polar OH1", nullptr},
    {"scosche", "RHYTHM+", nullptr},
#else
    {"verity", "Polar Sense", nullptr},
    {"scosche", "RHYTHM+", nullptr},
    // Часы в режиме трансляции. Имена зависят от модели и приложения,
    // уточните их в BLE-сканере.
    {"garmin", "Forerunner", nullptr},
    {"apple_watch", "heart-watch", nullptr},  // HeartCast, прямой режим
#endif
};
inline constexpr size_t kSensorCount = sizeof(kSensors) / sizeof(kSensors[0]);

// microSD по SPI. Значения по умолчанию — для модуля на свободных выводах
// ESP32-S3-DevKitC-1, поменяйте под свою плату.
inline constexpr int kSdCs = 10;
inline constexpr int kSdMosi = 11;
inline constexpr int kSdSck = 12;
inline constexpr int kSdMiso = 13;

// Как часто сбрасывать буфер файла на карту, мс.
inline constexpr uint32_t kFlushIntervalMs = 1000;

// Сканирование BLE, мс. Пока нет ни одного подключения, сканируем непрерывно
// с почти полным окном. После первого подключения ищем остальные датчики
// пачками kScanBurstMs через паузу kScanPauseMs и с узким окном, чтобы
// сканирование не отнимало радио у уже подключённых датчиков.
inline constexpr uint16_t kScanIntervalMs = 100;
inline constexpr uint16_t kScanWindowSearchMs = 99;
// Новый проход очищает результаты и фильтр дубликатов, в том числе после backoff.
inline constexpr uint32_t kScanSearchMs = 2000;
inline constexpr uint16_t kScanWindowBackgroundMs = 30;
inline constexpr uint32_t kScanBurstMs = 5000;
inline constexpr uint32_t kScanPauseMs = 10000;
static_assert(kScanSearchMs > 0 && kScanBurstMs > 0, "Scan duration must be finite");

// Повторное подключение после неудачи: пауза удваивается от min до max, мс.
inline constexpr uint32_t kConnectBackoffMinMs = 2000;
inline constexpr uint32_t kConnectBackoffMaxMs = 60000;

// Как часто выводить строку `# stats` со счётчиками потерь, мс.
inline constexpr uint32_t kStatsIntervalMs = 60000;
