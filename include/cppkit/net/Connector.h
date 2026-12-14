#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/TimerId.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>

namespace cppkit::net {

class Channel;
class EventLoop;

// Performs a non-blocking connect and retries on failure. Owned by TcpClient.
class Connector : public std::enable_shared_from_this<Connector> {
 public:
  Connector(const Connector&) = delete;
  Connector& operator=(const Connector&) = delete;
  Connector(Connector&&) = delete;
  Connector& operator=(Connector&&) = delete;

 public:
  using NewConnectionCallback =
      std::function<void(Socket socket, const InetAddress& local_address,
                         const InetAddress& peer_address)>;
  using ErrorCallback = cppkit::ErrorCallback;

  Connector(EventLoop* loop, const InetAddress& server_address);
  ~Connector();

  void set_new_connection_callback(NewConnectionCallback callback) {
    new_connection_callback_ = std::move(callback);
  }
  void set_error_callback(ErrorCallback callback) { error_callback_ = std::move(callback); }
  void set_retry_delay(std::chrono::milliseconds delay) { retry_delay_ = delay; }
  void set_max_retries(int max_retries) { max_retries_ = max_retries; }

  void start();
  void stop();

 private:
  enum class State {
    k_disconnected,
    k_connecting,
    k_connected,
  };

  void start_in_loop();
  void stop_in_loop();
  void connect();
  void handle_write();
  void handle_error();
  void retry(int error);
  void remove_and_reset_channel();

  EventLoop* loop_;
  InetAddress server_address_;
  std::atomic<bool> connect_{false};
  State state_ = State::k_disconnected;
  std::unique_ptr<Socket> socket_;
  std::shared_ptr<Channel> channel_;
  NewConnectionCallback new_connection_callback_;
  ErrorCallback error_callback_;
  std::chrono::milliseconds retry_delay_{500};
  int max_retries_ = 3;
  int retries_ = 0;
  TimerId retry_timer_;
};

}  // namespace cppkit::net