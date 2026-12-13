#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/HttpTypes.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace cppkit::http {

enum class ParseState {
  k_need_more,
  k_complete,
  k_error,
};

struct ParseLimits {
  std::size_t max_header_bytes = 64 * 1024;
  std::size_t max_body_bytes = 64 * 1024 * 1024;
};

struct ParseError {
  std::error_code code;
  std::string detail;
  int http_status = 400;
};

// Incremental HTTP/1.x parser for one message at a time. Leftover bytes after a
// complete message stay buffered for pipelining: call reset(), then feed({}).
class HttpParser {
 public:
  enum class Mode {
    k_request,
    k_response,
  };

  explicit HttpParser(Mode mode, ParseLimits limits = {});

  ParseState feed(std::string_view data);

  // Call when the peer closes the connection. Finalizes close-delimited
  // response bodies.
  ParseState finish_eof();

  ParseState state() const noexcept { return state_; }
  const std::string& error() const noexcept { return error_; }
  int error_status() const noexcept { return error_status_; }

  // Structured error accessor; null when the parser is not in k_error state.
  const ParseError* parse_error() const noexcept {
    return state_ == ParseState::k_error ? &parse_error_ : nullptr;
  }

  std::size_t buffered_bytes() const noexcept { return buffer_.size(); }

  HttpRequest take_request();
  HttpResponse take_response();

  // Moves bytes left after the completed message (e.g. upgraded WebSocket
  // frames or pipelined data).
  std::string take_buffered_data();

  // For response parsing of HEAD requests: parse headers but no body.
  void set_expect_no_body(bool value) noexcept { expect_no_body_ = value; }

  // Clears the completed/error message but keeps buffered pipelined bytes.
  void reset();

 private:
  ParseState parse();
  bool parse_header_block(std::size_t header_end);
  ParseState parse_content_length_body();
  ParseState parse_chunked_body();
  ParseState fail(std::string message, int status = 400);

  Mode mode_;
  ParseLimits limits_;
  std::string buffer_;
  ParseState state_ = ParseState::k_need_more;
  std::string error_;
  int error_status_ = 400;
  ParseError parse_error_;

  HttpRequest request_;
  HttpResponse response_;

  bool headers_parsed_ = false;
  bool chunked_ = false;
  bool body_until_close_ = false;
  bool expect_no_body_ = false;
  std::size_t content_length_ = 0;
};

}  // namespace cppkit::http
