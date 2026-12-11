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
      queue_policy_(options.queue_policy),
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
    : ThreadPool(Options{thread_count, queue_capacity, OverflowPolicy::k_block,
                         QueuePolicy::k_fifo, std::move(name), {}}) {}

ThreadPool::~ThreadPool() { shutdown(true); }

bool ThreadPool::post(Task task) { return post(std::move(task), Priority::k_normal); }

bool ThreadPool::post(Task task, Priority priority) {
  return enqueue(std::move(task), 0, {}, priority);
}

std::uint64_t ThreadPool::post_cancellable(Task task) {
  return post_cancellable(std::move(task), Priority::k_normal);
}

std::uint64_t ThreadPool::post_cancellable(Task task, Priority priority) {
  return post_cancellable(std::move(task), {}, priority);
}

std::uint64_t ThreadPool::post_cancellable(Task task, std::function<void()> on_cancel,
                                           Priority priority) {
  const std::uint64_t id = next_task_id_.fetch_add(1, std::memory_order_relaxed);
  if (!enqueue(std::move(task), id, std::move(on_cancel), priority)) {
    return 0;
  }
  return id;
}

std::size_t ThreadPool::queued_count_locked() const {
  return high_tasks_.size() + normal_tasks_.size() + low_tasks_.size();
}

