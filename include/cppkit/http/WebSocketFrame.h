#pragma once

#include <cppkit/Error.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>

namespace cppkit::http {

enum class WebSocketOpcode : std::uint8_t {
  k_continuation = 0x0,
  k_text = 0x1,
  k_binary = 0x2,
  k_close = 0x8,
  k_ping = 0x9,
  k_pong = 0xA,
};

struct WebSocketMessage {
  bool binary = false;
  std::string data;
};

struct WebSocketControl {
  WebSocketOpcode opcode = WebSocketOpcode::k_close;
  std::string payload;
};

struct WebSocketFrameLimits {
  std::size_t max_message_bytes = 16 * 1024 * 1024;
};

struct WebSocketParseError {
  std::error_code code;
  std::string detail;
};

// Incremental RFC 6455 frame parser. Control frames are queued separately and
// may be interleaved with fragmented data frames.
class WebSocketFrameParser {
 public:
  enum class Result {
    k_need_more,
    k_ok,
    k_error,
  };

  WebSocketFrameParser(bool require_mask, WebSocketFrameLimits limits = {});

  Result feed(std::string_view data);

  Result state() const noexcept { return state_; }
  const std::string& error() const noexcept { return error_; }
  const WebSocketParseError* parse_error() const noexcept {
    return state_ == Result::k_error ? &parse_error_ : nullptr;
  }
  bool close_received() const noexcept { return close_received_; }

  void reset();

  bool has_message() const noexcept { return !messages_.empty(); }
  WebSocketMessage take_message();
  bool has_control() const noexcept { return !controls_.empty(); }
  WebSocketControl take_control();

 private:
  Result fail(std::string message);

  std::string buffer_;
  bool require_mask_;
  WebSocketFrameLimits limits_;
  Result state_ = Result::k_need_more;
  std::string error_;
  WebSocketParseError parse_error_;
  std::deque<WebSocketMessage> messages_;
  std::deque<WebSocketControl> controls_;
  bool close_received_ = false;
  bool in_message_ = false;
  bool message_binary_ = false;
  std::string message_data_;
};

std::string websocket_encode_frame(WebSocketOpcode opcode, std::string_view payload,
                                   bool fin, bool mask);

}  // namespace cppkit::http
