#include <cppkit/net/EventLoop.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>
#include <cppkit/net/Poller.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/TimerQueue.h>

#include <functional>
#include <stdexcept>
#include <utility>

namespace cppkit::net {
namespace {

thread_local EventLoop* t_loop_in_this_thread = nullptr;

std::thread::id checked_thread_id() {
  if (t_loop_in_this_thread != nullptr) {
    throw std::runtime_error("another EventLoop already exists in this thread");
  }
  return std::this_thread::get_id();
}

}  // namespace

EventLoop::EventLoop()
    : thread_id_(checked_thread_id()),
      poller_(Poller::new_default_poller(this)),
      timer_queue_(std::make_unique<TimerQueue>(this)) {
  sockets::create_wakeup_pair(&wakeup_recv_, &wakeup_send_);
  wakeup_channel_ = std::make_unique<Channel>(this, wakeup_recv_);
  wakeup_channel_->set_read_callback([this](ReceiveTime) { handle_wakeup(); });
  wakeup_channel_->enable_reading();

  t_loop_in_this_thread = this;
}

EventLoop::~EventLoop() {
  t_loop_in_this_thread = nullptr;

  if (is_looping()) {
    ::cppkit::log::fatal("EventLoop destroyed while still looping");
  }

  timer_queue_.reset();
  if (wakeup_channel_) {
    wakeup_channel_->disable_all();
    wakeup_channel_->remove();
  }
  sockets::close(wakeup_recv_);
  sockets::close(wakeup_send_);
}

void EventLoop::loop() {
  assert_in_loop_thread();
  if (is_looping()) {
    ::cppkit::log::fatal("EventLoop::loop() called while already looping");
  }

  looping_.store(true, std::memory_order_release);
  ::cppkit::log::info("EventLoop {} started", static_cast<const void*>(this));

  std::vector<Channel*> active_channels;
  while (!quit_.load(std::memory_order_acquire)) {
    active_channels.clear();
    const int timeout_ms = timer_queue_->next_timeout_ms(10000);
    poller_->poll(timeout_ms, &active_channels);

    const auto receive_time = std::chrono::system_clock::now();
    for (Channel* channel : active_channels) {
      channel->handle_event(receive_time);
    }
    do_pending_functors();
    timer_queue_->handle_expired();
  }

  looping_.store(false, std::memory_order_release);
  ::cppkit::log::info("EventLoop {} stopped", static_cast<const void*>(this));
}

void EventLoop::quit() {
  quit_.store(true, std::memory_order_release);
  if (!is_in_loop_thread()) {
    wakeup();
  }
}

void EventLoop::run_in_loop(Functor callback) {
  if (is_in_loop_thread()) {
    callback();
  } else {
    queue_in_loop(std::move(callback));
  }
}

void EventLoop::queue_in_loop(Functor callback) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_functors_.push_back(std::move(callback));
  }

  if (!is_in_loop_thread() || calling_pending_functors_) {
    wakeup();
  }
}

bool EventLoop::is_in_loop_thread() const noexcept {
  return thread_id_ == std::this_thread::get_id();
}

std::size_t EventLoop::pending_task_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return pending_functors_.size();
}

void EventLoop::assert_in_loop_thread() const {
  if (!is_in_loop_thread()) {
    ::cppkit::log::fatal("EventLoop {} was created in thread {}, current thread is {}",
                         static_cast<const void*>(this),
                         std::hash<std::thread::id>{}(thread_id_),
                         std::hash<std::thread::id>{}(std::this_thread::get_id()));
  }
}

void EventLoop::wakeup() {
  const uint64_t one = 1;
  const io_size n = sockets::write(wakeup_send_, &one, sizeof(one));
  if (n != static_cast<io_size>(sizeof(one))) {
    const int error = sockets::last_error();
    if (!sockets::is_would_block(error)) {
      ::cppkit::log::error("EventLoop::wakeup: {}", sockets::error_message(error));
    }
  }
}

