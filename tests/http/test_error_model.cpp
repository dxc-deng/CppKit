#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/http/HttpClient.h>
#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>
#include <cppkit/http/WebSocketClient.h>
#include <cppkit/http/WebSocketFrame.h>

#include <string>

using namespace cppkit;
using namespace cppkit::http;

TEST(HttpError, ParserExposesStructuredError) {
  HttpParser parser(HttpParser::Mode::k_request);
  EXPECT_TRUE(parser.feed("GET /\r\n\r\n") == ParseState::k_error);

  const ParseError* error = parser.parse_error();
  EXPECT_TRUE(error != nullptr);
  if (error != nullptr) {
    EXPECT_EQ(error->code, make_error_code(errc::k_protocol));
    EXPECT_EQ(error->http_status, 400);
    EXPECT_FALSE(error->detail.empty());
  }
}

TEST(HttpError, ParserOverflowUsesOverflowCode) {
  HttpParser parser(HttpParser::Mode::k_request, ParseLimits{8, 1024});
  EXPECT_TRUE(parser.feed("GET / HTTP/1.1\r\nHost: example.com\r\n\r\n") ==
              ParseState::k_error);
  const ParseError* error = parser.parse_error();
  EXPECT_TRUE(error != nullptr);
  if (error != nullptr) {
    EXPECT_EQ(error->code, make_error_code(errc::k_overflow));
    EXPECT_EQ(error->http_status, 431);
  }
}

TEST(HttpError, SerializerRejectsHeaderInjection) {
  HttpRequest request;
  request.target = "/";
  request.headers.set("X-Test", "value\r\nInjected: yes");

  auto wire = try_serialize(request);
  EXPECT_FALSE(wire.has_value());
  EXPECT_EQ(wire.error().code(), make_error_code(errc::k_protocol));
}

TEST(HttpError, InvalidUrlsAreInvalidUrl) {
  HttpClient client;
  auto http = client.try_get("ftp://127.0.0.1/");
  EXPECT_FALSE(http.has_value());
  EXPECT_EQ(http.error().code(), make_error_code(errc::k_invalid_url));

  WebSocketClient websocket;
  auto ws = websocket.try_connect("http://127.0.0.1/");
  EXPECT_FALSE(ws.has_value());
  EXPECT_EQ(ws.error().code(), make_error_code(errc::k_invalid_url));
}

TEST(HttpError, WebSocketDisconnectedAndFrameErrors) {
  WebSocketClient client;
  auto message = client.try_receive();
  EXPECT_FALSE(message.has_value());
  EXPECT_EQ(message.error().code(), make_error_code(errc::k_not_connected));

  WebSocketFrameParser parser(true);
  EXPECT_TRUE(parser.feed(websocket_encode_frame(WebSocketOpcode::k_text, "x", true,
                                                 false)) ==
              WebSocketFrameParser::Result::k_error);
  const WebSocketParseError* error = parser.parse_error();
  EXPECT_TRUE(error != nullptr);
  if (error != nullptr) {
    EXPECT_EQ(error->code, make_error_code(errc::k_protocol));
  }
}
