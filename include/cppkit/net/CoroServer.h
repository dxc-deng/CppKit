#pragma once

#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpServer.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace cppkit::net {

using coro::Task;

// TcpServer with one coroutine per connection. The handler runs on the
// connection's I/O EventLoop and should return when the connection closes.
class CoroServer {
 public:
  CoroServer(const CoroServer&) = delete;
  CoroServer& operator=(const CoroServer&) = delete;
  CoroServer(CoroServer&&) = delete;
  CoroServer& operator=(CoroServer&&) = delete;

 public:
  using Handler = std::function<Task<void>(CoroConnection::Ptr)>;

  CoroServer(net::EventLoop* loop, const net::InetAddress& listen_address,
             std::string name = "CoroServer");
  ~CoroServer() = default;

  void set_thread_num(int num_threads);
  void set_handler(Handler handler);

  void start();

  // Stops the underlying TCP server and closes live connections.
  void stop() { server_.stop(); }

  net::InetAddress listen_address() const;
  size_t connection_count() const;

  net::TcpServer& tcp_server() noexcept { return server_; }

 private:
  void on_connection(const net::TcpConnectionPtr& connection);

  net::TcpServer server_;
  Handler handler_;
  mutable std::mutex mutex_;
  std::unordered_map<std::string, CoroConnection::Ptr> connections_;
};

}  // namespace cppkit::net