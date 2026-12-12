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
inline constexpr SensorSpec kSensors[] = {
    {"h10", "Polar H10", nullptr},
    {"verity", "Polar Sense", nullptr},
    {"scosche", "RHYTHM+", nullptr},
    // Часы в режиме трансляции. Имена зависят от модели и приложения,
    // уточните их сканированием (вывод "scan:" в мониторе порта).
    {"garmin", "Forerunner", nullptr},
    {"apple_watch", "heart-watch", nullptr},  // HeartCast, прямой режим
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
