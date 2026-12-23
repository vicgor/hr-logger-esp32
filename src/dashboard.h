#pragma once

#include "display_model.h"

namespace dashboard {
int stack_min_free();
void begin(int64_t start_us);
void connection(size_t slot, bool online);
void measurement(size_t slot, int64_t time_us, const hrlog::HrmPacket& packet);
void startup(hrlog::Startup phase);
void status(uint32_t errors, const hrlog::RecordingStats& stats);
}  // namespace dashboard
