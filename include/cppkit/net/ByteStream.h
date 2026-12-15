#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/InetAddress.h>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string_view>

namespace cppkit::net {

// Abstract synchronous byte stream used by HTTP, WebSocket, and TLS clients.
class ByteStream {
 public:
  virtual ~ByteStream() = default;

  virtual Result<std::size_t> read(void* data, std::size_t size) = 0;
  virtual Result<std::size_t> write(const void* data, std::size_t size) = 0;
  virtual Status write_all(std::string_view data) = 0;
  virtual void close() noexcept = 0;
  virtual bool valid() const noexcept = 0;
  virtual void set_timeout(std::chrono::milliseconds timeout) noexcept = 0;
};

// Creates a byte stream for a URL scheme (http/https/ws/wss). Optional TLS
// components provide a factory; the core uses plain TCP when none is set.
using ByteStreamTransportFactory =
    std::function<Result<std::unique_ptr<ByteStream>>(
        std::string_view scheme, std::string_view host,
        const InetAddress& address, std::chrono::milliseconds connect_timeout)>;

}  // namespace cppkit::net
