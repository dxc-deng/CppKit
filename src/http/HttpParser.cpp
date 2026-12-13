#include <cppkit/http/HttpParser.h>

#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <system_error>
#include <utility>
#include <vector>

namespace cppkit::http {
namespace {

bool contains_token(std::string_view value, std::string_view token) {
  std::size_t begin = 0;
  while (begin <= value.size()) {
    const std::size_t comma = value.find(',', begin);
    const std::size_t end = comma == std::string_view::npos ? value.size() : comma;
    if (iequals(trim(value.substr(begin, end - begin)), token)) {
      return true;
    }
    if (comma == std::string_view::npos) {
      break;
    }
    begin = comma + 1;
  }
  return false;
}

bool parse_decimal(std::string_view text, std::size_t* value) {
  if (text.empty()) {
    return false;
  }
  std::size_t result = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), result);
  if (error != std::errc() || end != text.data() + text.size()) {
    return false;
  }
  *value = result;
  return true;
}

bool parse_hex(std::string_view text, std::size_t* value) {
  if (text.empty()) {
    return false;
  }
  std::size_t result = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), result, 16);
  if (error != std::errc() || end != text.data() + text.size()) {
    return false;
  }
  *value = result;
  return true;
}

}  // namespace

HttpParser::HttpParser(Mode mode, ParseLimits limits)
    : mode_(mode), limits_(limits) {}

ParseState HttpParser::feed(std::string_view data) {
  if (state_ == ParseState::k_complete || state_ == ParseState::k_error) {
    return state_;
  }
  buffer_.append(data.data(), data.size());
  return parse();
}

ParseState HttpParser::finish_eof() {
  if (state_ == ParseState::k_complete || state_ == ParseState::k_error) {
    return state_;
  }
  if (!headers_parsed_) {
    return fail("unexpected EOF before HTTP headers");
  }
  if (chunked_) {
    return fail("unexpected EOF in chunked body");
  }
  if (body_until_close_) {
    if (buffer_.size() > limits_.max_body_bytes) {
      return fail("HTTP body too large", 413);
    }
    if (mode_ == Mode::k_request) {
      request_.body = std::move(buffer_);
    } else {
      response_.body = std::move(buffer_);
    }
    buffer_.clear();
    state_ = ParseState::k_complete;
    return state_;
  }
  if (buffer_.size() < content_length_) {
    return fail("unexpected EOF in HTTP body");
  }
  return parse_content_length_body();
}

ParseState HttpParser::parse() {
  if (!headers_parsed_) {
    const std::size_t header_end = buffer_.find("\r\n\r\n");
    if (header_end == std::string::npos) {
      if (buffer_.size() > limits_.max_header_bytes) {
        return fail("HTTP headers too large", 431);
      }
      return ParseState::k_need_more;
    }
    if (header_end + 4 > limits_.max_header_bytes) {
      return fail("HTTP headers too large", 431);
    }
    if (!parse_header_block(header_end)) {
      return ParseState::k_error;
    }
    buffer_.erase(0, header_end + 4);
    headers_parsed_ = true;
  }

  if (chunked_) {
    return parse_chunked_body();
  }
  if (body_until_close_) {
    return ParseState::k_need_more;
  }
  return parse_content_length_body();
}

bool HttpParser::parse_header_block(std::size_t header_end) {
  std::string_view block(buffer_.data(), header_end);
  std::size_t line_begin = 0;

  const auto next_line = [&block, &line_begin]() -> std::string_view {
    if (line_begin > block.size()) {
      return {};
    }
    const std::size_t end = block.find("\r\n", line_begin);
    if (end == std::string_view::npos) {
      const std::string_view line = block.substr(line_begin);
      line_begin = block.size() + 1;
      return line;
    }
    const std::string_view line = block.substr(line_begin, end - line_begin);
    line_begin = end + 2;
    return line;
  };

  const std::string_view start_line = next_line();
  if (start_line.empty()) {
    fail("missing HTTP start line");
    return false;
  }

  if (mode_ == Mode::k_request) {
    const std::size_t first_space = start_line.find(' ');
    const std::size_t second_space =
        first_space == std::string_view::npos ? std::string_view::npos
                                              : start_line.find(' ', first_space + 1);
    if (first_space == std::string_view::npos || second_space == std::string_view::npos) {
      fail("malformed HTTP request line");
      return false;
    }
    request_.method = method_from_string(start_line.substr(0, first_space));
    request_.target =
        std::string(start_line.substr(first_space + 1, second_space - first_space - 1));
    request_.version = version_from_string(start_line.substr(second_space + 1));
    if (request_.target.empty()) {
      fail("empty HTTP request target");
      return false;
    }
    if (request_.version == Version::k_unknown) {
      fail("unsupported HTTP version", 505);
      return false;
    }
  } else {
    const std::size_t first_space = start_line.find(' ');
    if (first_space == std::string_view::npos) {
      fail("malformed HTTP status line");
      return false;
    }
    response_.version = version_from_string(start_line.substr(0, first_space));
    if (response_.version == Version::k_unknown) {
      fail("unsupported HTTP version", 505);
      return false;
    }
    const std::string_view rest = start_line.substr(first_space + 1);
    const std::size_t second_space = rest.find(' ');
    const std::string_view status_text =
        second_space == std::string_view::npos ? rest : rest.substr(0, second_space);
    std::size_t status = 0;
    if (!parse_decimal(status_text, &status) || status < 100 || status > 999) {
      fail("invalid HTTP status code");
      return false;
    }
    response_.status = static_cast<int>(status);
  }

  HttpHeaders* headers =
      mode_ == Mode::k_request ? &request_.headers : &response_.headers;

  while (true) {
    const std::string_view line = next_line();
    if (line.empty()) {
      break;
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0) {
      fail("malformed HTTP header");
      return false;
    }
    std::string name = trim(line.substr(0, colon));
    std::string value = trim(line.substr(colon + 1));
    if (name.empty() || name.find_first_of("\r\n") != std::string::npos ||
        value.find_first_of("\r\n") != std::string::npos) {
      fail("invalid HTTP header");
      return false;
    }
    headers->add(std::move(name), std::move(value));
  }

  const std::string transfer_encoding = headers->get("Transfer-Encoding");
  if (!transfer_encoding.empty()) {
    chunked_ = contains_token(transfer_encoding, "chunked");
  }

  std::string content_length;
  int content_length_count = 0;
  for (const auto& [name, value] : headers->entries()) {
    if (!iequals(name, "Content-Length")) {
      continue;
    }
    if (content_length_count > 0 && value != content_length) {
      fail("conflicting Content-Length headers");
      return false;
    }
    content_length = value;
    ++content_length_count;
  }
  if (content_length_count > 0 && !transfer_encoding.empty()) {
    fail("both Transfer-Encoding and Content-Length are present");
    return false;
  }

  if (!chunked_ && !content_length.empty()) {
    if (!parse_decimal(content_length, &content_length_)) {
      fail("invalid Content-Length");
      return false;
    }
    if (content_length_ > limits_.max_body_bytes) {
      fail("HTTP body too large", 413);
      return false;
    }
  }

  const std::string connection = headers->get("Connection");
  bool keep_alive = mode_ == Mode::k_request ? request_.version == Version::k_http_11
                                             : response_.version == Version::k_http_11;
  if (!connection.empty()) {
    if (contains_token(connection, "close")) {
      keep_alive = false;
    } else if (contains_token(connection, "keep-alive")) {
      keep_alive = true;
    }
  }

  if (mode_ == Mode::k_request) {
    request_.keep_alive = keep_alive;
  } else {
    response_.keep_alive = keep_alive;
    const bool body_forbidden =
        response_.status < 200 || response_.status == 204 || response_.status == 304;
    if (body_forbidden || expect_no_body_) {
      chunked_ = false;
      content_length_ = 0;
      body_until_close_ = false;
    } else if (!chunked_ && content_length.empty()) {
      body_until_close_ = true;
    }
  }

  return true;
}

