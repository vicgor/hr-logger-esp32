# ESP32-S3 как регистратор нескольких датчиков пульса

Задача: одно устройство подключает сразу несколько датчиков (Polar H10, Verity Sense, Scosche, часы в режиме трансляции) и пишет их пульс и RR по общим часам. Формат записи — CSV, который сразу открывает `hr-compare analyze`.

## Вывод

Вариант рабочий и простой по железу, если ограничиться Bluetooth LE:

- На PlatformIO + Arduino прошивка держит до 5 датчиков: готовое Arduino-ядро ESP32-S3 собрано с `CONFIG_BT_CTRL_BLE_MAX_ACT=6`, и одна «активность» уходит на сканирование. Этого хватает на H10, два оптических датчика и двое часов.
- Сам чип поддерживает до 9 одновременных BLE-подключений, но этот предел доступен только на ESP-IDF со своим `sdkconfig`.
- Часы удобно подключать через их режим трансляции пульса по BLE: у Garmin он встроен, на Apple Watch нужно стороннее приложение.
- ANT+ без дополнительного модуля не получится.

Главное преимущество перед `hr-compare record` на ноутбуке: устройство размером с коробок можно носить на поясе на улице. Главное ограничение: момент прихода уведомления по BLE — это не момент удара. Задержку пульса при этом измерить можно, а вот точное время удара даёт только RR или ЭКГ.

## Что поддерживает ESP32-S3

