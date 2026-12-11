#include <cppkit/http/HttpServer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>

#include <iostream>

int main() {
  cppkit::net::EventLoop loop;
  cppkit::http::HttpServer server(&loop, cppkit::net::InetAddress("0.0.0.0", 8080),
                                  "HttpExample");

  server.add_route("/", [](const cppkit::http::HttpRequest&, cppkit::http::HttpResponse& response) {
    response.body = "CppKit HTTP server\n";
    response.headers.set("Content-Type", "text/plain");
  });

  server.add_route("/hello", [](const cppkit::http::HttpRequest&,
                                cppkit::http::HttpResponse& response) {
    response.body = "hello from CppKit\n";
    response.headers.set("Content-Type", "text/plain");
  });

  server.add_route(cppkit::http::Method::k_post, "/echo",
                   [](const cppkit::http::HttpRequest& request,
                      cppkit::http::HttpResponse& response) {
                     response.body = request.body;
                     response.headers.set("Content-Type",
                                          request.headers.get("Content-Type", "text/plain"));
                   });

  if (!server.start()) {
    std::cerr << "failed to start HTTP server\n";
    return 1;
  }

  std::cout << "HTTP server listening on " << server.listen_address().to_ip_port() << '\n';
  loop.loop();
  server.stop();
}
