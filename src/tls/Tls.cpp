#include <cppkit/tls/Tls.h>

#include "ContextImpl.h"

#include <cppkit/net/Stream.h>

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include <algorithm>
#include <chrono>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace cppkit::tls {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

Error openssl_error(cppkit::errc code, std::string context) {
  char buffer[256] = {};
  const unsigned long error = ERR_get_error();
  if (error != 0) {
    ERR_error_string_n(error, buffer, sizeof(buffer));
    context += ": ";
    context += buffer;
  }
  return Error(cppkit::make_error_code(code), std::move(context));
}

template <class T>
Result<T> openssl_failure(cppkit::errc code, std::string context) {
  return std::unexpected(openssl_error(code, std::move(context)));
}

std::optional<std::chrono::milliseconds> remaining_time(
    Clock::time_point deadline) {
  const auto now = Clock::now();
  if (now >= deadline) {
    return std::chrono::milliseconds{0};
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
}

Result<void> wait_socket(net::TcpStream& socket, bool for_write,
                         std::chrono::milliseconds timeout, bool infinite) {
  if (!infinite && timeout.count() <= 0) {
    return cppkit::fail(cppkit::errc::k_timeout, "TLS operation timed out");
  }
  const auto wait_timeout = infinite ? 0ms : timeout;
  auto waited = for_write ? socket.wait_writable(wait_timeout)
                          : socket.wait_readable(wait_timeout);
  if (!waited) {
    return std::unexpected(waited.error());
  }
  return cppkit::ok();
}

Result<void> handshake(SSL* ssl, net::TcpStream& socket, bool server,
                       std::chrono::milliseconds timeout) {
  const bool infinite = timeout.count() <= 0;
  const auto deadline = infinite ? Clock::time_point::max()
                                 : Clock::now() + timeout;
  for (;;) {
    ERR_clear_error();
    const int result = server ? SSL_accept(ssl) : SSL_connect(ssl);
    if (result == 1) {
      return cppkit::ok();
    }
    const int error = SSL_get_error(ssl, result);
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
      std::chrono::milliseconds wait_timeout{0};
      if (!infinite) {
        auto remaining = remaining_time(deadline);
        if (!remaining || remaining->count() <= 0) {
          return cppkit::fail(cppkit::errc::k_timeout, "TLS handshake timed out");
        }
        wait_timeout = *remaining;
      }
      auto waited = wait_socket(socket, error == SSL_ERROR_WANT_WRITE,
                                wait_timeout, infinite);
      if (!waited) {
        return std::unexpected(waited.error());
      }
      continue;
    }
    return openssl_failure<void>(
        cppkit::errc::k_handshake_failed,
        server ? "TLS server handshake failed" : "TLS client handshake failed");
  }
}

}  // namespace

struct Stream::Impl {
  ~Impl() {
    if (ssl != nullptr) {
      SSL_free(ssl);
    }
  }
  std::optional<net::TcpStream> socket;
  SSL* ssl = nullptr;
  std::chrono::milliseconds timeout{0};
};

Context::Context(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Context::Context(Context&&) noexcept = default;
Context& Context::operator=(Context&&) noexcept = default;
Context::~Context() = default;

Result<Context> Context::client(const ContextOptions& options) {
  SSL_CTX* context = SSL_CTX_new(TLS_client_method());
  if (context == nullptr) {
    return openssl_failure<Context>(cppkit::errc::k_unknown,
                                    "TLS client context creation failed");
  }

  SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION);
  if (options.verify_peer) {
    SSL_CTX_set_verify(context, SSL_VERIFY_PEER, nullptr);
    int loaded = 1;
    if (!options.ca_file.empty()) {
      loaded =
          SSL_CTX_load_verify_locations(context, options.ca_file.c_str(), nullptr);
    } else {
      loaded = SSL_CTX_set_default_verify_paths(context);
    }
    if (loaded != 1) {
      SSL_CTX_free(context);
      return openssl_failure<Context>(cppkit::errc::k_invalid_state,
                                      "TLS CA loading failed");
    }
  } else {
    SSL_CTX_set_verify(context, SSL_VERIFY_NONE, nullptr);
  }

  return Context(std::make_unique<Impl>(context));
}

