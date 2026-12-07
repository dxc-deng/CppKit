#pragma once

#include <cppkit/net/Buffer.h>
#include <cppkit/net/Callbacks.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Socket.h>

#include <any>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>

namespace cppkit::net {

class Channel;
class EventLoop;

// A TCP connection. Created and owned by TcpServer/TcpClient via shared_ptr.
// Lifecycle methods (connect_established/connect_destroyed) run in the connection
// loop thread; send()/shutdown()/force_close() are thread-safe.
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
 public:
  TcpConnection(const TcpConnection&) = delete;
  TcpConnection& operator=(const TcpConnection&) = delete;
  TcpConnection(TcpConnection&&) = delete;
  TcpConnection& operator=(TcpConnection&&) = delete;

 public:
  TcpConnection(EventLoop* loop, std::string name, Socket socket, const InetAddress& local_address,
                const InetAddress& peer_address);
  ~TcpConnection();

  EventLoop* get_loop() const noexcept { return loop_; }
  const std::string& name() const noexcept { return name_; }
  const InetAddress& local_address() const noexcept { return local_address_; }
  const InetAddress& peer_address() const noexcept { return peer_address_; }

  bool connected() const noexcept { return state_.load() == State::k_connected; }
  bool disconnected() const noexcept { return state_.load() == State::k_disconnected; }

  // Bytes waiting in the output buffer. Loop thread only.
  size_t output_buffer_size() const noexcept { return output_buffer_.readable_bytes(); }

  void send(std::string_view message);
  void send(const void* data, size_t len);

  // Sends all readable bytes and drains the buffer. Must be called in the
  // connection loop thread (the buffer is not synchronized).
  void send(Buffer* buffer);

  // Half close: sends FIN after all pending output has been written.
  void shutdown();

  // Closes immediately, discarding pending output.
  void force_close();

  void set_tcp_no_delay(bool on);

  void set_connection_callback(ConnectionCallback callback) {
    connection_callback_ = std::move(callback);
  }
  void set_message_callback(MessageCallback callback) { message_callback_ = std::move(callback); }
  void set_write_complete_callback(WriteCompleteCallback callback) {
    write_complete_callback_ = std::move(callback);
  }
  void set_high_water_mark_callback(HighWaterMarkCallback callback, size_t high_water_mark);
  void set_close_callback(CloseCallback callback) { close_callback_ = std::move(callback); }

  // Called by the owner (server/client) in the loop thread.
  void connect_established();
  void connect_destroyed();

  void set_context(std::any context) { context_ = std::move(context); }
  const std::any& get_context() const noexcept { return context_; }
  std::any* mutable_context() noexcept { return &context_; }

 private:
  enum class State {
    k_disconnected,
    k_connecting,
    k_connected,
    k_disconnecting,
  };

  void handle_read(ReceiveTime receive_time);
  void handle_write();
  void handle_close();
  void handle_error();

  void send_in_loop(std::string_view message);
  void shutdown_in_loop();
  void force_close_in_loop();

  EventLoop* loop_;
  const std::string name_;
  std::atomic<State> state_{State::k_connecting};
  Socket socket_;
  std::unique_ptr<Channel> channel_;
  InetAddress local_address_;
  InetAddress peer_address_;
  Buffer input_buffer_;
  Buffer output_buffer_;
  size_t high_water_mark_ = 64 * 1024 * 1024;
  ConnectionCallback connection_callback_;
  MessageCallback message_callback_;
  WriteCompleteCallback write_complete_callback_;
  HighWaterMarkCallback high_water_mark_callback_;
  CloseCallback close_callback_;
  std::any context_;
};

}  // namespace cppkit::net