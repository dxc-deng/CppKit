#include <cppkit/http/WebSocketFrame.h>

#include <array>
#include <random>
#include <utility>

namespace cppkit::http {
namespace {

std::mt19937& mask_engine() {
  static thread_local std::mt19937 engine = [] {
    std::random_device device;
    std::seed_seq seed{device(), device(), device(), device()};
    return std::mt19937(seed);
  }();
  return engine;
}

std::array<std::uint8_t, 4> random_mask() {
  // random_device and a fresh mt19937 per frame cost microseconds. Seed one
  // generator per thread and derive the four mask bytes from one draw.
  const std::uint32_t value = mask_engine()();
  return {
      static_cast<std::uint8_t>(value & 0xFF),
      static_cast<std::uint8_t>((value >> 8) & 0xFF),
      static_cast<std::uint8_t>((value >> 16) & 0xFF),
      static_cast<std::uint8_t>((value >> 24) & 0xFF),
  };
}

void append_u16(std::string& output, std::uint16_t value) {
  output.push_back(static_cast<char>((value >> 8) & 0xFF));
  output.push_back(static_cast<char>(value & 0xFF));
}

void append_u64(std::string& output, std::uint64_t value) {
  for (int shift = 56; shift >= 0; shift -= 8) {
    output.push_back(static_cast<char>((value >> shift) & 0xFF));
  }
}

std::uint16_t read_u16(const char* data) {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(data);
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[0]) << 8) |
                                    static_cast<std::uint16_t>(bytes[1]));
}

std::uint64_t read_u64(const char* data) {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(data);
  std::uint64_t value = 0;
  for (int i = 0; i < 8; ++i) {
    value = (value << 8) | bytes[i];
  }
  return value;
}

bool valid_utf8(std::string_view text) {
  std::size_t i = 0;
  while (i < text.size()) {
    const auto first = static_cast<std::uint8_t>(text[i]);
    if (first < 0x80) {
      ++i;
      continue;
    }

    int continuation = 0;
    std::uint32_t codepoint = 0;
    if ((first & 0xE0) == 0xC0) {
      continuation = 1;
      codepoint = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
      continuation = 2;
      codepoint = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0) {
      continuation = 3;
      codepoint = first & 0x07;
    } else {
      return false;
    }

    if (i + static_cast<std::size_t>(continuation) >= text.size()) {
      return false;
    }
    for (int j = 1; j <= continuation; ++j) {
      const auto byte = static_cast<std::uint8_t>(text[i + static_cast<std::size_t>(j)]);
      if ((byte & 0xC0) != 0x80) {
        return false;
      }
      codepoint = (codepoint << 6) | (byte & 0x3F);
    }

    if (continuation == 1 && codepoint < 0x80) {
      return false;
    }
    if (continuation == 2 && (codepoint < 0x800 ||
                              (codepoint >= 0xD800 && codepoint <= 0xDFFF))) {
      return false;
    }
    if (continuation == 3 && (codepoint < 0x10000 || codepoint > 0x10FFFF)) {
      return false;
    }
    i += static_cast<std::size_t>(continuation) + 1;
  }
  return true;
}

bool valid_close_code(std::uint16_t code) {
  return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) ||
         (code >= 3000 && code <= 4999);
}

}  // namespace

WebSocketFrameParser::WebSocketFrameParser(bool require_mask, WebSocketFrameLimits limits)
    : require_mask_(require_mask), limits_(limits) {}

WebSocketFrameParser::Result WebSocketFrameParser::fail(std::string message) {
  error_ = std::move(message);
  const bool overflow = error_.find("too large") != std::string::npos;
  parse_error_ = WebSocketParseError{
      make_error_code(overflow ? errc::k_overflow : errc::k_protocol), error_};
  state_ = Result::k_error;
  return state_;
}

