#pragma once

#include <cppkit/Error.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cppkit {

class ThreadPoolRejected : public std::runtime_error {
 public:
  ThreadPoolRejected() : std::runtime_error("thread pool rejected the task") {}
  explicit ThreadPoolRejected(const char* message) : std::runtime_error(message) {}
};

class ThreadPoolCancelled : public std::runtime_error {
 public:
  ThreadPoolCancelled() : std::runtime_error("thread pool task cancelled") {}
};

struct ThreadPoolMetrics {
  std::size_t thread_count = 0;
  std::size_t worker_count = 0;
  std::size_t pending_tasks = 0;
  std::size_t active_tasks = 0;
  std::uint64_t completed_tasks = 0;
  std::uint64_t rejected_tasks = 0;
  std::uint64_t cancelled_tasks = 0;
};

// Work-stealing thread pool with an optional bounded queue.
//
// Each worker owns LIFO normal/low-priority deques and steals from other
// workers when its own queues are empty. High-priority tasks use a shared
// queue and are always checked first. post()/submit() return false/throw
// ThreadPoolRejected after shutdown starts. When a bounded queue is full,
// k_block waits for space and k_reject rejects immediately. shutdown(true)
// drains queued tasks; shutdown(false) discards them. The destructor performs
// a graceful drain.
class ThreadPool {
 public:
  enum class OverflowPolicy {
    k_block,
    k_reject,
  };

  enum class Priority {
    k_low,
    k_normal,
    k_high,
  };

  enum class QueuePolicy {
    k_fifo,
    k_lifo,
  };

  using Task = std::move_only_function<void()>;
  using ErrorHandler = std::function<void(std::exception_ptr)>;

  struct Options {
    // 0 uses std::thread::hardware_concurrency(), with a minimum of 1.
    std::size_t thread_count = 0;
    // 0 means unbounded.
    std::size_t queue_capacity = 0;
    OverflowPolicy overflow = OverflowPolicy::k_block;
    QueuePolicy queue_policy = QueuePolicy::k_fifo;
    std::string name = "CppKit";
    // Called when a posted raw Task throws. The exception is swallowed if the
    // handler is empty or itself throws.
    ErrorHandler error_handler;
  };

  ThreadPool();
  explicit ThreadPool(Options options);
  explicit ThreadPool(std::size_t thread_count, std::size_t queue_capacity = 0,
                      std::string name = "CppKit");
  ~ThreadPool();

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;
  ThreadPool(ThreadPool&&) = delete;
  ThreadPool& operator=(ThreadPool&&) = delete;

  bool post(Task task);
  bool post(Task task, Priority priority);

  // Non-throwing submission result. A false post() maps to k_shutdown,
  // k_rejected, or k_overflow here.
  Status try_post(Task task, Priority priority = Priority::k_normal);

  // Returns a task id, or 0 when the pool is not accepting tasks. cancel(id)
  // removes a still-queued task and prevents it from running.
  std::uint64_t post_cancellable(Task task);
  std::uint64_t post_cancellable(Task task, Priority priority);

  template <typename F, typename = std::enable_if_t<std::is_invocable_v<F&>>>
  bool post(F&& task) {
    return post(Task(std::forward<F>(task)));
  }

  template <typename F, typename = std::enable_if_t<std::is_invocable_v<F&>>>
  bool post(F&& task, Priority priority) {
    return post(Task(std::forward<F>(task)), priority);
  }

  // Enqueues a callable and returns a future for its result. Throws
  // ThreadPoolRejected when the pool is shutting down or rejects the task.
  template <typename F, typename... Args>
  Result<std::future<std::invoke_result_t<F, Args...>>> try_submit(
      F&& function, Args&&... args) {
    try {
      return submit(std::forward<F>(function), std::forward<Args>(args)...);
    } catch (const ThreadPoolRejected& error) {
      return cppkit::fail(cppkit::errc::k_rejected, error.what());
    } catch (const std::exception& error) {
      return cppkit::fail(cppkit::errc::k_unknown, error.what());
    }
  }

