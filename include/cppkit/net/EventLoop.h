#pragma once

#include <cppkit/coro/Runtime.h>
#include <cppkit/net/Callbacks.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/TimerId.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace cppkit::net {

class Channel;
class Poller;
class TimerQueue;

// The reactor. One EventLoop belongs to exactly one thread, which must call
// loop(). Cross-thread operations are posted with run_in_loop()/queue_in_loop().
class EventLoop : public coro::Runtime {
 public:
  EventLoop(const EventLoop&) = delete;
  EventLoop& operator=(const EventLoop&) = delete;
  EventLoop(EventLoop&&) = delete;
  EventLoop& operator=(EventLoop&&) = delete;

 public:
  using Functor = coro::Runtime::Functor;
  using TimePoint = std::chrono::steady_clock::time_point;

  EventLoop();
  ~EventLoop();

  void loop();
  void quit();

  void run_in_loop(Functor callback);
  void queue_in_loop(Functor callback);

  bool is_in_loop_thread() const noexcept;
  void assert_in_loop_thread() const;
  bool is_looping() const noexcept { return looping_.load(std::memory_order_acquire); }

  // Number of functors queued by other threads. Useful for metrics.
  std::size_t pending_task_count() const;

  TimerId run_at(TimePoint when, TimerCallback callback);
  TimerId run_after(std::chrono::milliseconds delay, TimerCallback callback);
  TimerId run_every(std::chrono::milliseconds interval, TimerCallback callback);
  void cancel_timer(TimerId timer_id);

  void wakeup();
  void update_channel(Channel* channel);
  void remove_channel(Channel* channel);
  bool has_channel(Channel* channel) const;

  // coro::Runtime
  bool post(Functor functor) override;
  coro::TimerHandle schedule_after(std::chrono::milliseconds delay, Functor functor) override;
  bool is_in_runtime_thread() const noexcept override;
  std::stop_token stop_token() const noexcept override;

  // Cancels coroutines waiting on this loop's runtime token. Call this while
  // the loop is still running if pending coroutines must be unwound.
  void request_stop();

  static EventLoop* get_event_loop_of_current_thread() noexcept;

 private:
  void handle_wakeup();
  void do_pending_functors();

  const std::thread::id thread_id_;
  std::atomic<bool> quit_{false};
  std::atomic<bool> looping_{false};
  bool calling_pending_functors_ = false;
  socket_t wakeup_recv_ = k_invalid_socket;
  socket_t wakeup_send_ = k_invalid_socket;
  std::unique_ptr<Channel> wakeup_channel_;
  std::unique_ptr<Poller> poller_;
  std::unique_ptr<TimerQueue> timer_queue_;
  mutable std::mutex mutex_;
  std::vector<Functor> pending_functors_;
  std::atomic<uint64_t> next_timer_id_{1};
  std::stop_source stop_source_;
};

}  // namespace cppkit::net