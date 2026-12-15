#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/http/HttpClient.h>
#include <cppkit/http/HttpServer.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>

using namespace cppkit;
using namespace cppkit::http;
using namespace std::chrono_literals;
using cppkit::net::EventLoopThread;
using cppkit::net::InetAddress;

namespace {

std::string base_url(const HttpServer& server) {
  return "http://127.0.0.1:" + std::to_string(server.listen_address().port());
}

}  // namespace

TEST(HttpClient, ReusesKeepAliveConnection) {
  EventLoopThread loop_thread({}, "http-client-pool");
  auto* loop = loop_thread.start_loop().value();

  HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpClientPoolServer");
  server.add_route("/ping", [](const HttpRequest&, HttpResponse& response) {
    response.body = "pong";
  });
  EXPECT_TRUE(server.start());

  HttpClient client;
  const std::string base = base_url(server);
  for (int i = 0; i < 5; ++i) {
    auto response = client.get(base + "/ping");
    EXPECT_TRUE(response.has_value());
    EXPECT_EQ(response->status, 200);
    EXPECT_EQ(response->body, std::string("pong"));
  }
  EXPECT_EQ(server.tcp_server().metrics().accepted_connections, std::uint64_t{1});

  server.stop();
}

TEST(HttpClient, ReadTimeoutReturnsTimeout) {
  EventLoopThread loop_thread({}, "http-client-timeout");
  auto* loop = loop_thread.start_loop().value();

  HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpClientTimeoutServer");
  server.add_route("/slow", [](const HttpRequest&, HttpResponse& response) {
    std::this_thread::sleep_for(300ms);
    response.body = "late";
  });
  EXPECT_TRUE(server.start());

  HttpClientOptions options;
  options.read_timeout = 100ms;
  HttpClient client(options);
  auto response = client.get(base_url(server) + "/slow");
  EXPECT_FALSE(response.has_value());
  EXPECT_EQ(response.error().code(), make_error_code(errc::k_timeout));

  server.stop();
}

TEST(HttpClient, LargeBodyRoundTrip) {
  EventLoopThread loop_thread({}, "http-client-large-body");
  auto* loop = loop_thread.start_loop().value();

  HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpClientBodyServer");
  server.add_route(Method::k_post, "/echo",
                   [](const HttpRequest& request, HttpResponse& response) {
                     response.body = request.body;
                   });
  EXPECT_TRUE(server.start());

  const std::string body(256 * 1024, 'x');
  HttpClient client;
  auto response = client.post(base_url(server) + "/echo", body);
  EXPECT_TRUE(response.has_value());
  EXPECT_EQ(response->status, 200);
  EXPECT_EQ(response->body.size(), body.size());
  EXPECT_TRUE(response->body == body);

  server.stop();
}

TEST(HttpClient, HttpsWithoutTransportFactoryIsUnsupported) {
  HttpClient client;
  auto response = client.get("https://127.0.0.1:1/");
  EXPECT_FALSE(response.has_value());
  if (!response) {
    EXPECT_EQ(response.error().code(), make_error_code(errc::k_unsupported));
  }
}
