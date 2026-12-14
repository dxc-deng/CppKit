#include "TestHarness.h"

#include <cppkit/http/HttpClient.h>
#include <cppkit/http/HttpServer.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>

#include <stdexcept>
#include <string>

using namespace cppkit::http;
using cppkit::net::EventLoopThread;
using cppkit::net::InetAddress;

TEST(HttpServer, GetPostAndErrors) {
  EventLoopThread loop_thread({}, "http-test-server");
  auto* loop = loop_thread.start_loop().value();

  HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpTestServer");
  server.add_route("/hello", [](const HttpRequest&, HttpResponse& response) {
    response.body = "hello";
    response.headers.set("Content-Type", "text/plain");
  });
  server.add_route(Method::k_post, "/echo",
                   [](const HttpRequest& request, HttpResponse& response) {
                     response.body = request.body;
                     response.headers.set("Content-Type",
                                          request.headers.get("Content-Type", "text/plain"));
                   });
  server.add_route(Method::k_post, "/only-post",
                   [](const HttpRequest&, HttpResponse& response) {
                     response.body = "posted";
                   });
  server.add_route("/boom", [](const HttpRequest&, HttpResponse&) {
    throw std::runtime_error("boom");
  });
  server.add_stream_route("/stream", [](const HttpRequest&,
                                        const HttpResponseStream::Ptr& stream) {
    stream->set_header("Content-Type", "text/plain");
    stream->write("hello ");
    stream->write("world");
    stream->finish();
  });
  EXPECT_TRUE(server.start());

  const std::string base =
      "http://127.0.0.1:" + std::to_string(server.listen_address().port());
  HttpClient client;

  HttpResponse response = client.get(base + "/hello").value();
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, std::string("hello"));

  response = client.post(base + "/echo", "payload").value();
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, std::string("payload"));

  response = client.get(base + "/missing").value();
  EXPECT_EQ(response.status, 404);

  response = client.get(base + "/only-post").value();
  EXPECT_EQ(response.status, 405);
  EXPECT_EQ(response.headers.get("Allow").empty(), false);

  response = client.request(Method::k_head, base + "/hello").value();
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, std::string());
  EXPECT_EQ(response.headers.get("Content-Length"), std::string("5"));

  response = client.get(base + "/boom").value();
  EXPECT_EQ(response.status, 500);
  EXPECT_TRUE(response.body.find("internal server error") != std::string::npos);

  EXPECT_EQ(server.tcp_server().metrics().accepted_connections, std::uint64_t{1});

  response = client.get(base + "/stream").value();
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, std::string("hello world"));
  EXPECT_EQ(response.headers.get("Transfer-Encoding"), std::string("chunked"));

  server.stop();
}