void EventLoop::handle_wakeup() {
  char buffer[64];
  while (true) {
    const io_size n = sockets::receive(wakeup_recv_, buffer, sizeof(buffer));
    if (n > 0) {
      continue;
    }
    if (n == 0) {
      break;
    }
    const int error = sockets::last_error();
    if (sockets::is_would_block(error)) {
      break;
    }
    if (sockets::is_interrupted(error)) {
      continue;
    }
    ::cppkit::log::error("EventLoop::handle_wakeup: {}", sockets::error_message(error));
    break;
  }
}

void EventLoop::do_pending_functors() {
  std::vector<Functor> functors;
  calling_pending_functors_ = true;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    functors.swap(pending_functors_);
  }

  for (Functor& functor : functors) {
    functor();
  }

  calling_pending_functors_ = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!pending_functors_.empty()) {
      wakeup();
    }
  }
}

TimerId EventLoop::run_at(TimePoint when, TimerCallback callback) {
  const uint64_t id = next_timer_id_.fetch_add(1, std::memory_order_relaxed);
  auto add = [this, id, when, callback = std::move(callback)]() mutable {
    timer_queue_->add_timer(id, std::move(callback), when);
  };

  if (is_in_loop_thread()) {
    add();
  } else {
    queue_in_loop(std::move(add));
  }
  return TimerId(this, id);
}

TimerId EventLoop::run_after(std::chrono::milliseconds delay, TimerCallback callback) {
  return run_at(std::chrono::steady_clock::now() + delay, std::move(callback));
}

TimerId EventLoop::run_every(std::chrono::milliseconds interval, TimerCallback callback) {
  if (interval <= std::chrono::milliseconds(0)) {
    throw std::invalid_argument("EventLoop::run_every interval must be positive");
  }

  const uint64_t id = next_timer_id_.fetch_add(1, std::memory_order_relaxed);
  const TimePoint first = std::chrono::steady_clock::now() + interval;
  auto add = [this, id, first, interval, callback = std::move(callback)]() mutable {
    timer_queue_->add_timer(id, std::move(callback), first, interval);
  };

  if (is_in_loop_thread()) {
    add();
  } else {
    queue_in_loop(std::move(add));
  }
  return TimerId(this, id);
}

void EventLoop::cancel_timer(TimerId timer_id) {
  if (!timer_id.valid()) {
    return;
  }
  if (timer_id.loop() != this) {
    throw std::invalid_argument("TimerId belongs to a different EventLoop");
  }

  const uint64_t id = timer_id.id();
  run_in_loop([this, id] { timer_queue_->cancel(id); });
}

void EventLoop::update_channel(Channel* channel) {
  assert_in_loop_thread();
  poller_->update_channel(channel);
}

void EventLoop::remove_channel(Channel* channel) {
  assert_in_loop_thread();
  poller_->remove_channel(channel);
}

bool EventLoop::has_channel(Channel* channel) const {
  return poller_->has_channel(channel);
}

bool EventLoop::post(Functor functor) {
  // Continue accepting work after request_stop(): cancellation callbacks still
  // need to resume waiting coroutines on this loop.
  run_in_loop(std::move(functor));
  return true;
}

coro::TimerHandle EventLoop::schedule_after(std::chrono::milliseconds delay, Functor functor) {
  if (stop_source_.stop_requested()) {
    return coro::TimerHandle();
  }
  const TimerId timer_id = run_after(delay, std::move(functor));
  return coro::TimerHandle([timer_id] { timer_id.cancel(); });
}

bool EventLoop::is_in_runtime_thread() const noexcept {
  return is_in_loop_thread();
}

std::stop_token EventLoop::stop_token() const noexcept {
  return stop_source_.get_token();
}

void EventLoop::request_stop() { (void)stop_source_.request_stop(); }

EventLoop* EventLoop::get_event_loop_of_current_thread() noexcept {
  return t_loop_in_this_thread;
}

}  // namespace cppkit::net