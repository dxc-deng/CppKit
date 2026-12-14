#pragma once

#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpClient.h>

#include <atomic>
#include <chrono>
#include <coroutine>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>

namespace cppkit::net {

using coro::Task;

// Coroutine client: connect with co_await, then read/write on CoroConnection.
// There is no user-facing callback API.
//
// connect() must be awaited on the client loop. Destroy the client on its loop
// thread (or after the loop has stopped) to avoid racing with connection
// callbacks. connect() accepts an optional stop_token (defaults to the current
// Task token); cancellation disconnects the in-flight connect and throws
// coro::TaskCancelled.
class CoroClient : public std::enable_shared_from_this<CoroClient> {
 public:
  using Ptr = std::shared_ptr<CoroClient>;

  static Ptr create(net::EventLoop* loop, const net::InetAddress& server_address,
                    std::string name = "CoroClient");

  ~CoroClient();

  CoroClient(const CoroClient&) = delete;
  CoroClient& operator=(const CoroClient&) = delete;

  // Resolves once connected. Throws on connect failure/cancel.
  Task<CoroConnection::Ptr> connect(std::stop_token token = coro::current_cancellation_token());

  void disconnect();

  bool connected() const;
  void set_retry_delay(std::chrono::milliseconds delay);
  void set_max_retries(int max_retries);

 private:
  CoroClient(net::EventLoop* loop, const net::InetAddress& server_address, std::string name);

  struct ConnectAwaiter {
    ConnectAwaiter(CoroClient* owner, std::stop_token token_value);
    ~ConnectAwaiter();

    bool await_ready() const noexcept;
    bool await_suspend(std::coroutine_handle<> handle);
    void await_resume();

    CoroClient* self;
    std::stop_token token;
    std::shared_ptr<coro::detail::Waiter> waiter;
    coro::detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;
  };

  static Task<CoroConnection::Ptr> connect_impl(Ptr self, std::stop_token token);

  void cancel_connect(const std::shared_ptr<coro::detail::Waiter>& waiter);
  void remove_connect_waiter(const std::shared_ptr<coro::detail::Waiter>& waiter);

  void on_connection(const net::TcpConnectionPtr& connection);
  void on_error(const Error& error);

  net::EventLoop* loop_;
  std::string name_;
  net::TcpClient client_;
  CoroConnection::Ptr connection_;
  std::atomic<bool> connected_{false};
  std::mutex waiter_mutex_;
  std::shared_ptr<coro::detail::Waiter> connect_waiter_;
  std::error_code connect_error_;
  bool connecting_ = false;
};

}  // namespace cppkit::net
