// Скопируйте в include/secrets.h (файл в .gitignore) для синхронизации времени по SNTP.
// Без secrets.h колонка wall_time остаётся пустой, t пишется всегда.
#pragma once

#define WIFI_SSID "my-wifi"
#define WIFI_PASSWORD "secret"
#define NTP_SERVER "pool.ntp.org"
