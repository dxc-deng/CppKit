#pragma once

#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/Callbacks.h>
#include <cppkit/net/InetAddress.h>

#include <coroutine>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace cppkit::net {

using coro::Task;

// Coroutine-friendly wrapper around a TcpConnection. It owns a read buffer and
// resumes awaiting coroutines from the connection's EventLoop thread.
//
// A connection supports one pending read and one pending write at a time. All
// methods except read()/write() are expected to be called on the connection
// loop thread. read()/write() accept an optional stop_token (defaults to the
// current Task token); cancellation removes the pending waiter and throws
// coro::TaskCancelled.
class CoroConnection : public std::enable_shared_from_this<CoroConnection> {
 public:
  using Ptr = std::shared_ptr<CoroConnection>;

  static Ptr create(net::TcpConnectionPtr connection);

  CoroConnection(const CoroConnection&) = delete;
  CoroConnection& operator=(const CoroConnection&) = delete;
  ~CoroConnection() = default;

  // Reads whatever is available. Returns 0 on EOF/closed connection. The
  // output buffer must outlive the await expression.
  Task<size_t> read(net::Buffer& buffer,
                    std::stop_token token = coro::current_cancellation_token());

  // Sends data and suspends until the connection's output buffer is drained.
  // Must be awaited on the connection's loop; single writer only.
  Task<void> write(std::string_view data,
                   std::stop_token token = coro::current_cancellation_token());

  // Fire-and-forget send.
  void send(std::string_view data);

  void shutdown();
  void force_close();

  bool connected() const;
  bool closed() const noexcept { return closed_; }

  const std::string& name() const;
  const net::InetAddress& peer_address() const;
  const net::InetAddress& local_address() const;
  const net::TcpConnectionPtr& tcp_connection() const noexcept { return connection_; }

  // Internal hooks used by CoroServer.
  void on_message(net::Buffer* buffer);
  void on_write_complete();
  void on_close();

 private:
  explicit CoroConnection(net::TcpConnectionPtr connection);

  struct ReadAwaiter {
    ReadAwaiter(CoroConnection* owner, std::stop_token token_value);
    ~ReadAwaiter();

    bool await_ready() const noexcept;
    bool await_suspend(std::coroutine_handle<> handle);
    void await_resume();

    CoroConnection* self;
    std::stop_token token;
    std::shared_ptr<coro::detail::Waiter> waiter;
    coro::detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;
  };

  struct WriteAwaiter {
    WriteAwaiter(CoroConnection* owner, std::stop_token token_value);
    ~WriteAwaiter();

    bool await_ready() const noexcept;
    bool await_suspend(std::coroutine_handle<> handle);
    void await_resume();

    CoroConnection* self;
    std::stop_token token;
    std::shared_ptr<coro::detail::Waiter> waiter;
    coro::detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;
  };

  static Task<size_t> read_impl(Ptr self, net::Buffer& buffer, std::stop_token token);
  static Task<void> write_impl(Ptr self, std::string data, std::stop_token token);

  void cancel_read(const std::shared_ptr<coro::detail::Waiter>& waiter);
  void cancel_write(const std::shared_ptr<coro::detail::Waiter>& waiter);
  void remove_read_waiter(const std::shared_ptr<coro::detail::Waiter>& waiter);
  void remove_write_waiter(const std::shared_ptr<coro::detail::Waiter>& waiter);

  net::TcpConnectionPtr connection_;
  net::Buffer read_buffer_;
  std::mutex waiter_mutex_;
  std::shared_ptr<coro::detail::Waiter> read_waiter_;
  std::shared_ptr<coro::detail::Waiter> write_waiter_;
  std::stop_token loop_stop_token_;
  bool closed_ = false;
};

}  // namespace cppkit::net
