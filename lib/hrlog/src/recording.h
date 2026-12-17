#pragma once

#include "csv_row.h"

namespace hrlog {
enum class SdState : uint8_t { Unavailable, OpenFailed, Active, WriteFailed };

struct RecordingStats {
  SdState sd = SdState::Unavailable;
  uint32_t rows = 0, format_errors = 0;
  uint32_t sd_rows = 0, sd_errors = 0;
  uint32_t usb_rows = 0, usb_short = 0, usb_offline = 0;
  bool usb_ok = false;

  bool accept(size_t length) {
    if (!length || length >= kCsvCapacity) {
      ++format_errors;
      return false;
    }
    ++rows;
    return true;
  }

  void sd_result(size_t written, size_t expected, bool header) {
    if (written != expected) {
      ++sd_errors;
      sd = SdState::WriteFailed;
    } else if (!header) {
      ++sd_rows;
    }
  }

  void usb_result(bool online, size_t written, size_t expected, bool header) {
    usb_ok = online && written == expected;
    if (!online) ++usb_offline;
    else if (!usb_ok) ++usb_short;
    else if (!header) ++usb_rows;
  }
};
}  // namespace hrlog
