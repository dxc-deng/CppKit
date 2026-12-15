#include <cppkit/net/Prometheus.h>

#include <cctype>
#include <string>

namespace cppkit::net {
namespace {

std::string sanitize_prefix(std::string_view prefix) {
  std::string result;
  result.reserve(prefix.size());
  for (char value : prefix) {
    if (std::isalnum(static_cast<unsigned char>(value)) != 0 || value == '_') {
      result.push_back(value);
    } else {
      result.push_back('_');
    }
  }
  if (result.empty() || std::isdigit(static_cast<unsigned char>(result.front())) != 0) {
    result = "cppkit_" + result;
  }
  return result;
}

void append_metric(std::string& output, const std::string& name,
                   std::string_view type, std::uint64_t value,
                   std::string_view help) {
  output += "# HELP " + name + " " + std::string(help) + "\n";
  output += "# TYPE " + name + " " + std::string(type) + "\n";
  output += name + " " + std::to_string(value) + "\n";
}

}  // namespace

std::string prometheus_metrics(std::string_view prefix,
                               const TcpServer::Metrics& metrics) {
  const std::string base = sanitize_prefix(prefix);
  std::string output;
  append_metric(output, base + "_accepted_connections_total", "counter",
                metrics.accepted_connections,
                "Total accepted TCP connections");
  append_metric(output, base + "_rejected_connections_total", "counter",
                metrics.rejected_connections,
                "Total rejected TCP connections");
  append_metric(output, base + "_closed_connections_total", "counter",
                metrics.closed_connections,
                "Total closed TCP connections");
  append_metric(output, base + "_active_connections", "gauge",
                static_cast<std::uint64_t>(metrics.active_connections),
                "Current active TCP connections");
  append_metric(output, base + "_bytes_received_total", "counter",
                metrics.bytes_received,
                "Total bytes received from connections");
  append_metric(output, base + "_bytes_sent_total", "counter",
                metrics.bytes_sent,
                "Total bytes sent to connections");
  append_metric(output, base + "_pending_tasks", "gauge",
                static_cast<std::uint64_t>(metrics.pending_tasks),
                "Pending event loop tasks");
  return output;
}

}  // namespace cppkit::net
