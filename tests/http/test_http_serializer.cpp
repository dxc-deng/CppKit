#include "HttpTestPrint.h"
#include "TestHarness.h"

#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>

#include <stdexcept>
#include <string>

using namespace cppkit;
using namespace cppkit::http;

TEST(HttpSerializer, RequestRoundTrip) {
  HttpRequest request;
  request.method = Method::k_post;
  request.target = "/submit?x=1";
  request.version = Version::k_http_11;
  request.headers.set("Host", "example.com");
  request.headers.set("Content-Type", "text/plain");
  request.body = "payload";
  request.keep_alive = false;

  const std::string wire = serialize(request).value();
  EXPECT_TRUE(wire.find("Content-Length: 7\r\n") != std::string::npos);

  HttpParser parser(HttpParser::Mode::k_request);
  EXPECT_TRUE(parser.feed(wire) == ParseState::k_complete);
  HttpRequest parsed = parser.take_request();
  EXPECT_TRUE(parsed.method == Method::k_post);
  EXPECT_EQ(parsed.target, std::string("/submit?x=1"));
  EXPECT_EQ(parsed.body, std::string("payload"));
  EXPECT_FALSE(parsed.keep_alive);
}

TEST(HttpSerializer, ResponseRoundTrip) {
  HttpResponse response;
  response.status = 201;
  response.version = Version::k_http_11;
  response.headers.set("Content-Type", "application/json");
  response.body = "{\"ok\":true}";
  response.keep_alive = true;

  const std::string wire = serialize(response).value();
  HttpParser parser(HttpParser::Mode::k_response);
  EXPECT_TRUE(parser.feed(wire) == ParseState::k_complete);

  HttpResponse parsed = parser.take_response();
  EXPECT_EQ(parsed.status, 201);
  EXPECT_EQ(parsed.body, std::string("{\"ok\":true}"));
  EXPECT_TRUE(parsed.keep_alive);
}

TEST(HttpSerializer, HeadResponseOmitsBody) {
  HttpResponse response;
  response.status = 200;
  response.body = "hello";

  const std::string wire = serialize(response, false).value();
  EXPECT_TRUE(wire.find("Content-Length: 5\r\n") != std::string::npos);
  EXPECT_TRUE(wire.size() < 5 || wire.substr(wire.size() - 5) != "hello");

  HttpParser parser(HttpParser::Mode::k_response);
  parser.set_expect_no_body(true);
  EXPECT_TRUE(parser.feed(wire) == ParseState::k_complete);
  HttpResponse parsed = parser.take_response();
  EXPECT_EQ(parsed.body, std::string());
}

TEST(HttpSerializer, RejectsHeaderInjection) {
  HttpRequest request;
  request.headers.set("X-Test", "value\r\nInjected: 1");

  auto wire = serialize(request);
  EXPECT_FALSE(wire.has_value());
  EXPECT_EQ(wire.error().code(), make_error_code(errc::k_protocol));
}
