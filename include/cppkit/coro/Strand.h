#pragma once

#include <cppkit/coro/Runtime.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <stop_token>
#include <utility>

namespace cppkit::coro {

// Serial executor over a Runtime. Posted callables run one at a time in FIFO
// order, even when the underlying runtime has multiple worker threads.
//
// A task running on a Strand may post more work to the same Strand; the new
// work is appended to the queue and drained after the current callable returns.
// The underlying Runtime must outlive the Strand and its pending work.
class Strand : public Runtime {
 public:
  explicit Strand(Runtime& runtime)
      : state_(std::make_shared<State>(runtime)) {}

  ~Strand() {
    // Destroying a Strand from one of its own callables cannot wait for the
    // drain loop; that callable must arrange the lifetime itself. A stopped
    // runtime cannot drain queued work, so waiting would hang.
    if (State::active_thread != state_.get() &&
        !state_->runtime.stop_token().stop_requested()) {
      state_->wait_idle();
    }
  }

  Strand(const Strand&) = delete;
  Strand& operator=(const Strand&) = delete;

  // Waits until every callable posted so far has finished. Must not be called
  // from a callable currently running on this Strand.
  void wait_idle() { state_->wait_idle(); }

  bool post(Functor functor) override {
    if (!functor) {
      return false;
    }
    return state_->post(std::move(functor));
  }

  TimerHandle schedule_after(std::chrono::milliseconds delay, Functor functor) override;

  // True while the current runtime thread is executing this Strand.
  bool is_in_strand() const noexcept;

  bool is_in_runtime_thread() const noexcept override {
    return state_->runtime.is_in_runtime_thread();
  }

  std::stop_token stop_token() const noexcept override {
    return state_->runtime.stop_token();
  }

 private:
  struct State : public std::enable_shared_from_this<State> {
    explicit State(Runtime& target) : runtime(target) {}

    bool post(Functor functor);

    void wait_idle() {
      if (active_thread == this) {
        throw std::logic_error("Strand::wait_idle must not run on this strand");
      }
      std::unique_lock<std::mutex> lock(mutex);
      idle_cv.wait(lock, [this] { return !draining && pending == 0; });
    }

    void drain() {
      active_thread = this;
      while (true) {
        Functor next;
        {
          std::lock_guard<std::mutex> lock(mutex);
          if (queue.empty()) {
            draining = false;
            active_thread = nullptr;
            idle_cv.notify_all();
            return;
          }
          next = std::move(queue.front());
          queue.pop_front();
        }

        try {
          next();
        } catch (...) {
          // A throwing callable must not stop the serial executor.
        }

        {
          std::lock_guard<std::mutex> lock(mutex);
          --pending;
          if (pending == 0) {
            idle_cv.notify_all();
          }
        }
      }
    }

    Runtime& runtime;
    std::mutex mutex;
    std::condition_variable idle_cv;
    std::deque<Functor> queue;
    std::size_t pending = 0;
    bool draining = false;
    bool closed = false;
    inline static thread_local State* active_thread = nullptr;
  };

  std::shared_ptr<State> state_;
};

inline bool Strand::State::post(Functor functor) {
  bool schedule = false;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (closed) {
      return false;
    }
    queue.push_back(std::move(functor));
    ++pending;
    if (!draining) {
      draining = true;
      schedule = true;
    }
  }

  if (!schedule) {
    return true;
  }

  auto self = shared_from_this();
  if (!runtime.post([self] { self->drain(); })) {
    std::lock_guard<std::mutex> lock(mutex);
    closed = true;
    queue.clear();
    pending = 0;
    draining = false;
    idle_cv.notify_all();
    return false;
  }
  return true;
}

inline TimerHandle Strand::schedule_after(std::chrono::milliseconds delay,
                                          Functor functor) {
  auto alive = std::make_shared<std::atomic<bool>>(true);
  auto state = state_;
  auto timer = state->runtime.schedule_after(
      delay, [alive, state, functor = std::move(functor)]() mutable {
        if (!alive->load(std::memory_order_acquire)) {
          return;
        }
        (void)state->post(std::move(functor));
      });
  if (!timer.valid()) {
    return {};
  }

  auto timer_handle = std::make_shared<TimerHandle>(std::move(timer));
  return TimerHandle([alive, timer_handle] {
    alive->store(false, std::memory_order_release);
    timer_handle->cancel();
  });
}

inline bool Strand::is_in_strand() const noexcept {
  return State::active_thread == state_.get();
}

}  // namespace cppkit::coro
