#pragma once

#include "recording.h"

namespace hrlog {
enum class Startup : uint8_t { Init, Ready, QueueError, WriterError, BleError };

struct Recorder {
  Startup startup = Startup::Init;
  SdState sd = SdState::Unavailable;
  UsbState usb = UsbState::Offline;
  bool written = false, format_error = false;

  bool no_output() const { return sd != SdState::Active && usb != UsbState::Active; }

  void update(const RecordingStats& stats) {
    sd = stats.sd;
    written = stats.sd_rows || stats.usb_rows;
    usb = stats.usb;
    format_error = stats.format_errors != 0;
  }

  const char* title() const {
    switch (startup) {
      case Startup::Init: return "INIT";
      case Startup::QueueError: return "ERR QUEUE";
      case Startup::WriterError: return "ERR WRITER";
      case Startup::BleError: return "ERR BLE";
      case Startup::Ready:
        if (no_output()) return "ERROR";
        if (sd != SdState::Active || usb == UsbState::ShortWrite || format_error) return "WARN";
        return written ? "REC" : "READY";
    }
    return "ERROR";
  }

  const char* output() const {
    if (startup == Startup::Init) return "";
    if (no_output()) return "NO OUTPUT";
    if (format_error) return "CSV ERROR";
    if (sd == SdState::WriteFailed) return "SD ERROR";
    if (sd == SdState::OpenFailed) return "SD OPEN ERR";
    if (sd == SdState::Unavailable) return "USB only";
    if (usb == UsbState::ShortWrite) return "USB ERROR";
    return usb == UsbState::Active ? "USB + SD" : "SD only";
  }
};

struct Row {
  bool online = false;
  int64_t since = 0, received = 0, rr_time = 0;
  unsigned hr = 0, rr = 0;
  static constexpr int64_t fresh_us = 3000000;

  void connect(bool connected, int64_t now) {
    *this = {};
    online = connected;
    since = now;
  }

  void measure(int64_t time, const HrmPacket& packet) {
    if (!online || time < since || time < received) return;
    received = time;
    hr = packet.hr;
    if (!hr || packet.rr_count) {
      const float last = packet.rr_count ? packet.rr_ms[packet.rr_count - 1] : 0;
      const bool valid = hr && last > 0 && last < 65535 * 1000.0f / 1024;
      rr = valid ? unsigned(last + 0.5f) : 0;
      rr_time = valid ? time : 0;
    }
  }

  bool fresh(int64_t now) const { return online && received && now - received <= fresh_us; }
  bool show_rr(int64_t now) const {
    return fresh(now) && hr && rr_time && now - rr_time <= fresh_us;
  }
  const char* label(int64_t now) const {
    return !online ? "OFF" : !fresh(now) ? "WAIT" : !hr ? "NO HR" : "LIVE";
  }
};
}  // namespace hrlog
