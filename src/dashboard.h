#pragma once

#include "hrm.h"

namespace dashboard {
void begin(int64_t start_us);
void connection(size_t slot, bool online);
void measurement(size_t slot, int64_t time_us, const hrlog::HrmPacket& packet);
void status(uint32_t errors, bool sd);
}  // namespace dashboard
