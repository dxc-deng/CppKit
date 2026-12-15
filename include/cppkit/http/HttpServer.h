#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/HttpResponseStream.h>
#include <cppkit/http/HttpTypes.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpServer.h>

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppkit::http {

// HTTP/1.1 server built on cppkit::net::TcpServer. Handlers are synchronous and
// run on the connection's I/O thread.
class HttpServer {
 public:
  struct Options {
    int thread_num = 0;
    std::string name = "HttpServer";
    std::size_t max_header_bytes = 64 * 1024;
    std::size_t max_body_bytes = 64 * 1024 * 1024;
    bool keep_alive = true;
    std::chrono::milliseconds idle_timeout{60000};
    std::size_t max_connections = 0;
    // Optional transport filter factory (TLS) from the CppKit::tls component.
    // The filter runs the handshake before HTTP bytes are parsed.
    net::ConnectionFilterFactory connection_filter_factory;
  };

  using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
  using StreamHandler =
      std::function<void(const HttpRequest&, const HttpResponseStream::Ptr&)>;
  using Middleware = std::function<void(const HttpRequest&, HttpResponse&,
                                        const std::function<void()>& next)>;

  HttpServer(net::EventLoop* loop, const net::InetAddress& listen_address,
             std::string name = "HttpServer");
  HttpServer(net::EventLoop* loop, const net::InetAddress& listen_address, std::string name,
             Options options);
  ~HttpServer();

  HttpServer(const HttpServer&) = delete;
  HttpServer& operator=(const HttpServer&) = delete;

  // Patterns may contain {name} segments, e.g. /users/{id}.
  void add_route(std::string path, Handler handler);
  void add_route(Method method, std::string path, Handler handler);
  void add_stream_route(std::string path, StreamHandler handler);
  void use(Middleware middleware) { middlewares_.push_back(std::move(middleware)); }

  // Fallback for unmatched requests. Without one, unmatched requests get 404.
  void set_handler(Handler handler) { fallback_ = std::move(handler); }
  void set_error_handler(ErrorCallback callback) { error_handler_ = std::move(callback); }

  Status start();
  void stop();
  void stop_graceful(std::chrono::milliseconds timeout = std::chrono::milliseconds{0});
  bool running() const { return server_.running(); }

  net::InetAddress listen_address() const { return server_.listen_address(); }
  net::TcpServer& tcp_server() noexcept { return server_; }
  const net::TcpServer& tcp_server() const noexcept { return server_; }

 private:
  struct ConnectionState;

  struct PatternRoute {
    Method method = Method::k_get;
    bool any_method = false;
    std::vector<std::string> segments;
    Handler handler;
  };

  void on_connection(const net::TcpConnectionPtr& connection);
  void on_message(const net::TcpConnectionPtr& connection, net::Buffer* buffer,
                  net::ReceiveTime receive_time);
  void dispatch(HttpRequest& request, HttpResponse& response) const;
  void dispatch_route(HttpRequest& request, HttpResponse& response) const;
  void run_middleware(std::size_t index, const HttpRequest& request,
                      HttpResponse& response,
                      const std::function<void()>& terminal) const;
  void send_error(const net::TcpConnectionPtr& connection, int status,
                  const std::string& message);

  static std::vector<std::string> split_path(std::string_view path);
  static bool match_pattern(
      const PatternRoute& route, std::string_view path,
      std::map<std::string, std::string, std::less<>>& params);

  net::TcpServer server_;
  Options options_;
  Handler fallback_;
  std::map<std::string, Handler> any_routes_;
  std::map<std::pair<int, std::string>, Handler> method_routes_;
  std::map<std::string, StreamHandler> stream_routes_;
  std::vector<PatternRoute> pattern_routes_;
  std::vector<Middleware> middlewares_;
  ErrorCallback error_handler_;
};

}  // namespace cppkit::http