bool ThreadPool::enqueue(Task task, std::uint64_t id, std::function<void()> on_cancel,
                         Priority priority) {
  std::unique_lock<std::mutex> lock(mutex_);
  if (stopping_) {
    rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  if (queue_capacity_ > 0 && queued_count_locked() >= queue_capacity_) {
    if (overflow_ == OverflowPolicy::k_reject) {
      rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    space_available_.wait(lock, [this] {
      return stopping_ || queued_count_locked() < queue_capacity_;
    });
    if (stopping_) {
      rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
  }

  Entry entry{id, std::move(task), std::move(on_cancel)};
  switch (priority) {
    case Priority::k_high:
      high_tasks_.push_back(std::move(entry));
      break;
    case Priority::k_low:
      low_tasks_.push_back(std::move(entry));
      break;
    case Priority::k_normal:
    default:
      normal_tasks_.push_back(std::move(entry));
      break;
  }
  work_available_.notify_one();
  return true;
}

bool ThreadPool::pop_locked(Entry* entry) {
  if (!high_tasks_.empty()) {
    *entry = std::move(high_tasks_.front());
    high_tasks_.pop_front();
    return true;
  }
  if (!normal_tasks_.empty()) {
    if (queue_policy_ == QueuePolicy::k_lifo) {
      *entry = std::move(normal_tasks_.back());
      normal_tasks_.pop_back();
    } else {
      *entry = std::move(normal_tasks_.front());
      normal_tasks_.pop_front();
    }
    return true;
  }
  if (!low_tasks_.empty()) {
    *entry = std::move(low_tasks_.front());
    low_tasks_.pop_front();
    return true;
  }
  return false;
}

bool ThreadPool::cancel(std::uint64_t id) {
  if (id == 0) {
    return false;
  }

  std::function<void()> on_cancel;
  {
    std::lock_guard<std::mutex> lock(mutex_);

    const auto remove_from = [id, &on_cancel](std::deque<Entry>* queue) {
      const auto it = std::find_if(queue->begin(), queue->end(),
                                   [id](const Entry& entry) { return entry.id == id; });
      if (it == queue->end()) {
        return false;
      }
      on_cancel = std::move(it->on_cancel);
      queue->erase(it);
      return true;
    };

    const bool removed = remove_from(&high_tasks_) || remove_from(&normal_tasks_) ||
                         remove_from(&low_tasks_);
    if (!removed) {
      return false;
    }
    cancelled_tasks_.fetch_add(1, std::memory_order_relaxed);
  }

  space_available_.notify_one();
  if (on_cancel) {
    on_cancel();
  }
  return true;
}

std::uint64_t ThreadPool::schedule_after(std::chrono::milliseconds delay, Task task) {
  ensure_timer_thread();

  if (delay < std::chrono::milliseconds(0)) {
    delay = std::chrono::milliseconds(0);
  }
  const std::uint64_t id = next_timer_id_.fetch_add(1, std::memory_order_relaxed);
  auto entry = std::make_shared<TimerEntry>();
  entry->id = id;
  entry->task = std::move(task);

  {
    std::lock_guard<std::mutex> lock(timer_mutex_);
    if (timer_stopping_) {
      return 0;
    }
    const auto iterator = timers_.emplace(Clock::now() + delay, entry);
    entry->iterator = iterator;
    active_timers_[id] = std::move(entry);
  }
  timer_cv_.notify_all();
  return id;
}

bool ThreadPool::cancel_timer(std::uint64_t id) {
  if (id == 0) {
    return false;
  }
  std::lock_guard<std::mutex> lock(timer_mutex_);
  const auto it = active_timers_.find(id);
  if (it == active_timers_.end()) {
    return false;
  }
  const TimerPtr entry = it->second;
  entry->canceled = true;
  timers_.erase(entry->iterator);
  active_timers_.erase(it);
  return true;
}

void ThreadPool::ensure_timer_thread() {
  std::lock_guard<std::mutex> lock(timer_mutex_);
  if (!timer_thread_started_ && !timer_stopping_) {
    timer_thread_started_ = true;
    timer_thread_ = std::thread([this] { timer_loop(); });
  }
}

void ThreadPool::timer_loop() {
  while (true) {
    std::unique_lock<std::mutex> lock(timer_mutex_);
    if (timer_stopping_) {
      break;
    }
    if (timers_.empty()) {
      timer_cv_.wait(lock, [this] { return timer_stopping_ || !timers_.empty(); });
      continue;
    }

    const Clock::time_point when = timers_.begin()->first;
    if (timer_cv_.wait_until(lock, when) != std::cv_status::timeout) {
      if (timer_stopping_) {
        break;
      }
      continue;
    }

    const Clock::time_point now = Clock::now();
    std::vector<TimerPtr> expired;
    while (!timers_.empty() && timers_.begin()->first <= now) {
      TimerPtr entry = timers_.begin()->second;
      timers_.erase(timers_.begin());
      active_timers_.erase(entry->id);
      if (!entry->canceled) {
        expired.push_back(std::move(entry));
      }
    }
    lock.unlock();

    for (auto& entry : expired) {
      (void)post(std::move(entry->task));
    }
  }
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
  if (timer_thread_.joinable()) {
    timer_thread_.join();
  }
  joined_ = true;
}

void ThreadPool::wait_idle() {
  if (in_worker_thread()) {
    throw std::logic_error("ThreadPool::wait_idle must not run on a worker thread");
  }

  std::unique_lock<std::mutex> lock(mutex_);
  idle_.wait(lock, [this] { return queued_count_locked() == 0 && active_tasks_ == 0; });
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
  return queued_count_locked();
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
      queued_count_locked(),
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
      high_tasks_.clear();
      normal_tasks_.clear();
      low_tasks_.clear();
    }
  }
  work_available_.notify_all();
  space_available_.notify_all();
  idle_.notify_all();

  {
    std::lock_guard<std::mutex> lock(timer_mutex_);
    timer_stopping_ = true;
    timers_.clear();
    active_timers_.clear();
  }
  timer_cv_.notify_all();
}

void ThreadPool::worker_loop(std::size_t index) {
  set_thread_name(index);
  ScopedPool current_pool(this);

  while (true) {
    Entry entry;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      work_available_.wait(lock, [this] {
        return stopping_ || queued_count_locked() > 0 ||
               alive_threads_ > desired_threads_.load();
      });

      if (!pop_locked(&entry)) {
        if (stopping_) {
          return;
        }
        if (alive_threads_ > desired_threads_.load()) {
          --alive_threads_;
          return;
        }
        continue;
      }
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
      if (queued_count_locked() == 0 && active_tasks_ == 0) {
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
