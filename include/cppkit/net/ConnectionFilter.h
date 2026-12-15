#pragma once

#include <cppkit/Error.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace cppkit::net {

// Per-connection transport transform installed on a TcpConnection before
// connect_established(). It lets optional components (for example TLS)
// perform handshakes and encryption on the existing event loop without the
// core depending on their headers or libraries.
//
// All callbacks run in the connection's I/O loop thread. on_read() and
// on_write() must not perform blocking socket I/O; they only translate bytes.
class ConnectionFilter {
 public:
  virtual ~ConnectionFilter() = default;

  // Consumes ciphertext read from the socket. Appends application plaintext to
  // plaintext_out and any bytes that must be written back to wire_out (for
  // example handshake responses). Called for every read, including while the
  // handshake is still in progress.
  virtual Status on_read(std::string_view wire, std::string& plaintext_out,
                         std::string& wire_out) = 0;

  // Encrypts one application message and appends wire bytes to wire_out.
  virtual Status on_write(std::string_view plaintext, std::string& wire_out) = 0;

  // Produces any final wire bytes to send before the socket write side is shut
  // down (for example TLS close_notify). May be called more than once; only the
  // first call should produce bytes.
  virtual Status on_shutdown(std::string& wire_out) = 0;

  // True once the handshake has completed and application data can flow.
  virtual bool handshake_complete() const noexcept = 0;

  // True when the peer sent an authenticated close notification.
  virtual bool peer_closed() const noexcept { return false; }
};

using ConnectionFilterFactory = std::function<std::unique_ptr<ConnectionFilter>()>;

}  // namespace cppkit::net
