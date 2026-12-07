#pragma once

#include <cppkit/net/Callbacks.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/TcpConnection.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace cppkit::net {

class Acceptor;
class EventLoop;
class EventLoopThreadPool;

// A TCP server: accepts connections in the base loop and dispatches them to an
// EventLoopThreadPool. Call start() after configuring callbacks.
class TcpServer {
 public:
  TcpServer(const TcpServer&) = delete;
  TcpServer& operator=(const TcpServer&) = delete;
  TcpServer(TcpServer&&) = delete;
  TcpServer& operator=(TcpServer&&) = delete;

 public:
  enum Option {
    k_no_reuse_port,
    k_reuse_port,
  };

  struct Options {
    // 0 means connections are handled by the base loop.
    int thread_num = 0;
    bool reuse_port = false;
    int backlog = SOMAXCONN;
  };

  TcpServer(EventLoop* loop, const InetAddress& listen_address, std::string name = "TcpServer",
            Option option = k_no_reuse_port);
  TcpServer(EventLoop* loop, const InetAddress& listen_address, std::string name,
            Options options);
  ~TcpServer();

  // Must be called before start().
  void set_thread_num(int num_threads);

  // Starts accepting connections. Returns false when the server was already
  // started, stopped, or is stopping.
  bool start();

  // Stops accepting connections, closes all live connections on their own I/O
  // loops, stops the I/O thread pool, and blocks until shutdown is complete.
  // Must not be called from an I/O worker thread. The base loop must be running
  // unless stop() is called on its own thread.
  void stop();

  bool running() const noexcept { return started_.load() && !stopped_.load(); }

  void set_connection_callback(ConnectionCallback callback) {
    connection_callback_ = std::move(callback);
  }
  void set_message_callback(MessageCallback callback) { message_callback_ = std::move(callback); }
  void set_write_complete_callback(WriteCompleteCallback callback) {
    write_complete_callback_ = std::move(callback);
  }
  void set_thread_init_callback(ThreadInitCallback callback) {
    thread_init_callback_ = std::move(callback);
  }

  const std::string& name() const noexcept { return name_; }
  EventLoop* get_loop() const noexcept { return loop_; }
  InetAddress listen_address() const;

  // Number of live connections. Can be read from any thread.
  size_t connection_count() const noexcept { return connection_count_.load(); }

 private:
  void new_connection(socket_t sockfd, const InetAddress& peer_address);
  void remove_connection(const TcpConnectionPtr& connection);
  void remove_connection_in_loop(const TcpConnectionPtr& connection);

  EventLoop* loop_;
  const std::string name_;
  std::unique_ptr<Acceptor> acceptor_;
  std::shared_ptr<EventLoopThreadPool> thread_pool_;
  ConnectionCallback connection_callback_;
  MessageCallback message_callback_;
  WriteCompleteCallback write_complete_callback_;
  ThreadInitCallback thread_init_callback_;
  std::atomic<bool> started_{false};
  std::atomic<bool> stopping_{false};
  std::atomic<bool> stopped_{false};
  std::atomic<size_t> connection_count_{0};
  std::mutex stop_mutex_;
  std::condition_variable stop_cv_;
  int next_connection_id_ = 1;
  std::unordered_map<std::string, TcpConnectionPtr> connections_;
};

}  // namespace cppkit::net