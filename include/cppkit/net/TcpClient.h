#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/Callbacks.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/TimerId.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace cppkit::net {

class Connector;
class EventLoop;

// An outgoing TCP connection. connect()/disconnect() are thread-safe; the
// user callbacks always run in the client loop thread.
class TcpClient {
 public:
  TcpClient(const TcpClient&) = delete;
  TcpClient& operator=(const TcpClient&) = delete;
  TcpClient(TcpClient&&) = delete;
  TcpClient& operator=(TcpClient&&) = delete;

 public:
  using ConnectCallback = std::function<void(Status)>;

  TcpClient(EventLoop* loop, const InetAddress& server_address, std::string name = "TcpClient");
  ~TcpClient();

  void connect();
  void connect(ConnectCallback callback);
  void disconnect();

  TcpConnectionPtr connection() const;

  void set_connection_callback(ConnectionCallback callback) {
    connection_callback_ = std::move(callback);
  }
  void set_message_callback(MessageCallback callback) { message_callback_ = std::move(callback); }
  void set_write_complete_callback(WriteCompleteCallback callback) {
    write_complete_callback_ = std::move(callback);
  }
  // Legacy raw error callback. Prefer set_error_handler(), which preserves
  // error category and context.
  void set_error_callback(std::function<void(int)> callback) {
    error_callback_ = std::move(callback);
  }
  void set_error_handler(ErrorCallback callback) {
    error_handler_ = std::move(callback);
  }
  void set_retry_delay(std::chrono::milliseconds delay);
  void set_max_retries(int max_retries);

  // Reconnects after an established connection is closed. Set this before
  // connect(). max_attempts is the total number of reconnects since the last
  // explicit connect(): < 0 means unlimited, 0 disables reconnecting.
  // An explicit disconnect() always stops reconnect attempts.
  void set_auto_reconnect(bool enabled, std::chrono::milliseconds delay = std::chrono::seconds(1),
                          int max_attempts = -1) {
    auto_reconnect_ = enabled;
    reconnect_delay_ = delay;
    max_reconnect_attempts_ = max_attempts;
    if (!enabled) {
      reconnect_timer_.cancel();
    }
  }

  EventLoop* get_loop() const noexcept { return loop_; }
  const std::string& name() const noexcept { return name_; }

 private:
  void new_connection(Socket socket, const InetAddress& local_address,
                     const InetAddress& peer_address);
  void remove_connection(const TcpConnectionPtr& connection);
  void schedule_reconnect();
  void start_connect();
  void report_connect_result(const Error* error);

  EventLoop* loop_;
  const std::string name_;
  std::shared_ptr<Connector> connector_;

  mutable std::mutex mutex_;
  TcpConnectionPtr connection_;

  ConnectionCallback connection_callback_;
  MessageCallback message_callback_;
  WriteCompleteCallback write_complete_callback_;
  std::function<void(int)> error_callback_;
  ErrorCallback error_handler_;
  ConnectCallback connect_callback_;

  std::atomic<bool> connect_{false};
  int next_connection_id_ = 1;
  bool auto_reconnect_ = false;
  std::chrono::milliseconds reconnect_delay_{1000};
  int max_reconnect_attempts_ = -1;
  int reconnect_attempts_ = 0;
  TimerId reconnect_timer_;
};

}  // namespace cppkit::net