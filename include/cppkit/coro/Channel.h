#pragma once

#include <cppkit/Error.h>
#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Task.h>

#include <algorithm>
#include <coroutine>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <type_traits>
#include <utility>
#include <vector>

namespace cppkit::coro {

template <typename T>
class Channel;

template <typename T>
class ChannelSelect;

class ChannelClosed : public std::runtime_error {
 public:
  ChannelClosed()
      : std::runtime_error("channel is closed"),
        error_(make_error_code(errc::k_closed), "channel is closed") {}
  explicit ChannelClosed(const char* message)
      : std::runtime_error(message), error_(make_error_code(errc::k_closed), message) {}
  explicit ChannelClosed(Error error)
      : std::runtime_error(error.message()), error_(std::move(error)) {}

  const Error& error() const noexcept { return error_; }

 private:
  Error error_;
};

// Bounded (capacity > 0) or unbounded (capacity == 0) asynchronous channel.
// Values are transferred by move. close() wakes all waiters. send()/receive()
// accept an optional stop_token (defaults to the current Task token).
template <typename T>
class Channel {
  template <typename U>
  friend class ChannelSelect;

 public:
  static_assert(std::is_move_constructible_v<T>, "Channel<T> requires movable T");

 public:
  explicit Channel(Runtime& runtime, std::size_t capacity = 0)
      : runtime_(runtime), capacity_(capacity) {}

  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;

  Task<void> send(T value, std::stop_token token = current_cancellation_token()) {
    while (true) {
      if (token.stop_requested()) {
        throw TaskCancelled();
      }

      std::shared_ptr<detail::Waiter> receiver;
      bool queued = false;

      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) {
          std::rethrow_exception(close_error_);
        }
        if (capacity_ == 0 || queue_.size() < capacity_) {
          queue_.push_back(std::move(value));
          queued = true;
          if (!receive_waiters_.empty()) {
            receiver = std::move(receive_waiters_.front());
            receive_waiters_.pop_front();
          }
        }
      }

