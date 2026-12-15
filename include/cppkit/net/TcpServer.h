#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/Callbacks.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/TcpConnection.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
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
    // 0 disables the corresponding timeout.
    std::chrono::milliseconds read_timeout{0};
    std::chrono::milliseconds idle_timeout{0};
    std::chrono::milliseconds write_timeout{0};
    // 0 means unlimited. The default caps a slow client at 64 MiB of queued
    // output so one connection cannot exhaust server memory.
    std::size_t max_output_buffer_size = 64 * 1024 * 1024;
    // 0 keeps the system default. A small value makes write backpressure
    // engage sooner (useful for tuning and tests).
    int send_buffer_size = 0;
    // 0 means unlimited. Excess accepted sockets are closed immediately.
    std::size_t max_connections = 0;
    // Optional per-connection transport filter factory (for example TLS).
    ConnectionFilterFactory connection_filter_factory;
  };

  struct Metrics {
    std::uint64_t accepted_connections = 0;
    std::uint64_t closed_connections = 0;
    std::size_t active_connections = 0;
    std::uint64_t bytes_received = 0;
    std::uint64_t bytes_sent = 0;
    std::size_t pending_tasks = 0;
    std::uint64_t rejected_connections = 0;
  };

  TcpServer(EventLoop* loop, const InetAddress& listen_address, std::string name = "TcpServer",
            Option option = k_no_reuse_port);
  TcpServer(EventLoop* loop, const InetAddress& listen_address, std::string name,
            Options options);
  ~TcpServer();

  // Must be called before start().
  void set_thread_num(int num_threads);

  // Starts accepting connections. Reports already-started, stopped, or
  // stopping states as errors.
  Status start();

  // Stops accepting connections, closes all live connections on their own I/O
  // loops, stops the I/O thread pool, and blocks until shutdown is complete.
  // Must not be called from an I/O worker thread. The base loop must be running
  // unless stop() is called on its own thread.
  void stop();

  // Stops accepting, waits up to timeout for active connections to close, then
  // closes remaining connections and joins the I/O pool. timeout <= 0 waits
  // indefinitely. Must not be called from an I/O worker thread.
  void stop_graceful(std::chrono::milliseconds timeout = std::chrono::milliseconds{0});

  bool running() const noexcept { return started_.load() && !stopped_.load(); }

  void set_connection_callback(ConnectionCallback callback) {
    connection_callback_ = std::move(callback);
  }
  void set_message_callback(MessageCallback callback) { message_callback_ = std::move(callback); }
  void set_write_complete_callback(WriteCompleteCallback callback) {
    write_complete_callback_ = std::move(callback);
  }
  void set_high_water_mark_callback(HighWaterMarkCallback callback, size_t high_water_mark) {
    high_water_mark_callback_ = std::move(callback);
    high_water_mark_ = high_water_mark;
  }
  void set_low_water_mark_callback(LowWaterMarkCallback callback, size_t low_water_mark) {
    low_water_mark_callback_ = std::move(callback);
    low_water_mark_ = low_water_mark;
  }
  void set_thread_init_callback(ThreadInitCallback callback) {
    thread_init_callback_ = std::move(callback);
  }
  void set_error_handler(ErrorCallback callback) { error_handler_ = std::move(callback); }

  const std::string& name() const noexcept { return name_; }
  EventLoop* get_loop() const noexcept { return loop_; }
  InetAddress listen_address() const;

  // Number of live connections. Can be read from any thread.
  size_t connection_count() const noexcept { return connection_count_.load(); }

  // Cumulative counters plus a point-in-time snapshot of queued loop tasks.
  Metrics metrics() const;

 private:
  void new_connection(socket_t sockfd, const InetAddress& peer_address);
  void remove_connection(const TcpConnectionPtr& connection);
  void remove_connection_in_loop(const TcpConnectionPtr& connection);

  EventLoop* loop_;
  const std::string name_;
  Options options_;
  std::unique_ptr<Acceptor> acceptor_;
  std::shared_ptr<EventLoopThreadPool> thread_pool_;
  ConnectionCallback connection_callback_;
  MessageCallback message_callback_;
  WriteCompleteCallback write_complete_callback_;
  HighWaterMarkCallback high_water_mark_callback_;
  LowWaterMarkCallback low_water_mark_callback_;
  size_t high_water_mark_ = 64 * 1024 * 1024;
  size_t low_water_mark_ = 0;
  ThreadInitCallback thread_init_callback_;
  ErrorCallback error_handler_;
  std::atomic<bool> started_{false};
  std::atomic<bool> stopping_{false};
  std::atomic<bool> stopped_{false};
  std::atomic<size_t> connection_count_{0};
  std::atomic<std::uint64_t> accepted_connections_{0};
  std::atomic<std::uint64_t> closed_connections_{0};
  std::atomic<std::uint64_t> bytes_received_{0};
  std::atomic<std::uint64_t> bytes_sent_{0};
  std::atomic<std::uint64_t> rejected_connections_{0};
  std::mutex stop_mutex_;
  std::condition_variable stop_cv_;
  int next_connection_id_ = 1;
  std::unordered_map<std::string, TcpConnectionPtr> connections_;
};

}  // namespace cppkit::net