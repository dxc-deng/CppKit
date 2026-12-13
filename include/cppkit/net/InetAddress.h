#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/Platform.h>

#include <cstdint>
#include <future>
#include <string>
#include <string_view>

namespace cppkit {
class ThreadPool;
}

namespace cppkit::net {

// Value type wrapping an IPv4 or IPv6 socket address.
class InetAddress {
 public:
  InetAddress() noexcept;  // 0.0.0.0:0

  InetAddress(std::string_view ip, uint16_t port);

  InetAddress(const sockaddr* address, socklen_t length) noexcept;

  // Resolves host to an IPv4 or IPv6 address. Throws std::runtime_error on
  // failure.
  static InetAddress resolve(std::string_view host, uint16_t port);

  // Non-throwing resolution. Failures use errc::k_resolution_failed and keep
  // the resolver detail in Error::context().
  static Result<InetAddress> try_resolve(std::string_view host, uint16_t port);

  // Runs resolve() on the supplied pool.
  static std::future<InetAddress> resolve_async(ThreadPool& pool, std::string host,
                                                uint16_t port);

  // Non-throwing asynchronous variant. Pool shutdown is reported as
  // errc::k_shutdown in the returned future.
  static std::future<Result<InetAddress>> try_resolve_async(ThreadPool& pool,
                                                             std::string host,
                                                             uint16_t port);

  const sockaddr* get_sock_addr() const noexcept {
    return reinterpret_cast<const sockaddr*>(&address_);
  }
  socklen_t length() const noexcept { return length_; }
  int family() const noexcept { return address_.ss_family; }

  uint16_t port() const noexcept;  // host byte order
  std::string ip() const;
  std::string to_ip_port() const;

  bool operator==(const InetAddress& rhs) const noexcept;
  bool operator!=(const InetAddress& rhs) const noexcept { return !(*this == rhs); }

 private:
  sockaddr_storage address_{};
  socklen_t length_ = static_cast<socklen_t>(sizeof(sockaddr_in));
};

}  // namespace cppkit::net
