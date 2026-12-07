#include <cppkit/net/Socket.h>

#include <cppkit/net/SocketsOps.h>

namespace cppkit::net {

Socket::~Socket() {
  if (fd_ != k_invalid_socket) {
    sockets::close(fd_);
  }
}

Socket::Socket(Socket&& other) noexcept : fd_(other.release()) {}

Socket& Socket::operator=(Socket&& other) noexcept {
  if (this != &other) {
    if (fd_ != k_invalid_socket) {
      sockets::close(fd_);
    }
    fd_ = other.release();
  }
  return *this;
}

socket_t Socket::release() noexcept {
  const socket_t fd = fd_;
  fd_ = k_invalid_socket;
  return fd;
}

void Socket::shutdown_write() {
  sockets::shutdown_write(fd_);
}

}  // namespace cppkit::net