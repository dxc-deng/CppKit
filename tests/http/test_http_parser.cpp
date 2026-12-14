#include "HttpTestPrint.h"
#include "TestHarness.h"

#include <cppkit/http/HttpParser.h>

#include <string>

using namespace cppkit::http;

TEST(HttpParser, ParsesRequestWithContentLength) {
  HttpParser parser(HttpParser::Mode::k_request);
  const std::string wire =
      "POST /upload?x=1 HTTP/1.1\r\n"
      "Host: example.com\r\n"
      "Content-Length: 5\r\n"
      "\r\n"
      "hello";

  EXPECT_TRUE(parser.feed(wire) == ParseState::k_complete);
  HttpRequest request = parser.take_request();
  EXPECT_TRUE(request.method == Method::k_post);
  EXPECT_EQ(request.target, std::string("/upload?x=1"));
  EXPECT_EQ(request.path(), std::string("/upload"));
  EXPECT_EQ(request.query(), std::string("x=1"));
  EXPECT_TRUE(request.version == Version::k_http_11);
  EXPECT_EQ(request.headers.get("host"), std::string("example.com"));
  EXPECT_EQ(request.body, std::string("hello"));
  EXPECT_TRUE(request.keep_alive);
}

TEST(HttpParser, ParsesChunkedRequestAcrossFeeds) {
  HttpParser parser(HttpParser::Mode::k_request);
  const std::string wire =
      "POST /upload HTTP/1.1\r\n"
      "Transfer-Encoding: chunked\r\n"
      "\r\n"
      "5\r\nhello\r\n"
      "6\r\n world\r\n"
      "0\r\n\r\n";

  for (std::size_t i = 0; i + 3 < wire.size(); i += 3) {
    parser.feed(std::string_view(wire).substr(i, 3));
  }
  const std::size_t parsed = (wire.size() / 3) * 3;
  EXPECT_TRUE(parser.feed(std::string_view(wire).substr(parsed)) == ParseState::k_complete);

  HttpRequest request = parser.take_request();
  EXPECT_EQ(request.body, std::string("hello world"));
}

TEST(HttpParser, SupportsPipeliningAfterReset) {
  HttpParser parser(HttpParser::Mode::k_request);
  const std::string wire =
      "GET /one HTTP/1.1\r\nHost: a\r\n\r\n"
      "GET /two HTTP/1.1\r\nHost: a\r\n\r\n";

  EXPECT_TRUE(parser.feed(wire) == ParseState::k_complete);
  HttpRequest first = parser.take_request();
  EXPECT_EQ(first.target, std::string("/one"));
  EXPECT_TRUE(parser.buffered_bytes() > 0);

  parser.reset();
  EXPECT_TRUE(parser.feed({}) == ParseState::k_complete);
  HttpRequest second = parser.take_request();
  EXPECT_EQ(second.target, std::string("/two"));
}

TEST(HttpParser, ParsesChunkedResponse) {
  HttpParser parser(HttpParser::Mode::k_response);
  const std::string wire =
      "HTTP/1.1 200 OK\r\n"
      "Transfer-Encoding: chunked\r\n"
      "\r\n"
      "4\r\nbody\r\n"
      "0\r\n\r\n";

  EXPECT_TRUE(parser.feed(wire) == ParseState::k_complete);
  HttpResponse response = parser.take_response();
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, std::string("body"));
}

TEST(HttpParser, ParsesCloseDelimitedResponse) {
  HttpParser parser(HttpParser::Mode::k_response);
  EXPECT_EQ(parser.feed("HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nhello"),
            ParseState::k_need_more);
  EXPECT_TRUE(parser.finish_eof() == ParseState::k_complete);

  HttpResponse response = parser.take_response();
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, std::string("hello"));
  EXPECT_FALSE(response.keep_alive);
}

TEST(HttpParser, EnforcesLimits) {
  ParseLimits limits;
  limits.max_header_bytes = 16;
  limits.max_body_bytes = 4;

  HttpParser header_parser(HttpParser::Mode::k_request, limits);
  EXPECT_EQ(header_parser.feed("GET / HTTP/1.1\r\nHost: example.com\r\n\r\n"),
            ParseState::k_error);
  EXPECT_EQ(header_parser.parse_error()->http_status, 431);

  HttpParser body_parser(HttpParser::Mode::k_request, ParseLimits{1024, 4});
  const std::string wire =
      "POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello";
  EXPECT_TRUE(body_parser.feed(wire) == ParseState::k_error);
  EXPECT_EQ(body_parser.parse_error()->http_status, 413);
}

TEST(HttpParser, RejectsMalformedMessages) {
  HttpParser parser(HttpParser::Mode::k_request);
  EXPECT_TRUE(parser.feed("GET /missing-version\r\n\r\n") == ParseState::k_error);

  HttpParser bad_length(HttpParser::Mode::k_request);
  EXPECT_EQ(bad_length.feed("POST / HTTP/1.1\r\nContent-Length: nope\r\n\r\n"),
            ParseState::k_error);

  HttpParser bad_chunk(HttpParser::Mode::k_request);
  EXPECT_EQ(bad_chunk.feed(
                "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n"),
            ParseState::k_error);

  HttpParser smuggling(HttpParser::Mode::k_request);
  EXPECT_EQ(smuggling.feed(
                "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nx"),
            ParseState::k_error);

  HttpParser both(HttpParser::Mode::k_request);
  EXPECT_EQ(both.feed(
                "POST / HTTP/1.1\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n"),
            ParseState::k_error);
}
