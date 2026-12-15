#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/Callbacks.h>
#include <cppkit/net/ConnectionFilter.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/TimerId.h>

#include <any>
#include <atomic>
#include <chrono>
#include <cstdint>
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

  // Total bytes read from / written to the socket.
  std::uint64_t bytes_read() const noexcept { return bytes_read_.load(std::memory_order_relaxed); }
  std::uint64_t bytes_written() const noexcept {
    return bytes_written_.load(std::memory_order_relaxed);
  }

  // For a call from another thread, success only means the data was queued on
  // the connection loop; later I/O failures are reported through
  // set_error_callback().
  Status send(std::string_view message);
  Status send(const void* data, size_t len);

  // Sends all readable bytes and drains the buffer. Must be called in the
  // connection loop thread (the buffer is not synchronized).
  Status send(Buffer* buffer);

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
  void set_data_observer(std::function<void(std::uint64_t, std::uint64_t)> observer) {
    data_observer_ = std::move(observer);
  }
  void set_high_water_mark_callback(HighWaterMarkCallback callback, size_t high_water_mark);
  void set_low_water_mark_callback(LowWaterMarkCallback callback, size_t low_water_mark);
  void set_close_callback(CloseCallback callback) { close_callback_ = std::move(callback); }
  void set_error_callback(ErrorCallback callback) { error_callback_ = std::move(callback); }

  // 0 disables the corresponding timeout. Must be called in the connection
  // loop thread (typically before connect_established()).
  void set_timeouts(std::chrono::milliseconds read_timeout,
                    std::chrono::milliseconds idle_timeout,
                    std::chrono::milliseconds write_timeout);

  // Installs a transport byte filter (for example TLS). Must be called in the
  // connection loop thread before connect_established(). When set, socket reads
  // and writes are piped through the filter; message callbacks only observe
  // decoded plaintext.
  void set_connection_filter(std::unique_ptr<ConnectionFilter> filter) {
    filter_ = std::move(filter);
  }

  // 0 means unlimited. When appending would exceed the limit, the connection
  // is closed instead of growing the output buffer without bound.
  void set_max_output_buffer_size(size_t max_size) { max_output_buffer_size_ = max_size; }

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

  Status send_in_loop(std::string_view message);
  Status send_raw_in_loop(std::string_view message);
  void report_error(Error error) noexcept;
  void shutdown_in_loop();
  void force_close_in_loop();

  void refresh_idle_timer();
  void arm_read_timer();
  void arm_write_timer();
  void cancel_timers();
  void maybe_trigger_low_water_mark(size_t previous_size);

  void handle_idle_timeout();
  void handle_read_timeout();
  void handle_write_timeout();

  void notify_data(std::uint64_t read_bytes, std::uint64_t written_bytes) noexcept;

  EventLoop* loop_;
  const std::string name_;
  std::atomic<State> state_{State::k_connecting};
  Socket socket_;
  std::unique_ptr<Channel> channel_;
  InetAddress local_address_;
  InetAddress peer_address_;
  Buffer input_buffer_;
  Buffer raw_buffer_;
  Buffer output_buffer_;
  std::unique_ptr<ConnectionFilter> filter_;
  size_t high_water_mark_ = 64 * 1024 * 1024;
  size_t low_water_mark_ = 0;
  size_t max_output_buffer_size_ = 64 * 1024 * 1024;
  std::chrono::milliseconds read_timeout_{0};
  std::chrono::milliseconds idle_timeout_{0};
  std::chrono::milliseconds write_timeout_{0};
  TimerId idle_timer_;
  TimerId read_timer_;
  TimerId write_timer_;
  std::atomic<std::uint64_t> bytes_read_{0};
  std::atomic<std::uint64_t> bytes_written_{0};
  ConnectionCallback connection_callback_;
  MessageCallback message_callback_;
  WriteCompleteCallback write_complete_callback_;
  HighWaterMarkCallback high_water_mark_callback_;
  LowWaterMarkCallback low_water_mark_callback_;
  std::function<void(std::uint64_t, std::uint64_t)> data_observer_;
  CloseCallback close_callback_;
  ErrorCallback error_callback_;
  std::any context_;
};

}  // namespace cppkit::net