WebSocketFrameParser::Result WebSocketFrameParser::feed(std::string_view data) {
  if (state_ == Result::k_error) {
    return state_;
  }
  buffer_.append(data.data(), data.size());

  std::size_t offset = 0;
  while (true) {
    if (buffer_.size() - offset < 2) {
      break;
    }

    const auto* bytes = reinterpret_cast<const std::uint8_t*>(buffer_.data() + offset);
    const bool fin = (bytes[0] & 0x80) != 0;
    if ((bytes[0] & 0x70) != 0) {
      return fail("WebSocket RSV bits are not supported");
    }
    const auto opcode = static_cast<WebSocketOpcode>(bytes[0] & 0x0F);
    const bool masked = (bytes[1] & 0x80) != 0;
    if (masked != require_mask_) {
      return fail(masked ? "unexpected masked WebSocket frame"
                         : "unmasked WebSocket frame from client");
    }

    std::uint64_t payload_length = bytes[1] & 0x7F;
    std::size_t header_length = 2;

    if (payload_length == 126) {
      if (buffer_.size() - offset < 4) {
        break;
      }
      payload_length = read_u16(buffer_.data() + offset + 2);
      header_length += 2;
    } else if (payload_length == 127) {
      if (buffer_.size() - offset < 10) {
        break;
      }
      payload_length = read_u64(buffer_.data() + offset + 2);
      if ((payload_length & 0x8000000000000000ULL) != 0) {
        return fail("invalid WebSocket payload length");
      }
      header_length += 8;
    }

    std::array<std::uint8_t, 4> mask{};
    if (masked) {
      if (buffer_.size() - offset < header_length + 4) {
        break;
      }
      for (int i = 0; i < 4; ++i) {
        mask[i] = bytes[header_length + i];
      }
      header_length += 4;
    }

    if (payload_length > limits_.max_message_bytes) {
      return fail("WebSocket message too large");
    }
    if (buffer_.size() - offset < header_length + payload_length) {
      break;
    }

    std::string payload(buffer_.data() + offset + header_length,
                        static_cast<std::size_t>(payload_length));
    if (masked) {
      for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<char>(static_cast<std::uint8_t>(payload[i]) ^ mask[i % 4]);
      }
    }
    offset += header_length + static_cast<std::size_t>(payload_length);

    if (opcode >= WebSocketOpcode::k_close) {
      if (!fin) {
        return fail("fragmented WebSocket control frame");
      }
      if (payload.size() > 125) {
        return fail("WebSocket control frame too large");
      }
      if (opcode != WebSocketOpcode::k_close && opcode != WebSocketOpcode::k_ping &&
          opcode != WebSocketOpcode::k_pong) {
        return fail("unknown WebSocket control opcode");
      }

      if (opcode == WebSocketOpcode::k_close) {
        if (payload.size() == 1) {
          return fail("invalid WebSocket close payload");
        }
        if (payload.size() >= 2 && !valid_close_code(read_u16(payload.data()))) {
          return fail("invalid WebSocket close code");
        }
        close_received_ = true;
      }
      controls_.push_back(WebSocketControl{opcode, std::move(payload)});
      continue;
    }

    if (opcode == WebSocketOpcode::k_text || opcode == WebSocketOpcode::k_binary) {
      if (in_message_) {
        return fail("new WebSocket data frame during a fragmented message");
      }
      if (fin) {
        if (opcode == WebSocketOpcode::k_text && !valid_utf8(payload)) {
          return fail("invalid UTF-8 in WebSocket text frame");
        }
        messages_.push_back(
            WebSocketMessage{opcode == WebSocketOpcode::k_binary, std::move(payload)});
      } else {
        in_message_ = true;
        message_binary_ = opcode == WebSocketOpcode::k_binary;
        message_data_ = std::move(payload);
      }
      continue;
    }

    if (opcode == WebSocketOpcode::k_continuation) {
      if (!in_message_) {
        return fail("unexpected WebSocket continuation frame");
      }
      if (message_data_.size() + payload.size() > limits_.max_message_bytes) {
        return fail("WebSocket message too large");
      }
      message_data_ += payload;
      if (fin) {
        if (!message_binary_ && !valid_utf8(message_data_)) {
          return fail("invalid UTF-8 in WebSocket text message");
        }
        messages_.push_back(WebSocketMessage{message_binary_, std::move(message_data_)});
        message_data_.clear();
        in_message_ = false;
      }
      continue;
    }

    return fail("unknown WebSocket opcode");
  }

  buffer_.erase(0, offset);
  state_ = Result::k_ok;
  return state_;
}

WebSocketMessage WebSocketFrameParser::take_message() {
  WebSocketMessage result = std::move(messages_.front());
  messages_.pop_front();
  return result;
}

void WebSocketFrameParser::reset() {
  buffer_.clear();
  state_ = Result::k_need_more;
  error_.clear();
  parse_error_ = WebSocketParseError{};
  messages_.clear();
  controls_.clear();
  close_received_ = false;
  in_message_ = false;
  message_binary_ = false;
  message_data_.clear();
}

WebSocketControl WebSocketFrameParser::take_control() {
  WebSocketControl result = std::move(controls_.front());
  controls_.pop_front();
  return result;
}

std::string websocket_encode_frame(WebSocketOpcode opcode, std::string_view payload,
                                   bool fin, bool mask) {
  std::string output;
  output.reserve(payload.size() + 14);

  std::uint8_t first = static_cast<std::uint8_t>(opcode);
  if (fin) {
    first = static_cast<std::uint8_t>(first | 0x80);
  }
  output.push_back(static_cast<char>(first));

  const std::uint8_t mask_bit = mask ? 0x80 : 0;
  if (payload.size() < 126) {
    output.push_back(static_cast<char>(mask_bit | static_cast<std::uint8_t>(payload.size())));
  } else if (payload.size() <= 0xFFFF) {
    output.push_back(static_cast<char>(mask_bit | 126));
    append_u16(output, static_cast<std::uint16_t>(payload.size()));
  } else {
    output.push_back(static_cast<char>(mask_bit | 127));
    append_u64(output, static_cast<std::uint64_t>(payload.size()));
  }

  if (!mask) {
    output.append(payload.data(), payload.size());
    return output;
  }

  const auto mask_key = random_mask();
  for (auto byte : mask_key) {
    output.push_back(static_cast<char>(byte));
  }
  for (std::size_t i = 0; i < payload.size(); ++i) {
    output.push_back(
        static_cast<char>(static_cast<std::uint8_t>(payload[i]) ^ mask_key[i % 4]));
  }
  return output;
}

}  // namespace cppkit::http