ParseState HttpParser::parse_content_length_body() {
  if (buffer_.size() < content_length_) {
    return ParseState::k_need_more;
  }

  std::string body = buffer_.substr(0, content_length_);
  buffer_.erase(0, content_length_);
  if (mode_ == Mode::k_request) {
    request_.body = std::move(body);
  } else {
    response_.body = std::move(body);
  }
  state_ = ParseState::k_complete;
  return state_;
}

ParseState HttpParser::parse_chunked_body() {
  std::size_t position = 0;
  std::string body;
  bool complete = false;

  while (!complete) {
    const std::size_t line_end = buffer_.find("\r\n", position);
    if (line_end == std::string::npos) {
      if (buffer_.size() - position > 8192) {
        return fail("chunk size line too long");
      }
      return ParseState::k_need_more;
    }

    std::string_view size_line(buffer_.data() + position, line_end - position);
    const std::size_t extension = size_line.find(';');
    if (extension != std::string_view::npos) {
      size_line = size_line.substr(0, extension);
    }
    std::size_t chunk_size = 0;
    if (!parse_hex(trim(size_line), &chunk_size)) {
      return fail("invalid chunk size");
    }
    position = line_end + 2;

    if (chunk_size == 0) {
      while (true) {
        const std::size_t trailer_end = buffer_.find("\r\n", position);
        if (trailer_end == std::string::npos) {
          return ParseState::k_need_more;
        }
        if (trailer_end == position) {
          position += 2;
          complete = true;
          break;
        }
        position = trailer_end + 2;
      }
      break;
    }

    if (buffer_.size() - position < chunk_size + 2) {
      return ParseState::k_need_more;
    }
    if (body.size() + chunk_size > limits_.max_body_bytes) {
      return fail("HTTP body too large", 413);
    }
    body.append(buffer_.data() + position, chunk_size);
    position += chunk_size;
    if (buffer_.compare(position, 2, "\r\n") != 0) {
      return fail("missing CRLF after chunk");
    }
    position += 2;
  }

  buffer_.erase(0, position);
  if (mode_ == Mode::k_request) {
    request_.body = std::move(body);
  } else {
    response_.body = std::move(body);
  }
  state_ = ParseState::k_complete;
  return state_;
}

ParseState HttpParser::fail(std::string message, int status) {
  error_ = std::move(message);
  error_status_ = status;

  errc code = errc::k_protocol;
  if (status == 413 || status == 431) {
    code = errc::k_overflow;
  } else if (status == 505) {
    code = errc::k_unsupported;
  }
  parse_error_ = ParseError{make_error_code(code), error_, status};
  state_ = ParseState::k_error;
  return state_;
}

HttpRequest HttpParser::take_request() {
  HttpRequest result = std::move(request_);
  request_ = HttpRequest{};
  return result;
}

HttpResponse HttpParser::take_response() {
  HttpResponse result = std::move(response_);
  response_ = HttpResponse{};
  return result;
}

std::string HttpParser::take_buffered_data() {
  std::string data = std::move(buffer_);
  buffer_.clear();
  return data;
}

void HttpParser::reset() {
  state_ = ParseState::k_need_more;
  error_.clear();
  error_status_ = 400;
  parse_error_ = ParseError{};
  request_ = HttpRequest{};
  response_ = HttpResponse{};
  headers_parsed_ = false;
  chunked_ = false;
  body_until_close_ = false;
  content_length_ = 0;
}

}  // namespace cppkit::http
