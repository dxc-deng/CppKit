#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/WebSocketFrame.h>
#include <cppkit/net/ByteStream.h>
#include <cppkit/net/Platform.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cppkit::http {

struct WebSocketClientOptions {
  std::chrono::milliseconds connect_timeout{5000};
  std::chrono::milliseconds read_timeout{30000};
  std::size_t max_header_bytes = 64 * 1024;
  std::size_t max_message_bytes = 16 * 1024 * 1024;
  std::vector<std::string> subprotocols;
  // Required for wss://. Optional for ws:// (defaults to plain TCP).
  net::ByteStreamTransportFactory transport_factory;
};

// Synchronous RFC 6455 client for ws:// and wss://. receive() blocks until a
// data message arrives, the peer closes, or the read timeout expires.
class WebSocketClient {
 public:
  explicit WebSocketClient(WebSocketClientOptions options = {});
  ~WebSocketClient();

  WebSocketClient(const WebSocketClient&) = delete;
  WebSocketClient& operator=(const WebSocketClient&) = delete;

  Status connect(std::string_view url);
  bool connected() const noexcept { return connected_; }
  const std::string& protocol() const noexcept { return protocol_; }

  Status send_text(std::string_view text);
  Status send_binary(std::string_view data);
  Status ping(std::string_view payload = {});

  // nullopt means the peer closed the connection; timeout, protocol, and I/O
  // failures are Error values.
  Result<std::optional<WebSocketMessage>> receive();

  void close(std::uint16_t code = 1000, std::string_view reason = {});

 private:
  void connect_impl(std::string_view url);
  void send_text_impl(std::string_view text);
  void send_binary_impl(std::string_view data);
  void ping_impl(std::string_view payload);
  std::optional<WebSocketMessage> receive_impl();
  void send_frame(WebSocketOpcode opcode, std::string_view payload);
  void close_socket() noexcept;

  WebSocketClientOptions options_;
  std::unique_ptr<net::ByteStream> stream_;
  WebSocketFrameParser parser_{false};
  std::string protocol_;
  bool connected_ = false;
};

}  // namespace cppkit::http
