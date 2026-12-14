#include <cppkit/http/HttpParser.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace {

using cppkit::http::HttpParser;
using cppkit::http::ParseState;

void drain(HttpParser& parser, HttpParser::Mode mode) {
  if (mode == HttpParser::Mode::k_request) {
    (void)parser.take_request();
  } else {
    (void)parser.take_response();
  }
}

void exercise(HttpParser::Mode mode, std::string_view input) {
  cppkit::http::ParseLimits limits;
  if (!input.empty() && (static_cast<unsigned char>(input.front()) & 1U) != 0) {
    limits.max_header_bytes = 1024;
    limits.max_body_bytes = 4096;
  }

  HttpParser parser(mode, limits);
  std::size_t offset = 0;
  while (offset < input.size()) {
    const std::size_t chunk =
        1 + (static_cast<unsigned char>(input[offset]) % 32U);
    const std::size_t length = std::min(chunk, input.size() - offset);
    ParseState state = parser.feed(input.substr(offset, length));
    offset += length;

    while (state == ParseState::k_complete) {
      drain(parser, mode);
      parser.reset();
      state = parser.feed({});
    }
    if (state == ParseState::k_error) {
      return;
    }
  }

  if (parser.finish_eof() == ParseState::k_complete) {
    drain(parser, mode);
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const auto input = std::string_view(reinterpret_cast<const char*>(data), size);
  exercise(HttpParser::Mode::k_request, input);
  exercise(HttpParser::Mode::k_response, input);
  return 0;
}
