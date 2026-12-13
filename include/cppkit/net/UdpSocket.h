#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

namespace cppkit::net {

// Non-blocking UDP socket. Bind it to receive datagrams, or use send_to()
// directly for a connected/one-shot sender.
class UdpSocket {
 public:
  explicit UdpSocket(int family = AF_INET);
  ~UdpSocket() { close(); }

  UdpSocket(const UdpSocket&) = delete;
  UdpSocket& operator=(const UdpSocket&) = delete;

  UdpSocket(UdpSocket&& other) noexcept : fd_(std::exchange(other.fd_, k_invalid_socket)) {}

  UdpSocket& operator=(UdpSocket&& other) noexcept {
    if (this != &other) {
      close();
      fd_ = std::exchange(other.fd_, k_invalid_socket);
    }
    return *this;
  }

  socket_t fd() const noexcept { return fd_; }
  bool valid() const noexcept { return fd_ != k_invalid_socket; }

  void bind(const InetAddress& address);
  InetAddress local_address() const;

  void set_reuse_addr(bool on);
  void set_broadcast(bool on);

  io_size send_to(const void* data, std::size_t len, const InetAddress& address);
  io_size send_to(std::string_view data, const InetAddress& address) {
    return send_to(data.data(), data.size(), address);
  }

  Result<std::size_t> try_send_to(const void* data, std::size_t len,
                                  const InetAddress& address);
  Result<std::size_t> try_send_to(std::string_view data, const InetAddress& address) {
    return try_send_to(data.data(), data.size(), address);
  }

  // Returns -1 with last_error() set when no datagram is available.
  io_size receive_from(void* data, std::size_t len, InetAddress* peer_address = nullptr);

  // nullopt means no datagram is currently available. A zero-length datagram
  // is represented as optional containing 0.
  Result<std::optional<io_size>> try_receive_from(void* data, std::size_t len,
                                                  InetAddress* peer_address = nullptr);

  void close() noexcept;

 private:
  socket_t fd_ = k_invalid_socket;
};

}  // namespace cppkit::net
