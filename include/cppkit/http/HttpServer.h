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
#include <utility>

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
  };

  using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
  using StreamHandler =
      std::function<void(const HttpRequest&, const HttpResponseStream::Ptr&)>;

  HttpServer(net::EventLoop* loop, const net::InetAddress& listen_address,
             std::string name = "HttpServer");
  HttpServer(net::EventLoop* loop, const net::InetAddress& listen_address, std::string name,
             Options options);
  ~HttpServer();

  HttpServer(const HttpServer&) = delete;
  HttpServer& operator=(const HttpServer&) = delete;

  void add_route(std::string path, Handler handler);
  void add_route(Method method, std::string path, Handler handler);
  void add_stream_route(std::string path, StreamHandler handler);

  // Fallback for unmatched requests. Without one, unmatched requests get 404.
  void set_handler(Handler handler) { fallback_ = std::move(handler); }
  void set_error_handler(ErrorCallback callback) { error_handler_ = std::move(callback); }

  bool start();
  Status try_start();
  void stop();
  bool running() const { return server_.running(); }

  net::InetAddress listen_address() const { return server_.listen_address(); }
  net::TcpServer& tcp_server() noexcept { return server_; }
  const net::TcpServer& tcp_server() const noexcept { return server_; }

 private:
  struct ConnectionState;

  void on_connection(const net::TcpConnectionPtr& connection);
  void on_message(const net::TcpConnectionPtr& connection, net::Buffer* buffer,
                  net::ReceiveTime receive_time);
  void dispatch(const HttpRequest& request, HttpResponse& response) const;
  void send_error(const net::TcpConnectionPtr& connection, int status,
                  const std::string& message);

  net::TcpServer server_;
  Options options_;
  Handler fallback_;
  std::map<std::string, Handler> any_routes_;
  std::map<std::pair<int, std::string>, Handler> method_routes_;
  std::map<std::string, StreamHandler> stream_routes_;
  ErrorCallback error_handler_;
};

}  // namespace cppkit::http