  template <typename F, typename... Args>
  std::future<std::invoke_result_t<F, Args...>> submit(F&& function, Args&&... args) {
    using Result = std::invoke_result_t<F, Args...>;

    auto callable = std::make_shared<std::decay_t<F>>(std::forward<F>(function));
    auto arguments =
        std::make_shared<std::tuple<std::decay_t<Args>...>>(std::forward<Args>(args)...);

    auto packaged = std::make_shared<std::packaged_task<Result()>>(
        [callable, arguments]() -> Result {
          return std::apply(
              [&callable](auto&&... unpacked) -> Result {
                return std::invoke(*callable, std::forward<decltype(unpacked)>(unpacked)...);
              },
              std::move(*arguments));
        });

    auto future = packaged->get_future();
    if (!post([packaged] { (*packaged)(); })) {
      throw ThreadPoolRejected("thread pool is not accepting tasks");
    }
    return future;
  }

  // Like submit(), but the returned id can be passed to cancel(). A cancelled
  // task's future throws ThreadPoolCancelled.
  template <typename F, typename... Args>
  std::pair<std::future<std::invoke_result_t<F, Args...>>, std::uint64_t>
  submit_cancellable(F&& function, Args&&... args) {
    using Result = std::invoke_result_t<F, Args...>;

    auto callable = std::make_shared<std::decay_t<F>>(std::forward<F>(function));
    auto arguments =
        std::make_shared<std::tuple<std::decay_t<Args>...>>(std::forward<Args>(args)...);
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();

    Task task([callable, arguments, promise]() mutable {
      try {
        if constexpr (std::is_void_v<Result>) {
          std::apply(
              [&callable](auto&&... unpacked) {
                std::invoke(*callable, std::forward<decltype(unpacked)>(unpacked)...);
              },
              std::move(*arguments));
          promise->set_value();
        } else {
          promise->set_value(std::apply(
              [&callable](auto&&... unpacked) -> Result {
                return std::invoke(*callable, std::forward<decltype(unpacked)>(unpacked)...);
              },
              std::move(*arguments)));
        }
      } catch (...) {
        promise->set_exception(std::current_exception());
      }
    });

    const std::uint64_t id = post_cancellable(
        std::move(task),
        [promise] {
          try {
            promise->set_exception(std::make_exception_ptr(ThreadPoolCancelled()));
          } catch (...) {
          }
        },
        Priority::k_normal);
    if (id == 0) {
      throw ThreadPoolRejected("thread pool is not accepting tasks");
    }
    return {std::move(future), id};
  }

  // Cancels a queued task by id. Returns false when the task is unknown or has
  // already started executing.
  bool cancel(std::uint64_t id);

  // Runs a task after a delay. Returns 0 when the pool is shutting down.
  std::uint64_t schedule_after(std::chrono::milliseconds delay, Task task);
  Result<std::uint64_t> try_schedule_after(std::chrono::milliseconds delay, Task task);

  // Cancels a scheduled task that has not started yet.
  bool cancel_timer(std::uint64_t id);

  template <typename F, typename... Args>
  std::future<std::invoke_result_t<F, Args...>> submit_after(
      std::chrono::milliseconds delay, F&& function, Args&&... args) {
    using Result = std::invoke_result_t<F, Args...>;

    auto callable = std::make_shared<std::decay_t<F>>(std::forward<F>(function));
    auto arguments =
        std::make_shared<std::tuple<std::decay_t<Args>...>>(std::forward<Args>(args)...);
    auto packaged = std::make_shared<std::packaged_task<Result()>>(
        [callable, arguments]() -> Result {
          return std::apply(
              [&callable](auto&&... unpacked) -> Result {
                return std::invoke(*callable, std::forward<decltype(unpacked)>(unpacked)...);
              },
              std::move(*arguments));
        });

    auto future = packaged->get_future();
    const std::uint64_t id = schedule_after(delay, [packaged] { (*packaged)(); });
    if (id == 0) {
      throw ThreadPoolRejected("thread pool is not accepting tasks");
    }
    return future;
  }

  // Changes the desired worker count. Growing starts new workers immediately;
  // shrinking retires idle workers as they wake up.
  void set_thread_count(std::size_t count);