      if (receiver) {
        (void)receiver->request_resume();
      }
      if (queued) {
        co_return;
      }
      co_await SendAwaiter(this, token);
    }
  }

  Task<T> receive(std::stop_token token = current_cancellation_token()) {
    while (true) {
      if (token.stop_requested()) {
        throw TaskCancelled();
      }

      std::optional<T> value;
      std::shared_ptr<detail::Waiter> sender;

      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!queue_.empty()) {
          value.emplace(std::move(queue_.front()));
          queue_.pop_front();
          if (!send_waiters_.empty()) {
            sender = std::move(send_waiters_.front());
            send_waiters_.pop_front();
          }
        } else if (closed_) {
          std::rethrow_exception(close_error_);
        }
      }

      if (sender) {
        (void)sender->request_resume();
      }
      if (value) {
        co_return std::move(*value);
      }
      co_await ReceiveAwaiter(this, token);
    }
  }

  void close() {
    close(std::make_exception_ptr(ChannelClosed("channel is closed")));
  }

  // Closes the channel with a custom reason. Pending and future send/receive
  // operations rethrow this exception when no queued value remains.
  void close(std::exception_ptr reason) {
    if (!reason) {
      reason = std::make_exception_ptr(ChannelClosed("channel is closed"));
    }

    std::vector<std::shared_ptr<detail::Waiter>> waiters;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_) {
        return;
      }
      closed_ = true;
      close_error_ = std::move(reason);

      waiters.reserve(send_waiters_.size() + receive_waiters_.size());
      while (!send_waiters_.empty()) {
        waiters.push_back(std::move(send_waiters_.front()));
        send_waiters_.pop_front();
      }
      while (!receive_waiters_.empty()) {
        waiters.push_back(std::move(receive_waiters_.front()));
        receive_waiters_.pop_front();
      }
    }

    for (const auto& waiter : waiters) {
      (void)waiter->request_resume();
    }
  }

  void close(Error reason) {
    close(std::make_exception_ptr(ChannelClosed(std::move(reason))));
  }

  bool is_closed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return closed_;
  }

  std::size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
  }

  std::size_t capacity() const noexcept { return capacity_; }

  bool empty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.empty();
  }

  // Non-blocking send. Returns false when a bounded channel is full. Throws
  // ChannelClosed when the channel is closed.
  bool try_send(T value) {
    std::shared_ptr<detail::Waiter> receiver;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_) {
        std::rethrow_exception(close_error_);
      }
      if (capacity_ != 0 && queue_.size() >= capacity_) {
        return false;
      }
      queue_.push_back(std::move(value));
      if (!receive_waiters_.empty()) {
        receiver = std::move(receive_waiters_.front());
        receive_waiters_.pop_front();
      }
    }

    if (receiver) {
      (void)receiver->request_resume();
    }
    return true;
  }

  Status try_send_result(T value) {
    try {
      if (!try_send(std::move(value))) {
        return cppkit::fail(cppkit::errc::k_overflow, "channel capacity reached");
      }
      return cppkit::ok();
    } catch (const ChannelClosed& error) {
      return std::unexpected(error.error());
    } catch (const std::exception& error) {
      return cppkit::fail(cppkit::errc::k_unknown, error.what());
    }
  }

  // Non-blocking receive. Returns nullopt when no value is queued. Throws
  // ChannelClosed when the channel is closed and empty.
  std::optional<T> try_receive() {
    std::optional<T> value;
    std::shared_ptr<detail::Waiter> sender;

    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!queue_.empty()) {
        value.emplace(std::move(queue_.front()));
        queue_.pop_front();
        if (!send_waiters_.empty()) {
          sender = std::move(send_waiters_.front());
          send_waiters_.pop_front();
        }
      } else if (closed_) {
        std::rethrow_exception(close_error_);
      }
    }

    if (sender) {
      (void)sender->request_resume();
    }
    return value;
  }

  Result<std::optional<T>> try_receive_result() {
    try {
      return try_receive();
    } catch (const ChannelClosed& error) {
      return std::unexpected(error.error());
    } catch (const std::exception& error) {
      return cppkit::fail(cppkit::errc::k_unknown, error.what());
    }
  }

 private:
  void cancel_send_waiter(const std::shared_ptr<detail::Waiter>& waiter) {
    bool removed = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = std::find(send_waiters_.begin(), send_waiters_.end(), waiter);
      if (it != send_waiters_.end()) {
        send_waiters_.erase(it);
        removed = true;
      }
    }
    if (removed) {
      waiter->mark_cancelled();
      (void)waiter->request_resume();
    }
  }

  void cancel_receive_waiter(const std::shared_ptr<detail::Waiter>& waiter) {
    bool removed = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = std::find(receive_waiters_.begin(), receive_waiters_.end(), waiter);
      if (it != receive_waiters_.end()) {
        receive_waiters_.erase(it);
        removed = true;
      }
    }
    if (removed) {
      waiter->mark_cancelled();
      (void)waiter->request_resume();
    }
  }

  void remove_send_waiter(const std::shared_ptr<detail::Waiter>& waiter) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find(send_waiters_.begin(), send_waiters_.end(), waiter);
    if (it != send_waiters_.end()) {
      send_waiters_.erase(it);
    }
  }

  void remove_receive_waiter(const std::shared_ptr<detail::Waiter>& waiter) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find(receive_waiters_.begin(), receive_waiters_.end(), waiter);
    if (it != receive_waiters_.end()) {
      receive_waiters_.erase(it);
    }
  }

  struct SendAwaiter {
    SendAwaiter(Channel* owner, std::stop_token token_value)
        : self(owner),
          token(std::move(token_value)),
          waiter(std::make_shared<detail::Waiter>(self->runtime_, token)),
          stop_tokens(token, self->runtime_.stop_token()) {}

    Channel* self;
    std::stop_token token;
    std::shared_ptr<detail::Waiter> waiter;
    detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;

    ~SendAwaiter() {
      cancel_callback.reset();
      self->remove_send_waiter(waiter);
      waiter->abandon();
    }

    bool await_ready() {
      if (stop_tokens.token().stop_requested()) {
        waiter->mark_cancelled();
        return true;
      }
      std::lock_guard<std::mutex> lock(self->mutex_);
      return self->closed_ || self->capacity_ == 0 || self->queue_.size() < self->capacity_;
    }

    bool await_suspend(std::coroutine_handle<> handle) {
      waiter->set_handle(handle);
      {
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (self->closed_ || self->capacity_ == 0 || self->queue_.size() < self->capacity_) {
          return false;
        }
        self->send_waiters_.push_back(waiter);
      }

      try {
        cancel_callback.emplace(stop_tokens.token(),
                                [this] { self->cancel_send_waiter(waiter); });
      } catch (...) {
        self->remove_send_waiter(waiter);
        throw;
      }

      waiter->arm();
      return true;
    }

    void await_resume() {
      cancel_callback.reset();
      if (waiter->cancelled()) {
        throw TaskCancelled();
      }
    }
  };

  struct ReceiveAwaiter {
    ReceiveAwaiter(Channel* owner, std::stop_token token_value)
        : self(owner),
          token(std::move(token_value)),
          waiter(std::make_shared<detail::Waiter>(self->runtime_, token)),
          stop_tokens(token, self->runtime_.stop_token()) {}

    Channel* self;
    std::stop_token token;
    std::shared_ptr<detail::Waiter> waiter;
    detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;

    ~ReceiveAwaiter() {
      cancel_callback.reset();
      self->remove_receive_waiter(waiter);
      waiter->abandon();
    }

    bool await_ready() {
      if (stop_tokens.token().stop_requested()) {
        waiter->mark_cancelled();
        return true;
      }
      std::lock_guard<std::mutex> lock(self->mutex_);
      return self->closed_ || !self->queue_.empty();
    }

    bool await_suspend(std::coroutine_handle<> handle) {
      waiter->set_handle(handle);
      {
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (self->closed_ || !self->queue_.empty()) {
          return false;
        }
        self->receive_waiters_.push_back(waiter);
      }

      try {
        cancel_callback.emplace(stop_tokens.token(),
                                [this] { self->cancel_receive_waiter(waiter); });
      } catch (...) {
        self->remove_receive_waiter(waiter);
        throw;
      }

      waiter->arm();
      return true;
    }

    void await_resume() {
      cancel_callback.reset();
      if (waiter->cancelled()) {
        throw TaskCancelled();
      }
    }
  };

  Runtime& runtime_;
  mutable std::mutex mutex_;
  std::deque<T> queue_;
  std::deque<std::shared_ptr<detail::Waiter>> send_waiters_;
  std::deque<std::shared_ptr<detail::Waiter>> receive_waiters_;
  std::size_t capacity_;
  bool closed_ = false;
  std::exception_ptr close_error_;
};

}  // namespace cppkit::coro
