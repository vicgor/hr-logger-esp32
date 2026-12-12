# hr-logger-esp32

[![CI](https://github.com/vicgor/hr-logger-esp32/actions/workflows/ci.yml/badge.svg)](https://github.com/vicgor/hr-logger-esp32/actions/workflows/ci.yml)

Прошивка для ESP32-S3, которая одновременно записывает ЧСС и RR с нескольких BLE-датчиков пульса: Polar H10, Verity Sense, Scosche Rhythm+ и часов в режиме трансляции. Все записи получают метку одного таймера, а CSV совпадает с форматом [`hr-compare`](https://github.com/vicgor/hr-compare) `record`, поэтому файлы сразу подходят для `hr-compare analyze`.

Статус: скелет. Сборка и тесты разбора проходят, на реальных датчиках прошивка ещё не проверялась.

## Что умеет

- Сканирует BLE и подключается к датчикам из `include/app_config.h`, которые объявляют Heart Rate Service (`0x180D`).
- Подписывается на `0x2A37` и разбирает ЧСС, RR (1/1024 с → мс) и контакт с кожей.
- После разрыва связи переподключается автоматически.
- Пишет CSV в USB CDC (монитор порта) и, если карта найдена, на microSD (`/hr_0001.csv`, …).
- Время UTC (опционально) синхронизирует один раз при старте по SNTP через Wi-Fi, затем выключает Wi-Fi.

Формат строки:

```csv
t,wall_time,device,hr,rr_ms,contact
12.4834,2026-12-12T09:15:02.483+00:00,h10,128,468.8;470.7,1
```

- `t` — секунды от старта сессии по `esp_timer`.
- `wall_time` пуст без синхронизации времени. Для `analyze` он не нужен.
- Служебные строки в мониторе порта начинаются с `#`. На карту они не пишутся.

## Требования

- Плата ESP32-S3, по умолчанию `esp32-s3-devkitc-1`.
- Модуль microSD по SPI (опционально). Выводы задаются в `include/app_config.h`.
- [PlatformIO Core](https://platformio.org/): `uv tool install platformio`.

## Запуск

```bash
pio run -e esp32s3                  # сборка
pio run -e esp32s3 -t upload        # прошивка
pio device monitor -e esp32s3 > session.csv   # запись через USB
pio test -e native                  # тесты разбора и CSV на компьютере
```

Если записываете через USB, оставьте в `session.csv` только заголовок и строки данных: `grep -E '^(t,|[0-9])' session.csv > clean.csv`. Фильтр убирает и служебные строки `#` прошивки, и сообщения самого `pio device monitor`. Затем запустите анализ:

```bash
uv run --project ../hr-compare hr-compare analyze clean.csv --ref-label h10
```

## Настройка

- **Датчики:** массив `kSensors` в `include/app_config.h`.
  - `label` — метка в колонке `device`.
  - `name_prefix` — начало имени в рекламе BLE.
  - `address` — MAC, если нужен конкретный экземпляр.
  - Реальные имена видны в строках `# scan:` монитора порта.
- **Время:** скопируйте `include/secrets.example.h` в `include/secrets.h` и укажите Wi-Fi. Файл `secrets.h` в `.gitignore`.
- **Часы как датчики:**
  - Garmin — включите трансляцию пульса на часах.
  - Apple Watch — запустите HeartCast (прямой режим, имя `heart-watch`) или BlueHeart.
  - Трансляция с часов включает собственную задержку передачи.

## Ограничения

- **Не больше 5 датчиков.**
  - Готовое Arduino-ядро ESP32-S3 собрано с `CONFIG_BT_CTRL_BLE_MAX_ACT=6`: сканирование + подключения.
  - Поэтому `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=5`, а `static_assert` не даст собрать прошивку с бо́льшим `kSensors`.
  - Для 6–9 подключений нужна сборка на ESP-IDF со своим `sdkconfig`.
- **Время уведомления — не время удара.** Задержка уведомлений зависит от интервала соединения (30–50 мс). Точное время ударов дают только RR.
- **ANT+ не поддерживается.** У ESP32-S3 нет радио ANT+.
- **H10 и Garmin.** Если H10 уже подключён к часам по BLE, второго подключения может не хватить. Подключайте часы к ремню по ANT+.

## Структура

| Путь | Назначение |
|---|---|
| `lib/hrlog/` | разбор `0x2A37` и формат CSV, без зависимостей от Arduino |
| `src/ble_central.*` | сканирование, подключение, подписка, переподключение |
| `src/storage.*` | вывод в USB CDC и на microSD |
| `src/wallclock.*` | SNTP при старте |
| `test/test_hrlog/` | Unity-тесты для `native` |
| `docs/research.md` | исследование: лимиты, протоколы, железо, план |

## Дальше

1. Проверка на H10 + одном оптическом датчике, сверка с `hr-compare record`.
2. Кнопка меток событий и светодиод статуса.
3. ЭКГ H10 по Polar PMD в отдельный файл.
4. Длительный тест 4–5 подключений, счётчик потерь очереди.
