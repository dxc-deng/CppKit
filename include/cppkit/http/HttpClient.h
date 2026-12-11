#pragma once

#include <cppkit/http/HttpTypes.h>
#include <cppkit/net/InetAddress.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>

namespace cppkit::http {

struct HttpClientOptions {
  std::chrono::milliseconds connect_timeout{5000};
  std::chrono::milliseconds read_timeout{30000};
  std::size_t max_header_bytes = 64 * 1024;
  std::size_t max_body_bytes = 64 * 1024 * 1024;
};

// Synchronous HTTP/1.1 client (http:// only). Each request uses one connection
// and sends Connection: close.
class HttpClient {
 public:
  explicit HttpClient(HttpClientOptions options = {}) : options_(options) {}

  HttpResponse get(std::string_view url, HttpHeaders headers = {});
  HttpResponse post(std::string_view url, std::string body,
                    std::string content_type = "text/plain", HttpHeaders headers = {});

  HttpResponse request(Method method, std::string_view url, std::string body = {},
                       HttpHeaders headers = {});

 private:
  HttpResponse perform(const HttpRequest& request, const net::InetAddress& address);

  HttpClientOptions options_;
};

}  // namespace cppkit::http