Result<Context> Context::server(const ContextOptions& options) {
  if (options.cert_file.empty() || options.key_file.empty()) {
    return cppkit::fail(cppkit::errc::k_invalid_state,
                        "TLS server requires cert_file and key_file");
  }

  SSL_CTX* context = SSL_CTX_new(TLS_server_method());
  if (context == nullptr) {
    return openssl_failure<Context>(cppkit::errc::k_unknown,
                                    "TLS server context creation failed");
  }

  SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION);
  if (SSL_CTX_use_certificate_chain_file(context, options.cert_file.c_str()) != 1 ||
      SSL_CTX_use_PrivateKey_file(context, options.key_file.c_str(),
                                  SSL_FILETYPE_PEM) != 1 ||
      SSL_CTX_check_private_key(context) != 1) {
    SSL_CTX_free(context);
    return openssl_failure<Context>(cppkit::errc::k_invalid_state,
                                    "TLS server certificate/key loading failed");
  }

  if (options.verify_peer && !options.ca_file.empty()) {
    if (SSL_CTX_load_verify_locations(context, options.ca_file.c_str(), nullptr) !=
        1) {
      SSL_CTX_free(context);
      return openssl_failure<Context>(cppkit::errc::k_invalid_state,
                                      "TLS server CA loading failed");
    }
    SSL_CTX_set_verify(
        context, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
  }

  return Context(std::make_unique<Impl>(context));
}

Stream::Stream(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Stream::Stream(Stream&&) noexcept = default;
Stream& Stream::operator=(Stream&&) noexcept = default;
Stream::~Stream() = default;

Result<Stream> Stream::connect(Context& context, const net::InetAddress& address,
                               std::string_view server_name,
                               std::chrono::milliseconds timeout) {
  if (!context.impl_ || context.impl_->context == nullptr) {
    return cppkit::fail(cppkit::errc::k_invalid_state, "TLS context is empty");
  }
  auto connected = net::TcpStream::connect(address, timeout);
  if (!connected) {
    return std::unexpected(connected.error());
  }

  auto impl = std::make_unique<Impl>();
  impl->socket.emplace(std::move(*connected));
  impl->ssl = SSL_new(context.impl_->context);
  impl->timeout = timeout;
  if (impl->ssl == nullptr) {
    return openssl_failure<Stream>(cppkit::errc::k_unknown,
                                   "TLS stream creation failed");
  }
  SSL_set_fd(impl->ssl, impl->socket->fd());
  if (!server_name.empty()) {
    const std::string name(server_name);
    in_addr ipv4{};
    in6_addr ipv6{};
    if (::inet_pton(AF_INET, name.c_str(), &ipv4) == 1 ||
        ::inet_pton(AF_INET6, name.c_str(), &ipv6) == 1) {
      X509_VERIFY_PARAM* param = SSL_get0_param(impl->ssl);
      if (param == nullptr ||
          X509_VERIFY_PARAM_set1_ip_asc(param, name.c_str()) != 1) {
        return openssl_failure<Stream>(cppkit::errc::k_invalid_value,
                                       "TLS IP verification setup failed");
      }
    } else {
      (void)SSL_ctrl(impl->ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME,
                     TLSEXT_NAMETYPE_host_name, const_cast<char*>(name.c_str()));
      if (SSL_set1_host(impl->ssl, name.c_str()) != 1) {
        return openssl_failure<Stream>(cppkit::errc::k_invalid_value,
                                       "TLS hostname verification setup failed");
      }
    }
  }

  auto status = handshake(impl->ssl, *impl->socket, false, timeout);
  if (!status) {
    return std::unexpected(status.error());
  }
  return Stream(std::move(impl));
}

Result<Stream> Stream::accept(Context& context, net::Socket socket,
                              std::chrono::milliseconds timeout) {
  if (!context.impl_ || context.impl_->context == nullptr) {
    return cppkit::fail(cppkit::errc::k_invalid_state, "TLS context is empty");
  }
  if (!socket.valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "TLS accept socket is closed");
  }

  auto impl = std::make_unique<Impl>();
  impl->socket.emplace(std::move(socket), timeout);
  impl->ssl = SSL_new(context.impl_->context);
  impl->timeout = timeout;
  if (impl->ssl == nullptr) {
    return openssl_failure<Stream>(cppkit::errc::k_unknown,
                                   "TLS stream creation failed");
  }
  SSL_set_fd(impl->ssl, impl->socket->fd());

  auto status = handshake(impl->ssl, *impl->socket, true, timeout);
  if (!status) {
    return std::unexpected(status.error());
  }
  return Stream(std::move(impl));
}

