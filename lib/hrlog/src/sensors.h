#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace hrlog {
struct SensorSpec {
  const char* label;
  const char* name_prefix;
  const char* address;
};

constexpr uint64_t kInvalidMac = UINT64_MAX;
constexpr uint64_t mac(const char* text) {
  if (!text) return kInvalidMac;
  uint64_t value = 0;
  for (int i = 0; i < 17; ++i) {
    char c = text[i];
    if (i % 3 == 2) {
      if (c != ':') return kInvalidMac;
      continue;
    }
    if (c >= 'A' && c <= 'F') c += 'a' - 'A';
    if (c >= '0' && c <= '9') value = value * 16 + c - '0';
    else if (c >= 'a' && c <= 'f') value = value * 16 + c - 'a' + 10;
    else return kInvalidMac;
  }
  return text[17] ? kInvalidMac : value;
}

constexpr bool valid_label(const char* label) {
  if (!label || !*label) return false;
  for (size_t i = 0; label[i]; ++i) {
    if (i >= 15 || label[i] < 33 || label[i] > 126 ||
        label[i] == ',' || label[i] == '"') return false;
  }
  return true;
}

template <size_t N>
constexpr bool valid_sensors(const SensorSpec (&spec)[N]) {
  for (size_t i = 0; i < N; ++i) {
    const auto& s = spec[i];
    if (!valid_label(s.label)) return false;
    if (s.address ? mac(s.address) == kInvalidMac : !s.name_prefix || !*s.name_prefix)
      return false;
    for (size_t j = 0; j < i; ++j) {
      if (s.address && mac(s.address) == mac(spec[j].address)) return false;
      size_t k = 0;
      while (s.label[k] && s.label[k] == spec[j].label[k]) ++k;
      if (s.label[k] == spec[j].label[k]) return false;
    }
  }
  return true;
}

// The controller begins an attempt. A disconnect from the BLE task cancels
// the attempt even if the controller has not returned from subscribe yet.
class LinkState {
  enum class Phase : uint8_t { Idle, Connecting, Active };
  std::atomic<Phase> phase{Phase::Idle};

 public:
  void begin() { phase = Phase::Connecting; }
  void cancel() { phase = Phase::Idle; }
  bool connecting() const { return phase == Phase::Connecting; }
  bool active() const { return phase == Phase::Active; }
  bool confirm() {
    Phase expected = Phase::Connecting;
    return phase.compare_exchange_strong(expected, Phase::Active);
  }
};

inline uint64_t address_from_le(const uint8_t (&bytes)[6]) {
  uint64_t value = 0;
  for (int i = 5; i >= 0; --i) value = value * 256 + bytes[i];
  return value;
}

struct Peer {
  uint64_t address = kInvalidMac;
  uint8_t type = 0;
};

template <size_t N>
struct Bindings {
  Peer peers[N]{};

  // Reserved addresses cannot fall through to a different prefix slot.
  int select(const SensorSpec (&spec)[N], Peer peer, const char* name,
             const bool (&available)[N]) const {
    if (peer.address == kInvalidMac) return -1;
    for (size_t i = 0; i < N; ++i) {
      if (peers[i].address == peer.address)
        return available[i] && peers[i].type == peer.type ? int(i) : -1;
      if (mac(spec[i].address) == peer.address)
        return available[i] && peers[i].address == kInvalidMac ? int(i) : -1;
    }
    for (size_t i = 0; i < N; ++i) {
      const auto* prefix = spec[i].name_prefix;
      if (available[i] && !spec[i].address && peers[i].address == kInvalidMac &&
          prefix && std::strncmp(name, prefix, std::strlen(prefix)) == 0) return int(i);
    }
    return -1;
  }

  bool confirm(size_t slot, Peer peer, LinkState& link) {
    if (!link.confirm()) return false;
    subscribed(slot, peer, true);
    return true;
  }

  void subscribed(size_t slot, Peer peer, bool success) {
    if (success && peers[slot].address == kInvalidMac) peers[slot] = peer;
  }
};
}  // namespace hrlog
