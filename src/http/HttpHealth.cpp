#include <cppkit/http/HttpHealth.h>

#include <cppkit/net/Prometheus.h>

#include <utility>

namespace cppkit::http {

void install_health_routes(HttpServer& server, std::function<bool()> ready) {
  server.add_route(Method::k_get, "/health",
                   [](const HttpRequest&, HttpResponse& response) {
                     response.status = 200;
                     response.headers.set("Content-Type", "text/plain");
                     response.body = "ok\n";
                   });
  server.add_route(Method::k_get, "/ready",
                   [ready = std::move(ready)](const HttpRequest&,
                                              HttpResponse& response) {
                     const bool is_ready = !ready || ready();
                     response.status = is_ready ? 200 : 503;
                     response.headers.set("Content-Type", "text/plain");
                     response.body = is_ready ? "ready\n" : "not ready\n";
                   });
}

void install_metrics_route(HttpServer& server, std::string prefix) {
  server.add_route(
      Method::k_get, "/metrics",
      [&server, prefix = std::move(prefix)](const HttpRequest&,
                                            HttpResponse& response) {
        response.status = 200;
        response.headers.set("Content-Type",
                             "text/plain; version=0.0.4; charset=utf-8");
        response.body =
            net::prometheus_metrics(prefix, server.tcp_server().metrics());
      });
}

}  // namespace cppkit::http
