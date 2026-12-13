#include <cppkit/net/InetAddress.h>

#include <cppkit/ThreadPool.h>
#include <cppkit/net/SocketsOps.h>

#include <cstring>
#include <stdexcept>
#include <utility>

namespace cppkit::net {
namespace {

socklen_t family_length(int family) noexcept {
  switch (family) {
    case AF_INET6:
      return static_cast<socklen_t>(sizeof(sockaddr_in6));
    case AF_INET:
    default:
      return static_cast<socklen_t>(sizeof(sockaddr_in));
  }
}

}  // namespace

InetAddress::InetAddress() noexcept {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  std::memcpy(&address_, &address, sizeof(address));
  length_ = static_cast<socklen_t>(sizeof(address));
}

InetAddress::InetAddress(std::string_view ip, uint16_t port) {
  sockets::ensure_winsock();

  const std::string ip_string(ip);
  sockaddr_in ipv4{};
  if (::inet_pton(AF_INET, ip_string.c_str(), &ipv4.sin_addr) == 1) {
    ipv4.sin_family = AF_INET;
    ipv4.sin_port = htons(port);
    std::memcpy(&address_, &ipv4, sizeof(ipv4));
    length_ = static_cast<socklen_t>(sizeof(ipv4));
    return;
  }

  sockaddr_in6 ipv6{};
  if (::inet_pton(AF_INET6, ip_string.c_str(), &ipv6.sin6_addr) == 1) {
    ipv6.sin6_family = AF_INET6;
    ipv6.sin6_port = htons(port);
    std::memcpy(&address_, &ipv6, sizeof(ipv6));
    length_ = static_cast<socklen_t>(sizeof(ipv6));
    return;
  }

  throw std::invalid_argument("invalid IP address: " + ip_string);
}

InetAddress::InetAddress(const sockaddr* address, socklen_t length) noexcept {
  length_ = length;
  if (length_ <= 0 || length_ > static_cast<socklen_t>(sizeof(address_))) {
    length_ = family_length(address != nullptr ? address->sa_family : AF_INET);
  }
  if (address != nullptr) {
    std::memcpy(&address_, address, static_cast<std::size_t>(length_));
  }
}

Result<InetAddress> InetAddress::try_resolve(std::string_view host, uint16_t port) {
  sockets::ensure_winsock();

  const std::string host_string(host);
  const std::string port_string = std::to_string(port);
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;

  addrinfo* result = nullptr;
  const int rc = ::getaddrinfo(host_string.c_str(), port_string.c_str(), &hints, &result);
  if (rc != 0 || result == nullptr) {
    return cppkit::fail(cppkit::errc::k_resolution_failed,
                        "getaddrinfo(" + host_string + "): " + ::gai_strerror(rc));
  }

  InetAddress resolved(result->ai_addr, static_cast<socklen_t>(result->ai_addrlen));
  ::freeaddrinfo(result);
  return resolved;
}

InetAddress InetAddress::resolve(std::string_view host, uint16_t port) {
  auto result = try_resolve(host, port);
  if (!result) {
    throw std::runtime_error(result.error().message());
  }
  return std::move(*result);
}

std::future<InetAddress> InetAddress::resolve_async(ThreadPool& pool, std::string host,
                                                    uint16_t port) {
  return pool.submit([host = std::move(host), port]() mutable {
    return resolve(host, port);
  });
}

std::future<Result<InetAddress>> InetAddress::try_resolve_async(ThreadPool& pool,
                                                                std::string host,
                                                                uint16_t port) {
  try {
    return pool.submit([host = std::move(host), port]() mutable {
      return try_resolve(host, port);
    });
  } catch (const std::exception& error) {
    std::promise<Result<InetAddress>> promise;
    promise.set_value(cppkit::fail(cppkit::errc::k_shutdown, error.what()));
    return promise.get_future();
  }
}

uint16_t InetAddress::port() const noexcept {
  if (address_.ss_family == AF_INET6) {
    return ntohs(reinterpret_cast<const sockaddr_in6*>(&address_)->sin6_port);
  }
  return ntohs(reinterpret_cast<const sockaddr_in*>(&address_)->sin_port);
}

std::string InetAddress::ip() const {
  char buffer[INET6_ADDRSTRLEN] = {};
  if (address_.ss_family == AF_INET6) {
    const auto* address = reinterpret_cast<const sockaddr_in6*>(&address_);
    (void)::inet_ntop(AF_INET6, &address->sin6_addr, buffer, sizeof(buffer));
  } else {
    const auto* address = reinterpret_cast<const sockaddr_in*>(&address_);
    (void)::inet_ntop(AF_INET, &address->sin_addr, buffer, sizeof(buffer));
  }
  return buffer;
}

std::string InetAddress::to_ip_port() const {
  const std::string address = ip();
  if (address_.ss_family == AF_INET6) {
    return "[" + address + "]:" + std::to_string(port());
  }
  return address + ":" + std::to_string(port());
}

bool InetAddress::operator==(const InetAddress& rhs) const noexcept {
  if (address_.ss_family != rhs.address_.ss_family) {
    return false;
  }
  if (port() != rhs.port()) {
    return false;
  }
  if (address_.ss_family == AF_INET6) {
    const auto* lhs_address = reinterpret_cast<const sockaddr_in6*>(&address_);
    const auto* rhs_address = reinterpret_cast<const sockaddr_in6*>(&rhs.address_);
    return std::memcmp(&lhs_address->sin6_addr, &rhs_address->sin6_addr,
                       sizeof(in6_addr)) == 0;
  }
  const auto* lhs_address = reinterpret_cast<const sockaddr_in*>(&address_);
  const auto* rhs_address = reinterpret_cast<const sockaddr_in*>(&rhs.address_);
  return lhs_address->sin_addr.s_addr == rhs_address->sin_addr.s_addr;
}

}  // namespace cppkit::net
