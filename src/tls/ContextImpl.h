#pragma once

#include <cppkit/tls/Tls.h>

#include <openssl/ssl.h>

namespace cppkit::tls {

struct Context::Impl {
  explicit Impl(SSL_CTX* value) : context(value) {}
  ~Impl() {
    if (context != nullptr) {
      SSL_CTX_free(context);
    }
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  SSL_CTX* context = nullptr;
};

}  // namespace cppkit::tls
