#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/HttpTypes.h>
#include <cppkit/http/WebSocketFrame.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpServer.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cppkit::http {

class WebSocketServer;

class WebSocketConnection : public std::enable_shared_from_this<WebSocketConnection> {
 public:
  using Ptr = std::shared_ptr<WebSocketConnection>;

  void send_text(std::string_view text);
  void send_binary(std::string_view data);
  void ping(std::string_view payload = {});
  void pong(std::string_view payload = {});

  // Starts the closing handshake and shuts down the TCP connection.
  void close(std::uint16_t code = 1000, std::string_view reason = {});

  bool open() const noexcept { return open_.load(std::memory_order_acquire); }
  const net::TcpConnectionPtr& tcp_connection() const noexcept { return tcp_; }
  const HttpRequest& request() const noexcept { return request_; }
  const std::string& protocol() const noexcept { return protocol_; }

 private:
  friend class WebSocketServer;

  WebSocketConnection(net::TcpConnectionPtr connection, HttpRequest request,
                      std::string protocol);

  void send_frame(WebSocketOpcode opcode, std::string_view payload);
  void close_from_peer(std::uint16_t code, std::string_view reason);

  std::atomic<bool> open_{true};
  net::TcpConnectionPtr tcp_;
  HttpRequest request_;
  std::string protocol_;
};

class WebSocketServer {
 public:
  struct Options {
    int thread_num = 0;
    std::string name = "WebSocketServer";
    // Empty accepts any request path.
    std::string path;
    std::vector<std::string> subprotocols;
    std::size_t max_header_bytes = 64 * 1024;
    std::size_t max_message_bytes = 16 * 1024 * 1024;
    // Optional transport filter factory (TLS) from the CppKit::tls component.
    // The filter runs the handshake before the HTTP upgrade is parsed.
    net::ConnectionFilterFactory connection_filter_factory;
  };

  using OpenHandler = std::function<void(const WebSocketConnection::Ptr&)>;
  using MessageHandler =
      std::function<void(const WebSocketConnection::Ptr&, const WebSocketMessage&)>;
  using CloseHandler = std::function<void(const WebSocketConnection::Ptr&, std::uint16_t,
                                          std::string_view)>;

  WebSocketServer(net::EventLoop* loop, const net::InetAddress& listen_address,
                  std::string name = "WebSocketServer");
  WebSocketServer(net::EventLoop* loop, const net::InetAddress& listen_address,
                  std::string name, Options options);
  ~WebSocketServer();

  WebSocketServer(const WebSocketServer&) = delete;
  WebSocketServer& operator=(const WebSocketServer&) = delete;

  void set_open_handler(OpenHandler handler) { open_handler_ = std::move(handler); }
  void set_message_handler(MessageHandler handler) { message_handler_ = std::move(handler); }
  void set_close_handler(CloseHandler handler) { close_handler_ = std::move(handler); }
  void set_error_handler(ErrorCallback callback) { error_handler_ = std::move(callback); }

  Status start();
  void stop();
  bool running() const { return server_.running(); }

  net::InetAddress listen_address() const { return server_.listen_address(); }
  net::TcpServer& tcp_server() noexcept { return server_; }
  const net::TcpServer& tcp_server() const noexcept { return server_; }

  std::vector<WebSocketConnection::Ptr> connections() const;

 private:
  struct ConnectionState;

  void on_connection(const net::TcpConnectionPtr& connection);
  void on_message(const net::TcpConnectionPtr& connection, net::Buffer* buffer,
                  net::ReceiveTime receive_time);
  void handle_handshake(const net::TcpConnectionPtr& connection,
                        const std::shared_ptr<ConnectionState>& state,
                        std::string_view data);
  void process_frames(const std::shared_ptr<ConnectionState>& state, std::string_view data);
  void send_handshake_error(const net::TcpConnectionPtr& connection, int status,
                            std::string_view message);
  void remove_connection(const std::string& name);
  void report_error(Error error) noexcept;

  net::TcpServer server_;
  Options options_;
  OpenHandler open_handler_;
  MessageHandler message_handler_;
  CloseHandler close_handler_;
  ErrorCallback error_handler_;

  mutable std::mutex connections_mutex_;
  std::unordered_map<std::string, WebSocketConnection::Ptr> connections_;
};

}  // namespace cppkit::http
