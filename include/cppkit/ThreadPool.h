#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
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

// Fixed-size thread pool with an optional bounded queue.
//
// post()/submit() return false/throw ThreadPoolRejected after shutdown starts.
// When a bounded queue is full, k_block waits for space and k_reject rejects
// immediately. shutdown(true) drains queued tasks; shutdown(false) discards
// them. The destructor performs a graceful drain.
class ThreadPool {
 public:
  enum class OverflowPolicy {
    k_block,
    k_reject,
  };

  using Task = std::move_only_function<void()>;
  using ErrorHandler = std::function<void(std::exception_ptr)>;

  struct Options {
    // 0 uses std::thread::hardware_concurrency(), with a minimum of 1.
    std::size_t thread_count = 0;
    // 0 means unbounded.
    std::size_t queue_capacity = 0;
    OverflowPolicy overflow = OverflowPolicy::k_block;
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

  // Returns a task id, or 0 when the pool is not accepting tasks. cancel(id)
  // removes a still-queued task and prevents it from running.
  std::uint64_t post_cancellable(Task task);

  template <typename F, typename = std::enable_if_t<std::is_invocable_v<F&>>>
  bool post(F&& task) {
    return post(Task(std::forward<F>(task)));
  }

  // Enqueues a callable and returns a future for its result. Throws
  // ThreadPoolRejected when the pool is shutting down or rejects the task.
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
        std::move(task), [promise] {
          try {
            promise->set_exception(std::make_exception_ptr(ThreadPoolCancelled()));
          } catch (...) {
          }
        });
    if (id == 0) {
      throw ThreadPoolRejected("thread pool is not accepting tasks");
    }
    return {std::move(future), id};
  }

  // Cancels a queued task by id. Returns false when the task is unknown or has
  // already started executing.
  bool cancel(std::uint64_t id);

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

  bool enqueue(Task task, std::uint64_t id, std::function<void()> on_cancel);
  std::uint64_t post_cancellable(Task task, std::function<void()> on_cancel);

  void worker_loop(std::size_t index);
  void set_thread_name(std::size_t index) noexcept;
  void stop_workers(bool drain);

  const std::size_t queue_capacity_;
  const OverflowPolicy overflow_;
  const std::string name_;
  const ErrorHandler error_handler_;

  mutable std::mutex mutex_;
  std::condition_variable work_available_;
  std::condition_variable space_available_;
  std::condition_variable idle_;
  std::deque<Entry> tasks_;
  std::size_t active_tasks_ = 0;
  std::size_t alive_threads_ = 0;
  std::atomic<std::size_t> desired_threads_{0};
  bool stopping_ = false;

  std::atomic<std::uint64_t> next_task_id_{1};
  std::atomic<std::uint64_t> completed_tasks_{0};
  std::atomic<std::uint64_t> rejected_tasks_{0};
  std::atomic<std::uint64_t> cancelled_tasks_{0};

  std::mutex join_mutex_;
  bool joined_ = false;
  std::vector<std::thread> workers_;
};

}  // namespace cppkit
