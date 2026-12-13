#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/WebSocketFrame.h>
#include <cppkit/net/Platform.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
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
};

// Synchronous RFC 6455 client (ws:// only). receive() blocks until a data
// message arrives, the peer closes, or the read timeout expires.
class WebSocketClient {
 public:
  explicit WebSocketClient(WebSocketClientOptions options = {});
  ~WebSocketClient();

  WebSocketClient(const WebSocketClient&) = delete;
  WebSocketClient& operator=(const WebSocketClient&) = delete;

  void connect(std::string_view url);
  Status try_connect(std::string_view url);
  bool connected() const noexcept { return connected_; }
  const std::string& protocol() const noexcept { return protocol_; }

  void send_text(std::string_view text);
  void send_binary(std::string_view data);
  void ping(std::string_view payload = {});

  Status try_send_text(std::string_view text);
  Status try_send_binary(std::string_view data);
  Status try_ping(std::string_view payload = {});

  // Returns nullopt when the connection is closed.
  std::optional<WebSocketMessage> receive();

  // nullopt means the peer closed the connection; timeout, protocol, and I/O
  // failures are Error values.
  Result<std::optional<WebSocketMessage>> try_receive();

  void close(std::uint16_t code = 1000, std::string_view reason = {});

 private:
  void send_frame(WebSocketOpcode opcode, std::string_view payload);
  void close_socket() noexcept;

  WebSocketClientOptions options_;
  net::socket_t fd_ = net::k_invalid_socket;
  WebSocketFrameParser parser_{false};
  std::string protocol_;
  bool connected_ = false;
};

}  // namespace cppkit::http
