#pragma once

#include "csv_row.h"

namespace hrlog {
enum class UsbState : uint8_t { Offline, Active, ShortWrite };
enum class SdState : uint8_t { Unavailable, OpenFailed, Active, WriteFailed };

// A short USB write may have sent a prefix without its line terminator.
// Restore the boundary before sending any subsequent CSV or diagnostic line.
struct LineWriter {
  bool interrupted = false;

  template <typename Write>
  size_t send(const uint8_t* bytes, size_t length, Write write) {
    constexpr uint8_t newline = '\n';
    if (interrupted && write(&newline, 1) != 1) return 0;
    const auto count = write(bytes, length);
    interrupted = count != 0 && count != length;
    return count;
  }
};

// Reserve room for a possible separator after an interrupted USB write.
inline bool diagnostic_fits(int available, size_t length, bool interrupted) {
  return available > 0 && size_t(available) >= length + size_t(interrupted);
}

struct RecordingStats {
  SdState sd = SdState::Unavailable;
  uint32_t rows = 0, format_errors = 0;
  uint32_t sd_rows = 0, sd_errors = 0;
  uint32_t sd_synced = 0, sync_errors = 0;
  uint32_t usb_rows = 0, usb_short = 0, usb_offline = 0;
  UsbState usb = UsbState::Offline;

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

  void sync_result(bool ok) {
    if (ok) {
      sd_synced = sd_rows;
    } else {
      ++sync_errors;
      ++sd_errors;
      sd = SdState::WriteFailed;
    }
  }

  void usb_result(bool online, size_t written, size_t expected, bool header) {
    if (!online) {
      usb = UsbState::Offline;
      ++usb_offline;
    } else if (written != expected) {
      usb = UsbState::ShortWrite;
      ++usb_short;
    } else {
      usb = UsbState::Active;
      if (!header) ++usb_rows;
    }
  }
};
}  // namespace hrlog
