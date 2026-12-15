#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/HttpTypes.h>
#include <cppkit/net/ByteStream.h>
#include <cppkit/net/InetAddress.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cppkit::http {

// Creates a byte stream for http:// or https://. Supplying a factory enables
// custom transports (for example CppKit::tls). The core client falls back to
// TCP for http:// when the factory is empty.
using HttpClientTransportFactory = net::ByteStreamTransportFactory;

struct HttpClientOptions {
  std::chrono::milliseconds connect_timeout{5000};
  std::chrono::milliseconds read_timeout{30000};
  std::size_t max_header_bytes = 64 * 1024;
  std::size_t max_body_bytes = 64 * 1024 * 1024;
  std::size_t max_idle_connections_per_host = 4;
  HttpClientTransportFactory transport_factory;
};

// Synchronous HTTP/1.1 client. Idle keep-alive connections are reused per
// scheme/host/port. https:// requires a transport_factory provided by the
// optional CppKit::tls component.
class HttpClient {
 public:
  explicit HttpClient(HttpClientOptions options = {}) : options_(options) {}
  ~HttpClient();

  HttpClient(const HttpClient&) = delete;
  HttpClient& operator=(const HttpClient&) = delete;

  // HTTP 4xx/5xx are successful results carrying the response status;
  // transport, timeout, and parse failures are Error values.
  Result<HttpResponse> get(std::string_view url, HttpHeaders headers = {});
  Result<HttpResponse> post(std::string_view url, std::string body,
                            std::string content_type = "text/plain",
                            HttpHeaders headers = {});

  Result<HttpResponse> request(Method method, std::string_view url,
                               std::string body = {}, HttpHeaders headers = {});

 private:
  HttpResponse perform_request(Method method, std::string_view url,
                               std::string body, HttpHeaders headers);
  HttpResponse perform(const HttpRequest& request, std::string_view scheme,
                       std::string_view host, const std::string& key,
                       const net::InetAddress& address);

  std::unique_ptr<net::ByteStream> acquire_connection(const std::string& key);
  void release_connection(const std::string& key,
                          std::unique_ptr<net::ByteStream> stream);
  void close_idle_connections();

  HttpClientOptions options_;
  mutable std::mutex pool_mutex_;
  std::unordered_map<std::string, std::vector<std::unique_ptr<net::ByteStream>>>
      idle_connections_;
};

}  // namespace cppkit::http
