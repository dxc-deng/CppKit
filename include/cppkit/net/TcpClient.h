#pragma once

#include <cppkit/net/Callbacks.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Socket.h>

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
  TcpClient(EventLoop* loop, const InetAddress& server_address, std::string name = "TcpClient");
  ~TcpClient();

  void connect();
  void disconnect();

  TcpConnectionPtr connection() const;

  void set_connection_callback(ConnectionCallback callback) {
    connection_callback_ = std::move(callback);
  }
  void set_message_callback(MessageCallback callback) { message_callback_ = std::move(callback); }
  void set_write_complete_callback(WriteCompleteCallback callback) {
    write_complete_callback_ = std::move(callback);
  }
  void set_error_callback(std::function<void(int)> callback) {
    error_callback_ = std::move(callback);
  }
  void set_retry_delay(std::chrono::milliseconds delay);
  void set_max_retries(int max_retries);

  EventLoop* get_loop() const noexcept { return loop_; }
  const std::string& name() const noexcept { return name_; }

 private:
  void new_connection(Socket socket, const InetAddress& local_address,
                     const InetAddress& peer_address);
  void remove_connection(const TcpConnectionPtr& connection);

  EventLoop* loop_;
  const std::string name_;
  std::shared_ptr<Connector> connector_;

  mutable std::mutex mutex_;
  TcpConnectionPtr connection_;

  ConnectionCallback connection_callback_;
  MessageCallback message_callback_;
  WriteCompleteCallback write_complete_callback_;
  std::function<void(int)> error_callback_;

  std::atomic<bool> connect_{false};
  int next_connection_id_ = 1;
};

}  // namespace cppkit::net