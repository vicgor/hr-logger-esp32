// Запись CSV: в USB CDC всегда, на microSD — если карта найдена.
//
// После инициализации в Serial пишет только hr_writer. Сообщения из других задач
// (loop и callback NimBLE) идут через log_event() и выводятся в poll(), поэтому
// строка `#` не может вклиниться в середину строки CSV.
#pragma once

#include <cstddef>
#include "recording.h"

namespace storage {

void begin();
// Только из hr_writer: строка CSV без '\n'.
void write_line(const char* line, size_t len);
// Из любой задачи, не блокирует: служебная строка, обычно начинается с "# ".
// Если очередь сообщений полна, строка теряется и учитывается в счётчике.
void log_event(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void poll();  // вывод служебных строк и периодический flush
bool has_sd();
const hrlog::RecordingStats& stats();  // Writer only.

}  // namespace storage
