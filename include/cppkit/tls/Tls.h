#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/ByteStream.h>
#include <cppkit/net/ConnectionFilter.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Socket.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace cppkit::tls {

struct ContextOptions {
  std::string ca_file;
  std::string cert_file;
  std::string key_file;
  bool verify_peer = true;
};

class Context;

// Creates a per-connection nonblocking server-side TLS filter for TcpServer /
// HttpServer / WebSocketServer options. The context must outlive every
// connection using the factory. The returned filter runs on the connection's
// I/O loop and never performs blocking socket I/O.
net::ConnectionFilterFactory make_server_filter_factory(Context& context);

// Optional TLS context. The public header intentionally hides the backend
// (OpenSSL/Schannel) so consumers do not need backend headers.
class Context {
 public:
  static Result<Context> client(const ContextOptions& options = {});
  static Result<Context> server(const ContextOptions& options);

  Context(const Context&) = delete;
  Context& operator=(const Context&) = delete;
  Context(Context&&) noexcept;
  Context& operator=(Context&&) noexcept;
  ~Context();

 private:
  struct Impl;
  explicit Context(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;

  friend class Stream;
  friend net::ConnectionFilterFactory make_server_filter_factory(Context& context);
};

// Blocking TLS stream over a connected socket. Timeout 0 waits indefinitely.
class Stream : public net::ByteStream {
 public:
  static Result<Stream> connect(
      Context& context, const net::InetAddress& address,
      std::string_view server_name = {},
      std::chrono::milliseconds timeout = std::chrono::milliseconds{0});

  static Result<Stream> accept(
      Context& context, net::Socket socket,
      std::chrono::milliseconds timeout = std::chrono::milliseconds{0});

  Stream(const Stream&) = delete;
  Stream& operator=(const Stream&) = delete;
  Stream(Stream&&) noexcept;
  Stream& operator=(Stream&&) noexcept;
  ~Stream();

  Result<std::size_t> read(void* data, std::size_t size) override;
  Result<std::size_t> write(const void* data, std::size_t size) override;
  Status write_all(std::string_view data) override;

  void close() noexcept override;
  bool valid() const noexcept override;
  void set_timeout(std::chrono::milliseconds timeout) noexcept override;

 private:
  struct Impl;
  explicit Stream(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace cppkit::tls
