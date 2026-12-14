#include <cppkit/http/WebSocketFrame.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace {

using cppkit::http::WebSocketFrameParser;

void drain(WebSocketFrameParser& parser) {
  while (parser.has_message()) {
    (void)parser.take_message();
  }
  while (parser.has_control()) {
    (void)parser.take_control();
  }
}

void exercise(bool require_mask, std::string_view input) {
  cppkit::http::WebSocketFrameLimits limits;
  limits.max_message_bytes = 64 * 1024;

  WebSocketFrameParser parser(require_mask, limits);
  std::size_t offset = 0;
  while (offset < input.size()) {
    const std::size_t chunk =
        1 + (static_cast<unsigned char>(input[offset]) % 16U);
    const std::size_t length = std::min(chunk, input.size() - offset);
    const auto result = parser.feed(input.substr(offset, length));
    offset += length;
    drain(parser);
    if (result == WebSocketFrameParser::Result::k_error) {
      return;
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const auto input = std::string_view(reinterpret_cast<const char*>(data), size);
  exercise(false, input);
  exercise(true, input);
  return 0;
}
