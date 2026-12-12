// Запись CSV: в USB CDC всегда, на microSD — если карта найдена.
#pragma once

#include <cstddef>

namespace storage {

void begin();
void write_line(const char* line, size_t len);
void poll();  // периодический flush
bool has_sd();

}  // namespace storage
