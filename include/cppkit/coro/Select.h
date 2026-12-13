#pragma once

#include <cppkit/coro/Channel.h>

#include <atomic>
#include <coroutine>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <type_traits>
#include <utility>
#include <vector>

namespace cppkit::coro {

// Waits until one of the channels has a value. The first ready channel in the
// provided order wins; values in other channels remain queued. A closed and
// empty channel makes the select throw its close reason if no value is ready.
template <typename T>
class ChannelSelect {
 public:
  struct Result {
    std::size_t index = 0;
    T value;
  };

  explicit ChannelSelect(std::vector<Channel<T>*> channels)
      : channels_(std::move(channels)) {
    if (channels_.empty()) {
      throw std::invalid_argument("ChannelSelect requires at least one channel");
    }
    for (const Channel<T>* channel : channels_) {
      if (channel == nullptr) {
        throw std::invalid_argument("ChannelSelect received a null channel");
      }
    }
  }

  Task<Result> wait(std::stop_token token = current_cancellation_token()) {
    while (true) {
      auto result = co_await Awaiter(channels_, token);
      if (result) {
        co_return std::move(*result);
      }
    }
  }

 private:
  struct SharedState {
    SharedState(std::vector<Channel<T>*> selected,
                std::shared_ptr<detail::Waiter> suspended)
        : channels(std::move(selected)), waiter(std::move(suspended)) {}

    std::vector<Channel<T>*> channels;
    std::shared_ptr<detail::Waiter> waiter;
    std::atomic<bool> cancelled{false};

    void cancel() {
      if (cancelled.exchange(true, std::memory_order_acq_rel)) {
        return;
      }
      for (Channel<T>* channel : channels) {
        ChannelSelect::remove_waiter(channel, waiter);
      }
      waiter->mark_cancelled();
      (void)waiter->request_resume();
    }

    void cleanup() {
      for (Channel<T>* channel : channels) {
        ChannelSelect::remove_waiter(channel, waiter);
      }
    }
  };

  static Runtime& runtime_of(Channel<T>* channel) { return channel->runtime_; }

  static void remove_waiter(Channel<T>* channel,
                            const std::shared_ptr<detail::Waiter>& waiter) {
    channel->remove_receive_waiter(waiter);
  }

  static bool try_register(Channel<T>* channel,
                           const std::shared_ptr<detail::Waiter>& waiter,
                           std::exception_ptr& error) {
    std::lock_guard<std::mutex> lock(channel->mutex_);
    if (!channel->queue_.empty()) {
      return true;
    }
    if (channel->closed_) {
      if (!error) {
        error = channel->close_error_;
      }
      return false;
    }
    channel->receive_waiters_.push_back(waiter);
    return false;
  }

  static bool try_take(Channel<T>* channel, std::optional<T>& value,
                       std::shared_ptr<detail::Waiter>& sender,
                       std::exception_ptr& error) {
    std::lock_guard<std::mutex> lock(channel->mutex_);
    if (!channel->queue_.empty()) {
      value.emplace(std::move(channel->queue_.front()));
      channel->queue_.pop_front();
      if (!channel->send_waiters_.empty()) {
        sender = std::move(channel->send_waiters_.front());
        channel->send_waiters_.pop_front();
      }
      return true;
    }
    if (channel->closed_ && !error) {
      error = channel->close_error_;
    }
    return false;
  }

  class Awaiter {
   public:
    Awaiter(std::vector<Channel<T>*> channels, std::stop_token token)
        : channels_(std::move(channels)), token_(std::move(token)) {}

    Awaiter(const Awaiter&) = delete;
    Awaiter& operator=(const Awaiter&) = delete;
    Awaiter(Awaiter&&) = delete;
    Awaiter& operator=(Awaiter&&) = delete;

    ~Awaiter() {
      stop_callback_.reset();
      if (state_) {
        state_->cleanup();
        state_->waiter->abandon();
      }
    }

    bool await_ready() const noexcept { return token_.stop_requested(); }

    bool await_suspend(std::coroutine_handle<> handle) {
      if (token_.stop_requested()) {
        return false;
      }

      Runtime& runtime = runtime_of(channels_.front());
      stop_tokens_.emplace(token_, runtime.stop_token());
      auto waiter = std::make_shared<detail::Waiter>(runtime, stop_tokens_->token());
      state_ = std::make_shared<SharedState>(channels_, waiter);

      bool ready = false;
      std::exception_ptr error;
      for (Channel<T>* channel : channels_) {
        if (try_register(channel, waiter, error)) {
          ready = true;
          break;
        }
      }

      if (ready || error) {
        state_->cleanup();
        closed_error_ = error;
        return false;
      }

      waiter->set_handle(handle);
      stop_callback_.emplace(stop_tokens_->token(),
                             [state = state_] { state->cancel(); });
      waiter->arm();
      return true;
    }

    std::optional<Result> await_resume() {
      if (token_.stop_requested() ||
          (state_ && state_->cancelled.load(std::memory_order_acquire))) {
        if (state_) {
          state_->cleanup();
        }
        throw TaskCancelled();
      }
      if (closed_error_) {
        if (state_) {
          state_->cleanup();
        }
        std::rethrow_exception(closed_error_);
      }

      std::optional<T> value;
      std::size_t index = 0;
      std::exception_ptr closed_error;
      for (std::size_t i = 0; i < channels_.size(); ++i) {
        std::shared_ptr<detail::Waiter> sender;
        if (try_take(channels_[i], value, sender, closed_error)) {
          index = i;
        }
        if (sender) {
          (void)sender->request_resume();
        }
        if (value) {
          break;
        }
      }

      if (state_) {
        state_->cleanup();
        state_->waiter->abandon();
      }

      if (value) {
        return Result{index, std::move(*value)};
      }
      if (closed_error) {
        std::rethrow_exception(closed_error);
      }
      return std::nullopt;
    }

   private:
    std::vector<Channel<T>*> channels_;
    std::stop_token token_;
    std::optional<detail::CombinedStopToken> stop_tokens_;
    std::shared_ptr<SharedState> state_;
    std::optional<std::stop_callback<std::function<void()>>> stop_callback_;
    std::exception_ptr closed_error_;
  };

  std::vector<Channel<T>*> channels_;
};

template <typename T, typename... Rest>
Task<typename ChannelSelect<T>::Result> select(Channel<T>& first, Rest&... rest) {
  static_assert((std::is_same_v<Rest, Channel<T>> && ...),
                "all channels passed to select() must have the same value type");
  std::vector<Channel<T>*> channels;
  channels.reserve(1 + sizeof...(rest));
  channels.push_back(&first);
  (channels.push_back(&rest), ...);
  ChannelSelect<T> selector(std::move(channels));
  co_return co_await selector.wait();
}

}  // namespace cppkit::coro
