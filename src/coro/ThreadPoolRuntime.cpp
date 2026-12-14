#include <cppkit/coro/ThreadPoolRuntime.h>

#include <cppkit/ThreadPool.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace cppkit::coro {
namespace {

thread_local ThreadPoolRuntime* t_current_runtime = nullptr;

class ScopedRuntime {
 public:
  explicit ScopedRuntime(ThreadPoolRuntime* runtime) noexcept : previous_(t_current_runtime) {
    t_current_runtime = runtime;
  }

  ~ScopedRuntime() { t_current_runtime = previous_; }

 private:
  ThreadPoolRuntime* previous_;
};

using Clock = std::chrono::steady_clock;

}  // namespace

struct ThreadPoolRuntime::Impl {
  struct TimerEntry {
    Clock::time_point when;
    Runtime::Functor callback;
    std::shared_ptr<std::atomic<bool>> canceled;
  };

  explicit Impl(std::size_t thread_count)
      : pool(cppkit::ThreadPool::Options{
            thread_count, 0, cppkit::ThreadPool::OverflowPolicy::k_block,
            cppkit::ThreadPool::QueuePolicy::k_fifo, "cppkit-coro", {}}) {}

  std::mutex mutex;
  std::condition_variable timer_cv;
  std::multimap<Clock::time_point, std::shared_ptr<TimerEntry>> timers;
  cppkit::ThreadPool pool;
  std::thread timer_thread;
  std::stop_source stop_source;
  bool stop_requested = false;
  bool stopping = false;
};

ThreadPoolRuntime::ThreadPoolRuntime(std::size_t thread_count)
    : impl_(std::make_unique<Impl>(thread_count)) {
  impl_->timer_thread = std::thread([this] { timer_loop(); });
}

ThreadPoolRuntime::~ThreadPoolRuntime() {
  request_stop();

  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stopping = true;
  }
  impl_->timer_cv.notify_all();

  if (impl_->timer_thread.joinable()) {
    impl_->timer_thread.join();
  }
  impl_->pool.shutdown(true);
}

void ThreadPoolRuntime::request_stop() {
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->stop_requested) {
      return;
    }
    impl_->stop_requested = true;
  }

  // Invoke cancellation callbacks outside the lock: they may post resume
  // work back to this runtime.
  (void)impl_->stop_source.request_stop();

  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->timers.clear();
  }
  impl_->timer_cv.notify_all();
}

bool ThreadPoolRuntime::post(Functor functor) {
  return impl_->pool.post([this, functor = std::move(functor)]() mutable {
    ScopedRuntime scope(this);
    functor();
  }).has_value();
}

TimerHandle ThreadPoolRuntime::schedule_after(std::chrono::milliseconds delay, Functor functor) {
  auto canceled = std::make_shared<std::atomic<bool>>(false);
  auto entry = std::make_shared<Impl::TimerEntry>(
      Impl::TimerEntry{Clock::now() + (delay > std::chrono::milliseconds(0) ? delay
                                                                           : std::chrono::milliseconds(0)),
                       std::move(functor), canceled});

  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->stopping || impl_->stop_requested) {
      return TimerHandle();
    }
    impl_->timers.emplace(entry->when, std::move(entry));
  }
  impl_->timer_cv.notify_all();

  return TimerHandle([canceled] { canceled->store(true, std::memory_order_relaxed); });
}

bool ThreadPoolRuntime::is_in_runtime_thread() const noexcept {
  return t_current_runtime == this;
}

std::stop_token ThreadPoolRuntime::stop_token() const noexcept {
  return impl_->stop_source.get_token();
}

void ThreadPoolRuntime::timer_loop() {
  ScopedRuntime scope(this);

  std::unique_lock<std::mutex> lock(impl_->mutex);
  while (!impl_->stopping) {
    if (impl_->stop_requested && impl_->timers.empty()) {
      break;
    }
    if (impl_->timers.empty()) {
      impl_->timer_cv.wait(lock, [this] {
        return impl_->stopping || impl_->stop_requested || !impl_->timers.empty();
      });
      continue;
    }

    const auto deadline = impl_->timers.begin()->first;
    impl_->timer_cv.wait_until(lock, deadline);

    if (impl_->stopping) {
      break;
    }

    const auto now = Clock::now();
    while (!impl_->timers.empty() && impl_->timers.begin()->first <= now) {
      auto entry = std::move(impl_->timers.begin()->second);
      impl_->timers.erase(impl_->timers.begin());
      if (entry->canceled->load(std::memory_order_relaxed)) {
        continue;
      }

      auto callback = std::move(entry->callback);
      lock.unlock();
      (void)post(std::move(callback));
      lock.lock();
    }
  }
}

}  // namespace cppkit::coro
