#include <cppkit/tls/Tls.h>

#include "ContextImpl.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/ssl.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace cppkit::tls {
namespace {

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

std::unexpected<Error> openssl_failure(cppkit::errc code, std::string context) {
  return std::unexpected(openssl_error(code, std::move(context)));
}

void drain_write_bio(SSL* ssl, std::string& out) {
  BIO* write_bio = SSL_get_wbio(ssl);
  if (write_bio == nullptr) {
    return;
  }
  char buffer[16 * 1024];
  for (;;) {
    const int n = BIO_read(write_bio, buffer, static_cast<int>(sizeof(buffer)));
    if (n <= 0) {
      break;
    }
    out.append(buffer, static_cast<std::size_t>(n));
  }
}

class ServerFilter final : public net::ConnectionFilter {
 public:
  static std::unique_ptr<ServerFilter> create(SSL_CTX* context) {
    if (context == nullptr) {
      return nullptr;
    }
    SSL* ssl = SSL_new(context);
    if (ssl == nullptr) {
      return nullptr;
    }
    BIO* read_bio = BIO_new(BIO_s_mem());
    BIO* write_bio = BIO_new(BIO_s_mem());
    if (read_bio == nullptr || write_bio == nullptr) {
      if (read_bio != nullptr) {
        BIO_free(read_bio);
      }
      if (write_bio != nullptr) {
        BIO_free(write_bio);
      }
      SSL_free(ssl);
      return nullptr;
    }
    // SSL_set_bio takes ownership of both BIOs.
    SSL_set_bio(ssl, read_bio, write_bio);
    SSL_set_accept_state(ssl);
    return std::unique_ptr<ServerFilter>(new ServerFilter(ssl));
  }

  ~ServerFilter() override {
    if (ssl_ != nullptr) {
      SSL_free(ssl_);
      ssl_ = nullptr;
    }
  }

  ServerFilter(const ServerFilter&) = delete;
  ServerFilter& operator=(const ServerFilter&) = delete;

  Status on_read(std::string_view wire, std::string& plaintext_out,
                 std::string& wire_out) override {
    if (ssl_ == nullptr) {
      return cppkit::fail(cppkit::errc::k_closed, "TLS server filter is closed");
    }
    if (!wire.empty()) {
      if (wire.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return cppkit::fail(cppkit::errc::k_overflow, "TLS read chunk is too large");
      }
      const int written = BIO_write(SSL_get_rbio(ssl_), wire.data(),
                                    static_cast<int>(wire.size()));
      if (written != static_cast<int>(wire.size())) {
        return openssl_failure(cppkit::errc::k_io, "TLS server input buffer failed");
      }
    }

    if (!handshake_complete_) {
      for (;;) {
        ERR_clear_error();
        const int result = SSL_accept(ssl_);
        const int ssl_error = result == 1 ? SSL_ERROR_NONE : SSL_get_error(ssl_, result);
        drain_write_bio(ssl_, wire_out);
        if (result == 1) {
          handshake_complete_ = true;
          break;
        }
        if (ssl_error == SSL_ERROR_WANT_READ) {
          break;
        }
        if (ssl_error == SSL_ERROR_WANT_WRITE) {
          continue;
        }
        return openssl_failure(cppkit::errc::k_handshake_failed,
                               "TLS server handshake failed");
      }
    }

    if (handshake_complete_) {
      for (;;) {
        char buffer[16 * 1024];
        ERR_clear_error();
        const int result = SSL_read(ssl_, buffer, static_cast<int>(sizeof(buffer)));
        const int ssl_error =
            result > 0 ? SSL_ERROR_NONE : SSL_get_error(ssl_, result);
        drain_write_bio(ssl_, wire_out);
        if (result > 0) {
          plaintext_out.append(buffer, static_cast<std::size_t>(result));
          continue;
        }
        if (ssl_error == SSL_ERROR_WANT_READ) {
          break;
        }
        if (ssl_error == SSL_ERROR_WANT_WRITE) {
          continue;
        }
        if (ssl_error == SSL_ERROR_ZERO_RETURN) {
          peer_closed_ = true;
          break;
        }
        return openssl_failure(cppkit::errc::k_io, "TLS server read failed");
      }
    }
    return cppkit::ok();
  }

  Status on_write(std::string_view plaintext, std::string& wire_out) override {
    if (ssl_ == nullptr) {
      return cppkit::fail(cppkit::errc::k_closed, "TLS server filter is closed");
    }
    if (!handshake_complete_) {
      return cppkit::fail(cppkit::errc::k_handshake_failed,
                          "TLS handshake is not complete");
    }
    std::size_t offset = 0;
    while (offset < plaintext.size()) {
      const std::size_t chunk =
          std::min<std::size_t>(plaintext.size() - offset, 16 * 1024);
      ERR_clear_error();
      const int result = SSL_write(ssl_, plaintext.data() + offset,
                                   static_cast<int>(chunk));
      const int ssl_error =
          result > 0 ? SSL_ERROR_NONE : SSL_get_error(ssl_, result);
      drain_write_bio(ssl_, wire_out);
      if (result > 0) {
        offset += static_cast<std::size_t>(result);
        continue;
      }
      if (ssl_error == SSL_ERROR_WANT_WRITE) {
        continue;
      }
      if (ssl_error == SSL_ERROR_WANT_READ) {
        return cppkit::fail(cppkit::errc::k_io,
                            "TLS server write requires peer input");
      }
      return openssl_failure(cppkit::errc::k_io, "TLS server write failed");
    }
    return cppkit::ok();
  }

  Status on_shutdown(std::string& wire_out) override {
    if (ssl_ == nullptr || !handshake_complete_ || shutdown_sent_) {
      return cppkit::ok();
    }
    ERR_clear_error();
    const int result = SSL_shutdown(ssl_);
    const int ssl_error = result >= 0 ? SSL_ERROR_NONE : SSL_get_error(ssl_, result);
    drain_write_bio(ssl_, wire_out);
    shutdown_sent_ = true;
    if (result < 0 && ssl_error != SSL_ERROR_WANT_READ &&
        ssl_error != SSL_ERROR_WANT_WRITE) {
      return openssl_failure(cppkit::errc::k_io, "TLS server shutdown failed");
    }
    return cppkit::ok();
  }

  bool handshake_complete() const noexcept override { return handshake_complete_; }
  bool peer_closed() const noexcept override { return peer_closed_; }

 private:
  explicit ServerFilter(SSL* ssl) : ssl_(ssl) {}

  SSL* ssl_ = nullptr;
  bool handshake_complete_ = false;
  bool peer_closed_ = false;
  bool shutdown_sent_ = false;
};

}  // namespace

net::ConnectionFilterFactory make_server_filter_factory(Context& context) {
  SSL_CTX* ssl_context =
      context.impl_ != nullptr ? context.impl_->context : nullptr;
  return [ssl_context]() -> std::unique_ptr<net::ConnectionFilter> {
    return ServerFilter::create(ssl_context);
  };
}

}  // namespace cppkit::tls
