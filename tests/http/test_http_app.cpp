#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/http/HttpClient.h>
#include <cppkit/http/HttpHealth.h>
#include <cppkit/http/HttpQuery.h>
#include <cppkit/http/HttpServer.h>
#include <cppkit/http/Multipart.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>

#include <string>
#include <vector>

using namespace cppkit;
using namespace cppkit::http;
using cppkit::net::EventLoopThread;
using cppkit::net::InetAddress;

TEST(HttpQuery, QueryUrlEncodingAndForm) {
  auto query = parse_query("?a=1&name=hello+world&empty=&flag");
  EXPECT_TRUE(query.has_value());
  EXPECT_EQ(query->get("a"), std::string("1"));
  EXPECT_EQ(query->get("name"), std::string("hello world"));
  EXPECT_TRUE(query->has("empty"));
  EXPECT_EQ(query->get("empty", "fallback"), std::string());
  EXPECT_TRUE(query->has("flag"));
  EXPECT_EQ(query->size(), std::size_t{4});

  auto decoded = url_decode("a%20b%26c");
  EXPECT_TRUE(decoded.has_value());
  EXPECT_EQ(*decoded, std::string("a b&c"));
  EXPECT_EQ(url_encode("a b&"), std::string("a%20b%26"));

  auto form = parse_urlencoded("x=1&y=two+words");
  EXPECT_TRUE(form.has_value());
  EXPECT_EQ(form->get("x"), std::string("1"));
  EXPECT_EQ(form->get("y"), std::string("two words"));

  auto invalid = url_decode("bad%ZZ");
  EXPECT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.error().code(), make_error_code(errc::k_invalid_value));
}

TEST(HttpQuery, CookieParsingAndSerialization) {
  auto cookies = parse_cookie_header("session=abc123; theme=dark; flag=");
  EXPECT_TRUE(cookies.has_value());
  EXPECT_EQ(cookies->size(), std::size_t{3});
  EXPECT_EQ((*cookies)[0].name, std::string("session"));
  EXPECT_EQ((*cookies)[0].value, std::string("abc123"));
  EXPECT_EQ(serialize_cookies(*cookies),
            std::string("session=abc123; theme=dark; flag="));

  auto invalid = parse_cookie_header("not-a-pair");
  EXPECT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.error().code(), make_error_code(errc::k_invalid_value));
}

TEST(Multipart, ParsesFieldsAndFileParts) {
  const std::string body =
      "--boundary\r\n"
      "Content-Disposition: form-data; name=\"field\"\r\n"
      "\r\n"
      "value\r\n"
      "--boundary\r\n"
      "Content-Disposition: form-data; name=\"file\"; filename=\"a.txt\"\r\n"
      "Content-Type: text/plain\r\n"
      "\r\n"
      "hello\r\n"
      "--boundary--\r\n";

  auto parts = parse_multipart("multipart/form-data; boundary=boundary", body);
  EXPECT_TRUE(parts.has_value());
  EXPECT_EQ(parts->size(), std::size_t{2});
  EXPECT_EQ((*parts)[0].name, std::string("field"));
  EXPECT_EQ((*parts)[0].data, std::string("value"));
  EXPECT_EQ((*parts)[1].name, std::string("file"));
  EXPECT_EQ((*parts)[1].filename, std::string("a.txt"));
  EXPECT_EQ((*parts)[1].content_type, std::string("text/plain"));
  EXPECT_EQ((*parts)[1].data, std::string("hello"));

  auto invalid = parse_multipart("multipart/form-data", body);
  EXPECT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.error().code(), make_error_code(errc::k_protocol));
}

TEST(HttpServerApp, PathParamsAndMiddleware) {
  EventLoopThread loop_thread({}, "http-app-test");
  auto* loop = loop_thread.start_loop().value();

  HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpAppTestServer");
  server.use([](const HttpRequest&, HttpResponse& response,
                const std::function<void()>& next) {
    response.headers.set("X-Middleware", "applied");
    next();
  });
  server.use([](const HttpRequest& request, HttpResponse& response,
                const std::function<void()>& next) {
    if (request.path() == "/blocked") {
      response.status = 403;
      response.body = "blocked";
      return;
    }
    next();
  });
  server.add_route(Method::k_get, "/users/{id}/posts/{post}",
                   [](const HttpRequest& request, HttpResponse& response) {
                     const auto query = parse_query(request.query());
                     const std::string extra =
                         query ? query->get("q") : std::string();
                     response.body = request.param("id") + ":" +
                                     request.param("post") + ":" + extra;
                   });
  server.add_route("/blocked", [](const HttpRequest&, HttpResponse& response) {
    response.body = "should not run";
  });
  server.add_route(Method::k_post, "/users/{id}",
                   [](const HttpRequest&, HttpResponse& response) {
                     response.body = "posted";
                   });
  EXPECT_TRUE(server.start());

  const std::string base =
      "http://127.0.0.1:" + std::to_string(server.listen_address().port());
  HttpClient client;

  auto response = client.get(base + "/users/42/posts/7?q=ok");
  EXPECT_TRUE(response.has_value());
  EXPECT_EQ(response->status, 200);
  EXPECT_EQ(response->body, std::string("42:7:ok"));
  EXPECT_EQ(response->headers.get("X-Middleware"), std::string("applied"));

  auto blocked = client.get(base + "/blocked");
  EXPECT_TRUE(blocked.has_value());
  EXPECT_EQ(blocked->status, 403);
  EXPECT_EQ(blocked->body, std::string("blocked"));

  auto wrong_method = client.get(base + "/users/42");
  EXPECT_TRUE(wrong_method.has_value());
  EXPECT_EQ(wrong_method->status, 405);
  EXPECT_EQ(wrong_method->headers.get("X-Middleware"), std::string("applied"));

  server.stop();
}

TEST(HttpServerApp, HealthReadyAndMetricsRoutes) {
  EventLoopThread loop_thread({}, "http-health-test");
  auto* loop = loop_thread.start_loop().value();

  HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpHealthServer");
  bool ready = true;
  install_health_routes(server, [&ready] { return ready; });
  install_metrics_route(server, "test");
  EXPECT_TRUE(server.start());

  const std::string base =
      "http://127.0.0.1:" + std::to_string(server.listen_address().port());
  HttpClient client;

  auto health = client.get(base + "/health");
  EXPECT_TRUE(health.has_value());
  EXPECT_EQ(health->status, 200);
  EXPECT_EQ(health->body, std::string("ok\n"));

  auto ready_response = client.get(base + "/ready");
  EXPECT_TRUE(ready_response.has_value());
  EXPECT_EQ(ready_response->status, 200);

  ready = false;
  auto not_ready = client.get(base + "/ready");
  EXPECT_TRUE(not_ready.has_value());
  EXPECT_EQ(not_ready->status, 503);

  auto metrics = client.get(base + "/metrics");
  EXPECT_TRUE(metrics.has_value());
  EXPECT_EQ(metrics->status, 200);
  EXPECT_TRUE(metrics->body.find("test_accepted_connections_total") !=
              std::string::npos);
  EXPECT_TRUE(metrics->body.find("test_active_connections") !=
              std::string::npos);

  server.stop();
}
