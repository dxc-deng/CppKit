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

void UdpSocket::close() noexcept {
  sockets::close(fd_);
  fd_ = k_invalid_socket;
}

}  // namespace cppkit::net