Result<std::size_t> Stream::read(void* data, std::size_t size) {
  if (!valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "TLS stream is closed");
  }
  if (size == 0) {
    return std::size_t{0};
  }

  const bool infinite = impl_->timeout.count() <= 0;
  const auto deadline = infinite ? Clock::time_point::max()
                                 : Clock::now() + impl_->timeout;
  const int request = static_cast<int>(std::min<std::size_t>(
      size, static_cast<std::size_t>(std::numeric_limits<int>::max())));
  for (;;) {
    ERR_clear_error();
    const int result = SSL_read(impl_->ssl, data, request);
    if (result > 0) {
      return static_cast<std::size_t>(result);
    }
    const int error = SSL_get_error(impl_->ssl, result);
    if (error == SSL_ERROR_ZERO_RETURN) {
      return std::size_t{0};
    }
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
      std::chrono::milliseconds wait_timeout{0};
      if (!infinite) {
        auto remaining = remaining_time(deadline);
        if (!remaining || remaining->count() <= 0) {
          return cppkit::fail(cppkit::errc::k_timeout, "TLS read timed out");
        }
        wait_timeout = *remaining;
      }
      auto waited = error == SSL_ERROR_WANT_WRITE
                        ? impl_->socket->wait_writable(wait_timeout)
                        : impl_->socket->wait_readable(wait_timeout);
      if (!waited) {
        return std::unexpected(waited.error());
      }
      continue;
    }
    return openssl_failure<std::size_t>(cppkit::errc::k_io, "TLS read failed");
  }
}

Result<std::size_t> Stream::write(const void* data, std::size_t size) {
  if (!valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "TLS stream is closed");
  }
  if (size == 0) {
    return std::size_t{0};
  }

  const bool infinite = impl_->timeout.count() <= 0;
  const auto deadline = infinite ? Clock::time_point::max()
                                 : Clock::now() + impl_->timeout;
  const int request = static_cast<int>(std::min<std::size_t>(
      size, static_cast<std::size_t>(std::numeric_limits<int>::max())));
  for (;;) {
    ERR_clear_error();
    const int result = SSL_write(impl_->ssl, data, request);
    if (result > 0) {
      return static_cast<std::size_t>(result);
    }
    const int error = SSL_get_error(impl_->ssl, result);
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
      std::chrono::milliseconds wait_timeout{0};
      if (!infinite) {
        auto remaining = remaining_time(deadline);
        if (!remaining || remaining->count() <= 0) {
          return cppkit::fail(cppkit::errc::k_timeout, "TLS write timed out");
        }
        wait_timeout = *remaining;
      }
      auto waited = error == SSL_ERROR_WANT_WRITE
                        ? impl_->socket->wait_writable(wait_timeout)
                        : impl_->socket->wait_readable(wait_timeout);
      if (!waited) {
        return std::unexpected(waited.error());
      }
      continue;
    }
    return openssl_failure<std::size_t>(cppkit::errc::k_io, "TLS write failed");
  }
}

Status Stream::write_all(std::string_view data) {
  std::size_t offset = 0;
  while (offset < data.size()) {
    auto written = write(data.data() + offset, data.size() - offset);
    if (!written) {
      return std::unexpected(written.error());
    }
    if (*written == 0) {
      return cppkit::fail(cppkit::errc::k_closed, "TLS write made no progress");
    }
    offset += *written;
  }
  return cppkit::ok();
}

void Stream::close() noexcept {
  if (!impl_) {
    return;
  }
  if (impl_->ssl != nullptr) {
    SSL_free(impl_->ssl);
    impl_->ssl = nullptr;
  }
  impl_->socket.reset();
}

bool Stream::valid() const noexcept {
  return impl_ && impl_->ssl != nullptr && impl_->socket &&
         impl_->socket->valid();
}

void Stream::set_timeout(std::chrono::milliseconds timeout) noexcept {
  if (impl_) {
    impl_->timeout = timeout;
  }
}

}  // namespace cppkit::tls
