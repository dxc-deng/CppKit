#include <cppkit/ThreadPool.h>

#include "common/PlatformUtil.h"

#include <algorithm>
#include <exception>
#include <mutex>
#include <utility>

namespace cppkit {
namespace {

thread_local ThreadPool* t_current_pool = nullptr;

class ScopedPool {
 public:
  explicit ScopedPool(ThreadPool* pool) noexcept : previous_(t_current_pool) {
    t_current_pool = pool;
  }

  ~ScopedPool() { t_current_pool = previous_; }

 private:
  ThreadPool* previous_;
};

}  // namespace

ThreadPool::ThreadPool() : ThreadPool(Options{}) {}

ThreadPool::ThreadPool(Options options)
    : queue_capacity_(options.queue_capacity),
      overflow_(options.overflow),
      name_(std::move(options.name)),
      error_handler_(std::move(options.error_handler)) {
  const std::size_t initial = options.thread_count == 0
                                  ? std::max<std::size_t>(
                                        1, std::thread::hardware_concurrency())
                                  : options.thread_count;
  desired_threads_.store(initial);
  alive_threads_ = initial;
  workers_.reserve(initial);
  for (std::size_t index = 0; index < initial; ++index) {
    workers_.emplace_back([this, index] { worker_loop(index); });
  }
}

ThreadPool::ThreadPool(std::size_t thread_count, std::size_t queue_capacity, std::string name)
    : ThreadPool(Options{thread_count, queue_capacity, OverflowPolicy::k_block, std::move(name),
                         {}}) {}

ThreadPool::~ThreadPool() { shutdown(true); }

bool ThreadPool::post(Task task) { return enqueue(std::move(task), 0, {}); }

std::uint64_t ThreadPool::post_cancellable(Task task) {
  return post_cancellable(std::move(task), {});
}

std::uint64_t ThreadPool::post_cancellable(Task task, std::function<void()> on_cancel) {
  const std::uint64_t id = next_task_id_.fetch_add(1, std::memory_order_relaxed);
  if (!enqueue(std::move(task), id, std::move(on_cancel))) {
    return 0;
  }
  return id;
}

bool ThreadPool::enqueue(Task task, std::uint64_t id, std::function<void()> on_cancel) {
  std::unique_lock<std::mutex> lock(mutex_);
  if (stopping_) {
    rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  if (queue_capacity_ > 0 && tasks_.size() >= queue_capacity_) {
    if (overflow_ == OverflowPolicy::k_reject) {
      rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    space_available_.wait(lock, [this] {
      return stopping_ || tasks_.size() < queue_capacity_;
    });
    if (stopping_) {
      rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
  }

  tasks_.push_back(Entry{id, std::move(task), std::move(on_cancel)});
  work_available_.notify_one();
  return true;
}

bool ThreadPool::cancel(std::uint64_t id) {
  if (id == 0) {
    return false;
  }

  std::function<void()> on_cancel;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(tasks_.begin(), tasks_.end(),
                                 [id](const Entry& entry) { return entry.id == id; });
    if (it == tasks_.end()) {
      return false;
    }
    on_cancel = std::move(it->on_cancel);
    tasks_.erase(it);
    cancelled_tasks_.fetch_add(1, std::memory_order_relaxed);
  }

  space_available_.notify_one();
  if (on_cancel) {
    on_cancel();
  }
  return true;
}

void ThreadPool::set_thread_count(std::size_t count) {
  if (count == 0) {
    count = 1;
  }

  std::lock_guard<std::mutex> join_lock(join_mutex_);
  std::size_t to_add = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) {
      return;
    }
    desired_threads_.store(count);
    if (count > alive_threads_) {
      to_add = count - alive_threads_;
    } else if (count < alive_threads_) {
      work_available_.notify_all();
    }
  }

  if (to_add == 0) {
    return;
  }

  workers_.reserve(workers_.size() + to_add);
  for (std::size_t i = 0; i < to_add; ++i) {
    const std::size_t index = workers_.size();
    workers_.emplace_back([this, index] { worker_loop(index); });
    std::lock_guard<std::mutex> lock(mutex_);
    ++alive_threads_;
  }
}

void ThreadPool::shutdown(bool drain) {
  stop_workers(drain);

  if (in_worker_thread()) {
    return;
  }

  std::lock_guard<std::mutex> join_lock(join_mutex_);
  if (joined_) {
    return;
  }
  for (auto& worker : workers_) {
    if (worker.joinable()) {
      worker.join();
    }
  }
  joined_ = true;
}

void ThreadPool::wait_idle() {
  if (in_worker_thread()) {
    throw std::logic_error("ThreadPool::wait_idle must not run on a worker thread");
  }

  std::unique_lock<std::mutex> lock(mutex_);
  idle_.wait(lock, [this] { return tasks_.empty() && active_tasks_ == 0; });
}

bool ThreadPool::running() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !stopping_;
}

bool ThreadPool::in_worker_thread() const noexcept { return t_current_pool == this; }

std::size_t ThreadPool::worker_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return alive_threads_;
}

std::size_t ThreadPool::pending_tasks() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return tasks_.size();
}

std::size_t ThreadPool::active_tasks() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return active_tasks_;
}

ThreadPoolMetrics ThreadPool::metrics() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return ThreadPoolMetrics{
      desired_threads_.load(std::memory_order_relaxed),
      alive_threads_,
      tasks_.size(),
      active_tasks_,
      completed_tasks_.load(std::memory_order_relaxed),
      rejected_tasks_.load(std::memory_order_relaxed),
      cancelled_tasks_.load(std::memory_order_relaxed),
  };
}

void ThreadPool::stop_workers(bool drain) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    if (!drain) {
      tasks_.clear();
    }
  }
  work_available_.notify_all();
  space_available_.notify_all();
  idle_.notify_all();
}

void ThreadPool::worker_loop(std::size_t index) {
  set_thread_name(index);
  ScopedPool current_pool(this);

  while (true) {
    Entry entry;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      work_available_.wait(lock, [this] {
        return stopping_ || !tasks_.empty() || alive_threads_ > desired_threads_.load();
      });

      if (tasks_.empty()) {
        if (stopping_) {
          return;
        }
        if (alive_threads_ > desired_threads_.load()) {
          --alive_threads_;
          return;
        }
        continue;
      }

      entry = std::move(tasks_.front());
      tasks_.pop_front();
      ++active_tasks_;
    }

    space_available_.notify_one();

    try {
      entry.task();
    } catch (...) {
      if (error_handler_) {
        try {
          error_handler_(std::current_exception());
        } catch (...) {
        }
      }
    }

    completed_tasks_.fetch_add(1, std::memory_order_relaxed);

    {
      std::lock_guard<std::mutex> lock(mutex_);
      --active_tasks_;
      if (tasks_.empty() && active_tasks_ == 0) {
        idle_.notify_all();
      }
    }
  }
}

void ThreadPool::set_thread_name(std::size_t index) noexcept {
  const std::string name = name_ + "-" + std::to_string(index);
  detail::set_current_thread_name(name);
}

}  // namespace cppkit
