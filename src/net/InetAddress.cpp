#include <cppkit/net/InetAddress.h>

#include <cppkit/net/SocketsOps.h>

#include <cstring>
#include <stdexcept>

namespace cppkit::net {

InetAddress::InetAddress() noexcept {
  address_.sin_family = AF_INET;
}

InetAddress::InetAddress(std::string_view ip, uint16_t port) {
  sockets::ensure_winsock();
  std::memset(&address_, 0, sizeof(address_));
  address_.sin_family = AF_INET;
  address_.sin_port = htons(port);

  const std::string ip_string(ip);
  if (::inet_pton(AF_INET, ip_string.c_str(), &address_.sin_addr) != 1) {
    throw std::invalid_argument("invalid IPv4 address: " + ip_string);
  }
}

InetAddress InetAddress::resolve(std::string_view host, uint16_t port) {
  sockets::ensure_winsock();

  struct addrinfo hints {};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;

  const std::string host_string(host);
  const std::string port_string = std::to_string(port);
  struct addrinfo* result = nullptr;
  const int rc = ::getaddrinfo(host_string.c_str(), port_string.c_str(), &hints, &result);
  if (rc != 0) {
    throw std::runtime_error("getaddrinfo(" + host_string + ") failed: " + ::gai_strerror(rc));
  }

  const auto* address = reinterpret_cast<const sockaddr_in*>(result->ai_addr);
  InetAddress resolved(*address);
  ::freeaddrinfo(result);
  return resolved;
}

uint16_t InetAddress::port() const noexcept {
  return ntohs(address_.sin_port);
}

std::string InetAddress::ip() const {
  char buffer[INET_ADDRSTRLEN] = {};
  ::inet_ntop(AF_INET, &address_.sin_addr, buffer, sizeof(buffer));
  return buffer;
}

std::string InetAddress::to_ip_port() const {
  return ip() + ":" + std::to_string(port());
}

bool InetAddress::operator==(const InetAddress& rhs) const noexcept {
  return address_.sin_family == rhs.address_.sin_family &&
         address_.sin_port == rhs.address_.sin_port &&
         address_.sin_addr.s_addr == rhs.address_.sin_addr.s_addr;
}

}  // namespace cppkit::net