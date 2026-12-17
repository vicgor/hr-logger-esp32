#pragma once

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hrlog {
// Both the native test and ESP32 VFS use the same exclusive-open policy.
inline int create_session(const char* path) {
  const int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0) return -1;
  struct stat info{};
  if (::fstat(fd, &info) == 0 && info.st_size == 0) return fd;
  ::close(fd);
  return -1;
}
}  // namespace hrlog
