#pragma once

#include <cppkit/net/Platform.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace cppkit::net {

// Value type wrapping an IPv4 socket address.
class InetAddress {
 public:
  InetAddress() noexcept;  // 0.0.0.0:0

  InetAddress(std::string_view ip, uint16_t port);

  explicit InetAddress(const sockaddr_in& address) noexcept : address_(address) {}

  // Resolves host to an IPv4 address. Throws std::runtime_error on failure.
  static InetAddress resolve(std::string_view host, uint16_t port);

  const sockaddr_in& get_sock_addr() const noexcept { return address_; }
  void set_sock_addr(const sockaddr_in& address) noexcept { address_ = address; }

  uint16_t port() const noexcept;  // host byte order
  std::string ip() const;
  std::string to_ip_port() const;

  bool operator==(const InetAddress& rhs) const noexcept;
  bool operator!=(const InetAddress& rhs) const noexcept { return !(*this == rhs); }

 private:
  sockaddr_in address_{};
};

}  // namespace cppkit::net