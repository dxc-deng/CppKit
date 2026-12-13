#pragma once

#include <cppkit/http/HttpTypes.h>
#include <cppkit/net/InetAddress.h>

#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cppkit::http {

struct HttpClientOptions {
  std::chrono::milliseconds connect_timeout{5000};
  std::chrono::milliseconds read_timeout{30000};
  std::size_t max_header_bytes = 64 * 1024;
  std::size_t max_body_bytes = 64 * 1024 * 1024;
  std::size_t max_idle_connections_per_host = 4;
};

// Synchronous HTTP/1.1 client (http:// only). Idle keep-alive connections are
// reused per host.
class HttpClient {
 public:
  explicit HttpClient(HttpClientOptions options = {}) : options_(options) {}
  ~HttpClient();

  HttpClient(const HttpClient&) = delete;
  HttpClient& operator=(const HttpClient&) = delete;

  HttpResponse get(std::string_view url, HttpHeaders headers = {});
  HttpResponse post(std::string_view url, std::string body,
                    std::string content_type = "text/plain", HttpHeaders headers = {});

  HttpResponse request(Method method, std::string_view url, std::string body = {},
                       HttpHeaders headers = {});

 private:
  HttpResponse perform(const HttpRequest& request, const net::InetAddress& address);

  net::socket_t acquire_connection(const std::string& key);
  void release_connection(const std::string& key, net::socket_t fd);
  void close_idle_connections();

  HttpClientOptions options_;
  mutable std::mutex pool_mutex_;
  std::unordered_map<std::string, std::vector<net::socket_t>> idle_connections_;
};

}  // namespace cppkit::http