| Возможность | Состояние | Источник |
|---|---|---|
| BLE-подключений одновременно | до 9 на ESP-IDF (NimBLE и Bluedroid); всего 10 «активностей», включая сканирование. В готовом Arduino-ядре — 5 (`BLE_MAX_ACT=6`) | [ESP-IDF Multi-Connection Guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/ble/ble-multiconnection-guide.html), [Kconfig](https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32s3/api-reference/kconfig-reference.html) |
| Настройка | `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` (по умолчанию 3) и `BT_CTRL_BLE_MAX_ACT` | [Kconfig](https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32s3/api-reference/kconfig-reference.html) |
| Arduino-стек | NimBLE-Arduino поддерживает ESP32-S3, лимит подключений меняется в `nimconfig.h` | [NimBLE-Arduino](https://registry.platformio.org/libraries/h2zero/NimBLE-Arduino) |
| Пример центрального устройства | `examples/bluetooth/nimble/blecent` | [ESP-IDF](https://github.com/espressif/esp-idf/tree/master/examples/bluetooth/nimble/blecent) |
| ANT+ | встроенного нет: радио S3 умеет только Wi-Fi и BLE 5. Нужен USB-стик ANT+ (USB host) или модуль nRF24AP2 / nRF52 по UART | [smartfitness-bridge](https://github.com/hubwerk/smartfitness-bridge/blob/main/docs/hardware-decisions.md), [FreeFitness](https://github.com/tao-j/FreeFitness/blob/main/mcu/README.md) |

Число подключений ограничено и памятью: каждый слот резервирует RAM ([Espressif](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/ble/ble-multiconnection-guide.html)). Если в прошивке включён Wi-Fi (синхронизация времени, выгрузка файлов), лучше заложить запас и проверить стабильность на всех 5 подключениях, а на ESP-IDF — на 6 и больше.

## Какие датчики и что с них можно получить

| Источник | Как подключается | Данные | Замечания |
|---|---|---|---|
| Polar H10 | стандартный сервис пульса `0x180D` / `0x2A37` | ЧСС + RR | H10 держит 2 BLE-подключения + ANT+ одновременно ([руководство Polar](https://support.polar.com/e_manuals/h10-heart-rate-sensor/polar-h10-user-manual-english/manual.pdf)) |
| Polar H10, ЭКГ | сервис PMD `FB005C80-…`, запуск через Control Point | ЭКГ 130 Гц (фактически ~129,7 Гц), µV, с меткой времени датчика | PMD принимает только одного клиента ([PolarLab](https://github.com/migalella/PolarLab/blob/main/docs/PROTOCOL.md)) |
| Polar Verity Sense | `0x2A37` + PMD | ЧСС, PPI, сырой PPG 55 или 135 Гц, ACC | PPI годится только в покое ([Polar BLE SDK](https://github.com/danadrianmirea/polar-ble-sdk), [Polar-Python-SDK](https://github.com/PhelaPoscam/Polar-Python-SDK)) |
| Scosche Rhythm+ и другие BLE-датчики | `0x2A37` | ЧСС, иногда RR | у оптики RR обычно нет или он неточный |
| Часы Garmin | встроенная трансляция пульса по BLE на время тренировки | ЧСС раз в секунду с оптики часов, если ремень не сопряжён | меню трансляции: [Garmin](https://support.garmin.com/hr-HR/?faq=Zj1947s6pqAHzBCAhLhrC9) |
| Apple Watch | приложение-транслятор: HeartCast, BlueHeart, Echo | ЧСС с оптики часов по стандартному профилю пульса | watchOS сама не транслирует `0x180D`. HeartCast умеет передавать прямо с часов или через iPhone ([HeartCast](https://apps.apple.com/my/app/heartcast/id6793928544?platform=watch), [BlueHeart](https://apps.apple.com/us/app/blueheart-bluetooth-heart-rate/id1485503543)) |

Трансляция с часов — это значение, которое часы выдают наружу. Оно может отличаться от того, что они пишут в FIT или Apple Health, и включает собственную задержку передачи. Для оценки «что показывают часы» это даже точнее, но в отчёте это нужно оговаривать.

Типичная сборка для вашей задачи:

- H10: ЧСС + RR, опционально ЭКГ;
- Verity Sense или Scosche;
- Garmin в режиме трансляции;
- Apple Watch через HeartCast.

Это 4 подключения, в пределах лимита с запасом.

## Архитектура прошивки

```
┌──────────── ESP32-S3 ────────────┐
│ NimBLE central                    │
│  ├ сканер: белый список MAC/имён  │
│  ├ слот 1..N: подписка 0x2A37     │──► очередь FreeRTOS ──► задача записи ──► microSD (CSV)
│  └ H10: PMD ECG (опц.)            │                       └─► USB CDC (живой поток)
│ esp_timer (мкс, монотонно)        │
│ SNTP по Wi-Fi или RTC → UTC       │
│ кнопка: метка события             │
└───────────────────────────────────┘
```

- **Callback уведомления.** Только ставит в очередь запись `{t_us, slot, raw bytes}`. Разбор и запись на карту идут в отдельной задаче, чтобы не задерживать стек BLE.
- **Разбор `0x2A37`.**
  - Байт флагов: бит 0 — формат ЧСС (8 или 16 бит), биты 1–2 — контакт с кожей, бит 4 — есть RR.
  - RR передаются в единицах 1/1024 с, переводятся в мс как `rr * 1000 / 1024`.
- **Переподключение.** По событию разрыва связи — снова сканирование и подключение к тому же MAC. Пропуск отмечается в журнале событий.
- **Параметры соединения.** Интервал 30–50 мс достаточен для ЧСС и RR. Для ЭКГ H10 нужен меньший интервал и MTU ≥ 232.
- **Хранение.** microSD по SDMMC или SPI, файл на сессию, `fflush` раз в 1–2 с. Объём мизерный: ЧСС + RR от 5 датчиков — около 1 МБ в час, ЭКГ H10 — ещё примерно 3–4 МБ в час в CSV.
- **Синхронизация времени.**
  - Монотонное время `esp_timer_get_time()` пишется в каждую строку.
  - UTC берётся один раз при старте: по SNTP через Wi-Fi или с модуля RTC (DS3231), если Wi-Fi нет.
  - Расхождение часов разных датчиков не важно: все отсчёты получают метку одного таймера ESP32.

## Формат записи: совместимость с hr-compare

Прошивка пишет тот же CSV, что и `hr-compare record`:

```csv
t,wall_time,device,hr,rr_ms,contact
12.4834,2026-12-12T09:15:02.483+00:00,h10,128,468.8;470.7,1
12.7310,2026-12-12T09:15:02.731+00:00,scosche,126,,
13.0020,2026-12-12T09:15:03.002+00:00,garmin,124,,
```

- `t` — секунды от старта по `esp_timer`, четыре знака после точки (0,1 мс).
- `wall_time` — UTC с миллисекундами и смещением `+00:00`; пусто без синхронизации времени.
- `device` — метка из конфигурации: `h10`, `verity`, `scosche`, `garmin`, `apple_watch`.
- `rr_ms` — RR через `;`, как в уведомлении.

После этого анализ без изменений: `uv run hr-compare analyze session.csv --ref-label h10`. ЭКГ лучше писать в отдельный файл `ecg_h10.csv` (`t_device_ns`, `t_us`, `uv`): это заготовка для будущей проверки RR по R-зубцам.

## Скелет ключевой части (NimBLE-Arduino, PlatformIO)

```cpp
// platformio.ini: board = esp32-s3-devkitc-1, lib_deps = h2zero/NimBLE-Arduino
#include <NimBLEDevice.h>
struct Sample { int64_t t_us; uint8_t slot; uint8_t len; uint8_t data[20]; };
static QueueHandle_t q;
static const char* LABELS[] = {"h10", "verity", "garmin", "apple_watch"};

static void onHr(NimBLERemoteCharacteristic* c, uint8_t* d, size_t n, bool) {
  Sample s{esp_timer_get_time(), (uint8_t)(uintptr_t)c->getRemoteService()->getClient()->getConnId(),
           (uint8_t)min(n, sizeof(s.data))};
  memcpy(s.data, d, s.len);
  xQueueSend(q, &s, 0);                     // в callback — ничего тяжёлого
}

static void parseHr(const Sample& s, FILE* f) {
  uint8_t fl = s.data[0]; size_t i = 1;
  uint16_t hr = (fl & 1) ? s.data[i] | (s.data[i+1] << 8) : s.data[i];
  i += (fl & 1) ? 2 : 1;
  if (fl & 0x08) i += 2;                    // energy expended
  char rr[96] = ""; size_t p = 0;
  for (; (fl & 0x10) && i + 1 < s.len; i += 2) {
    uint16_t v = s.data[i] | (s.data[i+1] << 8);
    p += snprintf(rr + p, sizeof(rr) - p, "%s%.1f", p ? ";" : "", v * 1000.0 / 1024.0);
  }
  int contact = (fl & 0x04) ? ((fl & 0x02) ? 1 : 0) : -1;
  // wall_time = utc_at_boot + t_us; slot→label по таблице подключений
  fprintf(f, "%.3f,%s,%s,%u,%s,%s\n", s.t_us / 1e6, isoTime(s.t_us), labelFor(s.slot), hr, rr,
          contact < 0 ? "" : (contact ? "1" : "0"));
}
```

Ещё нужно: сканер с белым списком, таблица `connId → метка`, задача записи (`xQueueReceive` → `parseHr` → периодический `fflush`), SNTP или RTC при старте, кнопка для меток событий. Для ЭКГ H10 — запись в PMD Control Point `02 00 00 01 82 00 01 01 0E 00` (ECG, 130 Гц, 14 бит) и разбор кадров `0x00` по 3 байта на отсчёт ([PolarLab](https://github.com/migalella/PolarLab/blob/main/docs/PROTOCOL.md)).

## Железо

| Компонент | Зачем |
|---|---|
| Плата ESP32-S3 с PSRAM (DevKitC-1 N8R8 или аналог) | запас RAM на 6+ подключений и буферы |
| Слот microSD (на плате или модуль SPI) | запись без телефона |
| RTC DS3231 (опц.) | UTC без Wi-Fi |
| Кнопка + светодиод | метки событий, статус подключений |
| Аккумулятор 500–1000 мА·ч + зарядка | 3–6 ч записи на поясе |
| USB-стик ANT+ или nRF24AP2 (опц.) | только если нужен ANT+ (например, Garmin HRM без BLE) |

## Риски и что проверить на прототипе

1. **Привязка к ремню.** H10 уже подключённый к Garmin по BLE может не отдать второе BLE-подключение. Для Garmin используйте ANT+, для ESP32 — BLE.
2. **ЭКГ H10.** PMD принимает только одного клиента: Polar Beat/Flow на телефоне должны быть закрыты.
3. **Трансляция с часов.**
   - Garmin транслирует только во время тренировки или в режиме трансляции.
   - HeartCast/BlueHeart в режиме «через iPhone» добавляют лишнее звено и задержку.
   - Нужно отдельно измерить задержку самой трансляции.
4. **Стабильность.**
   - 4–6 подключений вместе с Wi-Fi: проверить на часовой записи, считая пропуски по `t`.
   - Если Wi-Fi мешает, включать его только для SNTP при старте, а потом выключать.
5. **Время прихода против времени удара.** Нужно оценить разброс доставки уведомлений, например по H10: период уведомлений против суммы RR. Он входит в погрешность задержки, как и сейчас в `hr-compare record`.

## План работ

1. Прототип на NimBLE-Arduino: H10 + один BLE-датчик, вывод CSV в USB CDC, проверка в `hr-compare analyze`.
2. microSD, переподключение, SNTP/RTC, кнопка меток.
3. Garmin-трансляция и HeartCast как отдельные метки, тест 4–6 подключений на 60 мин.
4. ЭКГ H10 по PMD в отдельный файл.
5. (Опц.) ANT+ через USB-стик, если нужны датчики только с ANT+.

Код можно держать в отдельном репозитории `hr-logger-esp32` (PlatformIO) или в каталоге `firmware/` проекта `hr-compare`. Общий формат CSV тогда фиксируется одним тестом на парсер.
