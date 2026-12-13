#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/UnixAddress.h>

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

namespace cppkit::net {

// Non-blocking Unix domain stream socket helper. accept() is non-blocking;
// connect() waits until the connection completes or fails.
class UnixSocket {
 public:
  UnixSocket();
  ~UnixSocket() { close(); }

  UnixSocket(const UnixSocket&) = delete;
  UnixSocket& operator=(const UnixSocket&) = delete;

  UnixSocket(UnixSocket&& other) noexcept : fd_(std::exchange(other.fd_, k_invalid_socket)) {}

  UnixSocket& operator=(UnixSocket&& other) noexcept {
    if (this != &other) {
      close();
      fd_ = std::exchange(other.fd_, k_invalid_socket);
    }
    return *this;
  }

  socket_t fd() const noexcept { return fd_; }
  bool valid() const noexcept { return fd_ != k_invalid_socket; }

  void bind(const UnixAddress& address);
  void listen(int backlog = SOMAXCONN);
  void connect(const UnixAddress& address);
  Status try_connect(const UnixAddress& address);

  // Returns an invalid socket when no connection is pending.
  UnixSocket accept(UnixAddress* peer_address = nullptr);

  io_size send(const void* data, std::size_t len);
  io_size send(std::string_view data) { return send(data.data(), data.size()); }
  io_size receive(void* data, std::size_t len);

  Result<std::size_t> try_send(const void* data, std::size_t len);
  Result<std::size_t> try_send(std::string_view data) {
    return try_send(data.data(), data.size());
  }
  Result<std::optional<io_size>> try_receive(void* data, std::size_t len);

  UnixAddress local_address() const;
  UnixAddress peer_address() const;

  void shutdown_write();
  void close() noexcept;

 private:
  struct AdoptTag {};
  explicit UnixSocket(socket_t fd, AdoptTag) noexcept : fd_(fd) {}
  struct InvalidTag {};
  explicit UnixSocket(InvalidTag) noexcept : fd_(k_invalid_socket) {}

  socket_t fd_ = k_invalid_socket;
};

}  // namespace cppkit::net
