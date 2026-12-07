#pragma once

#include <cppkit/coro/Runtime.h>

#include <cstddef>
#include <memory>

namespace cppkit::coro {

// Standalone Runtime backed by worker threads and a dedicated timer thread.
// It only depends on Base and can be used without the net module.
class ThreadPoolRuntime : public Runtime {
 public:
  ThreadPoolRuntime(const ThreadPoolRuntime&) = delete;
  ThreadPoolRuntime& operator=(const ThreadPoolRuntime&) = delete;
  ThreadPoolRuntime(ThreadPoolRuntime&&) = delete;
  ThreadPoolRuntime& operator=(ThreadPoolRuntime&&) = delete;

 public:
  // thread_count == 0 uses hardware_concurrency (minimum 1).
  explicit ThreadPoolRuntime(std::size_t thread_count = 1);
  ~ThreadPoolRuntime() override;

  bool post(Functor functor) override;
  TimerHandle schedule_after(std::chrono::milliseconds delay, Functor functor) override;
  bool is_in_runtime_thread() const noexcept override;
  std::stop_token stop_token() const noexcept override;

  // Cancels all Tasks using this runtime's stop token and clears pending
  // timers. Workers keep draining resume callbacks until destruction.
  void request_stop();

 private:
  struct Impl;

  void worker_loop();
  void timer_loop();

  std::unique_ptr<Impl> impl_;
};

}  // namespace cppkit::coro