#pragma once

#include <cppkit/http/HttpServer.h>

#include <functional>
#include <string>

namespace cppkit::http {

// Adds GET /health and GET /ready. ready is called per /ready request; empty
// means always ready.
void install_health_routes(HttpServer& server, std::function<bool()> ready = {});

// Adds GET /metrics using Prometheus text format.
void install_metrics_route(HttpServer& server, std::string prefix = "cppkit");

}  // namespace cppkit::http
