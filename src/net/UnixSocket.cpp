#include <cppkit/net/UnixSocket.h>

#include <cppkit/net/SocketsOps.h>

#include <chrono>
#include <stdexcept>
#include <system_error>

namespace cppkit::net {

UnixSocket::UnixSocket() : fd_(sockets::create_unix_nonblocking()) {}

void UnixSocket::bind(const UnixAddress& address) { sockets::bind(fd_, address); }

void UnixSocket::listen(int backlog) { sockets::listen(fd_, backlog); }

void UnixSocket::connect(const UnixAddress& address) {
  const int rc = sockets::connect(fd_, address);
  if (rc == 0) {
    return;
  }

  const int error = sockets::last_error();
  if (!sockets::is_in_progress(error)) {
    throw std::system_error(sockets::make_error_code(error), "UnixSocket::connect");
  }

  fd_set writefds;
  FD_ZERO(&writefds);
  FD_SET(fd_, &writefds);
  timeval timeout{5, 0};
#ifdef _WIN32
  const int max_fd_plus_one = 0;
#else
  const int max_fd_plus_one = static_cast<int>(fd_) + 1;
#endif
  const int ready = ::select(max_fd_plus_one, nullptr, &writefds, nullptr, &timeout);
  if (ready == 0) {
    throw std::runtime_error("UnixSocket::connect timed out");
  }
  if (ready < 0) {
    throw std::system_error(sockets::make_error_code(sockets::last_error()),
                            "UnixSocket::connect select");
  }

  int socket_error = 0;
  socklen_t length = static_cast<socklen_t>(sizeof(socket_error));
  if (::getsockopt(fd_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socket_error), &length) <
      0) {
    throw std::system_error(sockets::make_error_code(sockets::last_error()),
                            "UnixSocket::connect getsockopt");
  }
  if (socket_error != 0) {
    throw std::system_error(sockets::make_error_code(socket_error), "UnixSocket::connect");
  }
}

UnixSocket UnixSocket::accept(UnixAddress* peer_address) {
  const socket_t fd = sockets::accept(fd_, peer_address);
  if (fd == k_invalid_socket) {
    return UnixSocket(InvalidTag{});
  }
  return UnixSocket(fd, AdoptTag{});
}

io_size UnixSocket::send(const void* data, std::size_t len) {
  return sockets::write(fd_, data, len);
}

io_size UnixSocket::receive(void* data, std::size_t len) { return sockets::receive(fd_, data, len); }

UnixAddress UnixSocket::local_address() const { return sockets::get_unix_local_addr(fd_); }

UnixAddress UnixSocket::peer_address() const { return sockets::get_unix_peer_addr(fd_); }

void UnixSocket::shutdown_write() { sockets::shutdown_write(fd_); }

void UnixSocket::close() noexcept {
  sockets::close(fd_);
  fd_ = k_invalid_socket;
}

}  // namespace cppkit::net
