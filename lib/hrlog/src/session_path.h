#pragma once

#include <cstdio>

namespace hrlog {

// A full card namespace must never select an existing session for writing.
template <typename Exists>
bool next_session_path(char (&path)[16], Exists exists) {
  for (int i = 1; i <= 9999; ++i) {
    std::snprintf(path, sizeof(path), "/hr_%04d.csv", i);
    if (!exists(path)) return true;
  }
  path[0] = '\0';
  return false;
}

}  // namespace hrlog
