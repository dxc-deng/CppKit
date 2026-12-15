#pragma once

#include <cppkit/net/TcpServer.h>

#include <string>
#include <string_view>

namespace cppkit::net {

// Renders TcpServer metrics in Prometheus text exposition format.
std::string prometheus_metrics(std::string_view prefix,
                               const TcpServer::Metrics& metrics);

}  // namespace cppkit::net
