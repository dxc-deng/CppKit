#include <cppkit/net/UdpSocket.h>

#include <cppkit/net/SocketsOps.h>

namespace cppkit::net {

UdpSocket::UdpSocket(int family) : fd_(sockets::create_udp_nonblocking(family)) {}

void UdpSocket::bind(const InetAddress& address) { sockets::bind(fd_, address); }

InetAddress UdpSocket::local_address() const { return sockets::get_local_addr(fd_); }

void UdpSocket::set_reuse_addr(bool on) { sockets::set_reuse_addr(fd_, on); }

void UdpSocket::set_broadcast(bool on) { sockets::set_broadcast(fd_, on); }

io_size UdpSocket::send_to(const void* data, std::size_t len, const InetAddress& address) {
  return sockets::send_to(fd_, data, len, address);
}

io_size UdpSocket::receive_from(void* data, std::size_t len, InetAddress* peer_address) {
  return sockets::receive_from(fd_, data, len, peer_address);
}

Result<std::size_t> UdpSocket::try_send_to(const void* data, std::size_t len,
                                           const InetAddress& address) {
  if (!valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "UdpSocket is closed");
  }

  while (true) {
    const io_size n = sockets::send_to(fd_, data, len, address);
    if (n >= 0) {
      return static_cast<std::size_t>(n);
    }
    const int error = sockets::last_error();
    if (sockets::is_interrupted(error)) {
      continue;
    }
    if (sockets::is_would_block(error)) {
      return cppkit::fail(cppkit::errc::k_overflow, "UDP send would block");
    }
    return cppkit::fail(sockets::make_error_code(error), "UDP send");
  }
}

Result<std::optional<io_size>> UdpSocket::try_receive_from(void* data, std::size_t len,
                                                           InetAddress* peer_address) {
  if (!valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "UdpSocket is closed");
  }

  while (true) {
    const io_size n = sockets::receive_from(fd_, data, len, peer_address);
    if (n >= 0) {
      return std::optional<io_size>(n);
    }
    const int error = sockets::last_error();
    if (sockets::is_interrupted(error)) {
      continue;
    }
    if (sockets::is_would_block(error)) {
      return std::optional<io_size>();
    }
    return cppkit::fail(sockets::make_error_code(error), "UDP receive");
  }
}

void UdpSocket::close() noexcept {
  sockets::close(fd_);
  fd_ = k_invalid_socket;
}

}  // namespace cppkit::net
