#pragma once

#include <cppkit/net/Platform.h>

namespace cppkit::net {

// RAII owner of a socket file descriptor.
class Socket {
 public:
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

 public:
  explicit Socket(socket_t fd) noexcept : fd_(fd) {}
  ~Socket();

  Socket(Socket&& other) noexcept;
  Socket& operator=(Socket&& other) noexcept;

  socket_t fd() const noexcept { return fd_; }
  bool valid() const noexcept { return fd_ != k_invalid_socket; }

  // Gives up ownership and returns the fd. The caller must close it.
  socket_t release() noexcept;

  void shutdown_write();

 private:
  socket_t fd_ = k_invalid_socket;
};

}  // namespace cppkit::net