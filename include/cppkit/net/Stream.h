#pragma once

#include <cppkit/Error.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/ByteStream.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/UnixAddress.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>

namespace cppkit::net {

// Synchronous byte stream over a connected socket. Timeout 0 means wait
// indefinitely for readiness; a positive timeout applies to each read/write.
class Stream : public ByteStream {
 public:
  Stream(const Stream&) = delete;
  Stream& operator=(const Stream&) = delete;

  ~Stream() override = default;

  Result<std::size_t> read(void* data, std::size_t size) override;
  Result<std::size_t> write(const void* data, std::size_t size) override;
  Status write_all(std::string_view data) override;

  Result<void> wait_readable(
      std::chrono::milliseconds timeout = std::chrono::milliseconds{0});
  Result<void> wait_writable(
      std::chrono::milliseconds timeout = std::chrono::milliseconds{0});

  void close() noexcept override;
  bool valid() const noexcept override { return socket_.valid(); }
  socket_t fd() const noexcept { return socket_.fd(); }

  void set_timeout(std::chrono::milliseconds timeout) noexcept override {
    timeout_ = timeout;
  }
  std::chrono::milliseconds timeout() const noexcept { return timeout_; }

 protected:
  explicit Stream(Socket socket,
                  std::chrono::milliseconds timeout = std::chrono::milliseconds{0});
  Stream(Stream&&) noexcept = default;
  Stream& operator=(Stream&&) noexcept = default;

 private:
  Result<void> wait(bool for_write, std::chrono::steady_clock::time_point deadline);

  Socket socket_;
  std::chrono::milliseconds timeout_{0};
};

class TcpStream : public Stream {
 public:
  explicit TcpStream(Socket socket,
                     std::chrono::milliseconds timeout = std::chrono::milliseconds{0})
      : Stream(std::move(socket), timeout) {}

  TcpStream(TcpStream&&) noexcept = default;
  TcpStream& operator=(TcpStream&&) noexcept = default;

  static Result<TcpStream> connect(
      const InetAddress& address,
      std::chrono::milliseconds timeout = std::chrono::milliseconds{0});
};

class UnixStream : public Stream {
 public:
  explicit UnixStream(Socket socket,
                      std::chrono::milliseconds timeout = std::chrono::milliseconds{0})
      : Stream(std::move(socket), timeout) {}

  UnixStream(UnixStream&&) noexcept = default;
  UnixStream& operator=(UnixStream&&) noexcept = default;

  static Result<UnixStream> connect(
      const UnixAddress& address,
      std::chrono::milliseconds timeout = std::chrono::milliseconds{0});
};

// Coroutine-facing byte stream interface. Implementations are expected to be
// awaited on their owning EventLoop/Runtime.
class AsyncStream {
 public:
  virtual ~AsyncStream() = default;

  virtual coro::Task<std::size_t> read(Buffer& buffer) = 0;
  virtual coro::Task<void> write(std::string_view data) = 0;
  virtual void close() = 0;
  virtual bool closed() const noexcept = 0;
};

// Adapts an existing CoroConnection to AsyncStream.
class CoroConnectionStream : public AsyncStream {
 public:
  explicit CoroConnectionStream(CoroConnection::Ptr connection)
      : connection_(std::move(connection)) {}

  coro::Task<std::size_t> read(Buffer& buffer) override;
  coro::Task<void> write(std::string_view data) override;
  void close() override;
  bool closed() const noexcept override;

 private:
  CoroConnection::Ptr connection_;
};

}  // namespace cppkit::net
