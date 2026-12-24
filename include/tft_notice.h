#pragma once

#include <cstdio>
#include "display_model.h"
#include "tft_layout.h"

namespace tft_ui {
struct Loss {
  uint32_t dropped, truncated, errors;
};

struct Notice {
  char text[48];
  uint16_t color;

  Notice(const char* value, uint16_t ink) : color(ink) {
    std::snprintf(text, sizeof(text), "%s", value);
  }
};

inline Notice notice(const hrlog::Recorder& recorder, bool available, Loss loss) {
  using hrlog::Startup;
  if (recorder.startup == Startup::Init) return {"STARTING", kMuted};
  if (recorder.startup != Startup::Ready) return {recorder.title(), kError};
  if (recorder.no_output()) return {"NOT RECORDING", kError};
  if (loss.dropped || loss.truncated || loss.errors) {
    Notice result{"", kWarn};
    std::snprintf(result.text, sizeof(result.text), "LOSS q:%lu t:%lu p:%lu",
                  static_cast<unsigned long>(loss.dropped),
                  static_cast<unsigned long>(loss.truncated),
                  static_cast<unsigned long>(loss.errors));
    return result;
  }
  if (recorder.sd == hrlog::SdState::Unavailable) return {"NO SD - MARKERS OFF", kWarn};
  if (recorder.sd != hrlog::SdState::Active) return {"USB ONLY - MARKERS OFF", kWarn};
  if (!available) return {"MARKERS OFF", kWarn};
  return {"Events: 00", 0xffff};
}
}  // namespace tft_ui