  // Stops accepting new tasks. drain == true processes queued tasks before the
  // workers exit; false discards them. Safe to call more than once.
  void shutdown(bool drain = true);

  // Waits until the queue is empty and no worker is executing a task.
  // Must not be called from a worker thread.
  void wait_idle();

  bool running() const;
  bool in_worker_thread() const noexcept;

  std::size_t thread_count() const noexcept { return desired_threads_.load(); }
  std::size_t worker_count() const;
  std::size_t pending_tasks() const;
  std::size_t active_tasks() const;
  std::uint64_t completed_tasks() const noexcept { return completed_tasks_.load(); }
  std::uint64_t rejected_tasks() const noexcept { return rejected_tasks_.load(); }
  std::uint64_t cancelled_tasks() const noexcept { return cancelled_tasks_.load(); }
  ThreadPoolMetrics metrics() const;
  const std::string& name() const noexcept { return name_; }

 private:
  struct Entry {
    std::uint64_t id = 0;
    Task task;
    std::function<void()> on_cancel;
  };

  struct Worker;

  using Clock = std::chrono::steady_clock;

  struct TimerEntry;
  using TimerPtr = std::shared_ptr<TimerEntry>;
  using TimerMap = std::multimap<Clock::time_point, TimerPtr>;

  struct TimerEntry {
    std::uint64_t id = 0;
    Task task;
    TimerMap::iterator iterator;
    bool canceled = false;
  };

  Status enqueue(Task task, std::uint64_t id, std::function<void()> on_cancel,
                 Priority priority);
  std::uint64_t post_cancellable(Task task, std::function<void()> on_cancel,
                                 Priority priority);

  bool begin_post();
  void end_post();
  bool reserve_slot();
  void note_dequeued();

  bool push_to_worker(Entry& entry, Priority priority);
  bool pop_own(Worker* worker, Entry* entry);
  bool steal(Worker* worker, Entry* entry);

  struct WorkerView {
    Worker* const* data = nullptr;
    std::size_t size = 0;
  };

  WorkerView worker_view() const;
  void add_workers_locked(std::size_t count);
  void retarget_workers_locked(std::size_t count);
  void publish_workers_locked();
  void clear_queues();

  void ensure_timer_thread();
  void timer_loop();

  void worker_loop(Worker* worker);
  void set_thread_name(std::size_t index) noexcept;
  void stop_workers(bool drain);

  const std::size_t queue_capacity_;
  const OverflowPolicy overflow_;
  const QueuePolicy queue_policy_;
  const std::string name_;
  const ErrorHandler error_handler_;

  std::atomic<std::size_t> queued_total_{0};
  std::atomic<std::size_t> active_tasks_{0};
  std::atomic<std::size_t> alive_threads_{0};
  std::atomic<std::size_t> desired_threads_{0};
  std::atomic<bool> stopping_{false};
  std::atomic<bool> discard_{false};
  std::atomic<std::uint64_t> posters_{0};

  std::mutex idle_mutex_;
  std::condition_variable idle_cv_;
  std::atomic<std::size_t> idle_waiters_{0};

  std::mutex workers_mutex_;
  std::vector<std::unique_ptr<Worker>> workers_;
  std::atomic<std::shared_ptr<const std::vector<Worker*>>> worker_snapshot_;
  std::atomic<std::uint64_t> worker_version_{0};
  std::atomic<std::size_t> next_worker_index_{0};

  std::atomic<std::uint64_t> next_task_id_{1};
  std::atomic<std::uint64_t> completed_tasks_{0};
  std::atomic<std::uint64_t> rejected_tasks_{0};
  std::atomic<std::uint64_t> cancelled_tasks_{0};

  std::mutex timer_mutex_;
  std::condition_variable timer_cv_;
  TimerMap timers_;
  std::unordered_map<std::uint64_t, TimerPtr> active_timers_;
  std::thread timer_thread_;
  bool timer_thread_started_ = false;
  bool timer_stopping_ = false;
  std::atomic<std::uint64_t> next_timer_id_{1};

  std::mutex join_mutex_;
  bool joined_ = false;
};

}  // namespace cppkit
