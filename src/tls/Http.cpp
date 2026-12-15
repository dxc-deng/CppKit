#include <cppkit/tls/Http.h>
#include <cppkit/tls/WebSocket.h>

#include <cppkit/net/Stream.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace cppkit::tls {
namespace {

Result<std::unique_ptr<net::ByteStream>> create_transport(
    Context& context, bool use_tls, std::string_view host,
    const net::InetAddress& address, std::chrono::milliseconds connect_timeout) {
  if (use_tls) {
    auto stream = Stream::connect(context, address, host, connect_timeout);
    if (!stream) {
      return std::unexpected(stream.error());
    }
    return std::unique_ptr<net::ByteStream>(
        std::make_unique<Stream>(std::move(*stream)));
  }

  auto stream = net::TcpStream::connect(address, connect_timeout);
  if (!stream) {
    return std::unexpected(stream.error());
  }
  return std::unique_ptr<net::ByteStream>(
      std::make_unique<net::TcpStream>(std::move(*stream)));
}

}  // namespace

http::HttpClientTransportFactory make_http_transport_factory(Context& context) {
  return [&context](std::string_view scheme, std::string_view host,
                    const net::InetAddress& address,
                    std::chrono::milliseconds connect_timeout)
             -> Result<std::unique_ptr<net::ByteStream>> {
    if (scheme == "https") {
      return create_transport(context, true, host, address, connect_timeout);
    }
    if (scheme == "http") {
      return create_transport(context, false, host, address, connect_timeout);
    }
    return cppkit::fail(cppkit::errc::k_unsupported,
                        "unsupported HTTP scheme: " + std::string(scheme));
  };
}

net::ByteStreamTransportFactory make_websocket_transport_factory(Context& context) {
  return [&context](std::string_view scheme, std::string_view host,
                    const net::InetAddress& address,
                    std::chrono::milliseconds connect_timeout)
             -> Result<std::unique_ptr<net::ByteStream>> {
    if (scheme == "wss") {
      return create_transport(context, true, host, address, connect_timeout);
    }
    if (scheme == "ws") {
      return create_transport(context, false, host, address, connect_timeout);
    }
    return cppkit::fail(cppkit::errc::k_unsupported,
                        "unsupported WebSocket scheme: " + std::string(scheme));
  };
}

}  // namespace cppkit::tls
