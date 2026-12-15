#include <cppkit/net/TcpConnection.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/SocketsOps.h>

#include <cassert>
#include <system_error>
#include <utility>

namespace cppkit::net {

TcpConnection::TcpConnection(EventLoop* loop, std::string name, Socket socket,
                             const InetAddress& local_address, const InetAddress& peer_address)
    : loop_(loop),
      name_(std::move(name)),
      socket_(std::move(socket)),
      channel_(std::make_unique<Channel>(loop_, socket_.fd())),
      local_address_(local_address),
      peer_address_(peer_address) {
  channel_->set_read_callback([this](ReceiveTime receive_time) { handle_read(receive_time); });
  channel_->set_write_callback([this] { handle_write(); });
  channel_->set_close_callback([this] { handle_close(); });
  channel_->set_error_callback([this] { handle_error(); });

  sockets::set_keep_alive(socket_.fd(), true);
}

TcpConnection::~TcpConnection() {
  cancel_timers();
  if (state_.load() != State::k_disconnected) {
    ::cppkit::log::warn("TcpConnection {} destroyed while not disconnected", name_);
  }
  if (channel_ == nullptr) {
    return;
  }

  // A connection may lose its last reference on any thread. Poller updates are
  // loop-thread-only, so hand the channel back to the loop instead of touching
  // the poller directly.
  if (!loop_->is_in_loop_thread()) {
    if (loop_->is_looping()) {
      auto channel = std::move(channel_);
      loop_->queue_in_loop([channel = std::move(channel)]() mutable {
        if (channel->index() != Channel::k_new) {
          channel->disable_all();
          channel->remove();
        }
      });
    } else {
      // The loop is already stopped; its poller will not be touched again.
      channel_.reset();
    }
    return;
  }

  if (channel_->index() != Channel::k_new) {
    channel_->disable_all();
    channel_->remove();
  }
}

void TcpConnection::set_high_water_mark_callback(HighWaterMarkCallback callback, size_t high_water_mark) {
  high_water_mark_callback_ = std::move(callback);
  high_water_mark_ = high_water_mark;
}

void TcpConnection::set_low_water_mark_callback(LowWaterMarkCallback callback,
                                                size_t low_water_mark) {
  low_water_mark_callback_ = std::move(callback);
  low_water_mark_ = low_water_mark;
}

void TcpConnection::set_timeouts(std::chrono::milliseconds read_timeout,
                                 std::chrono::milliseconds idle_timeout,
                                 std::chrono::milliseconds write_timeout) {
  read_timeout_ = read_timeout;
  idle_timeout_ = idle_timeout;
  write_timeout_ = write_timeout;

  if (state_.load() != State::k_connected) {
    return;
  }

  refresh_idle_timer();
  if (input_buffer_.readable_bytes() > 0) {
    arm_read_timer();
  } else {
    read_timer_.cancel();
    read_timer_ = TimerId();
  }
  if (output_buffer_.readable_bytes() > 0 && !write_timer_.valid()) {
    arm_write_timer();
  } else if (output_buffer_.readable_bytes() == 0) {
    write_timer_.cancel();
    write_timer_ = TimerId();
  }
}

void TcpConnection::connect_established() {
  loop_->assert_in_loop_thread();
  if (state_.load() != State::k_connecting) {
    return;
  }

  state_.store(State::k_connected);
  channel_->tie(shared_from_this());
  channel_->enable_reading();
  refresh_idle_timer();

  if (connection_callback_) {
    try {
      connection_callback_(shared_from_this());
    } catch (...) {
      report_error(from_exception(std::current_exception()));
      force_close();
    }
  }
}

void TcpConnection::connect_destroyed() {
  loop_->assert_in_loop_thread();
  cancel_timers();
  if (state_.load() == State::k_connected || state_.load() == State::k_disconnecting) {
    state_.store(State::k_disconnected);
    channel_->disable_all();
    if (connection_callback_) {
      try {
        connection_callback_(shared_from_this());
      } catch (...) {
        report_error(from_exception(std::current_exception()));
      }
    }
  }
  if (channel_->index() != Channel::k_new) {
    channel_->remove();
  }
}

void TcpConnection::handle_read(ReceiveTime receive_time) {
  if (state_.load() != State::k_connected && state_.load() != State::k_disconnecting) {
    return;
  }

  int saved_error = 0;
  const bool input_was_empty = input_buffer_.readable_bytes() == 0;
  const io_size n = filter_ != nullptr
                        ? raw_buffer_.read_fd(channel_->fd(), &saved_error)
                        : input_buffer_.read_fd(channel_->fd(), &saved_error);
  if (n > 0) {
    bytes_read_.fetch_add(static_cast<std::uint64_t>(n), std::memory_order_relaxed);
    notify_data(static_cast<std::uint64_t>(n), 0);
    refresh_idle_timer();
    if (input_was_empty) {
      arm_read_timer();
    }
    bool peer_closed = false;
    if (filter_ != nullptr) {
      const std::string wire = raw_buffer_.retrieve_all_as_string();
      std::string plaintext;
      std::string reply;
      Status status = filter_->on_read(wire, plaintext, reply);
      if (!status) {
        report_error(status.error());
        force_close();
        return;
      }
      if (!reply.empty()) {
        status = send_raw_in_loop(reply);
        if (!status) {
          return;
        }
      }
      if (!plaintext.empty()) {
        input_buffer_.append(plaintext);
      }
      peer_closed = filter_->peer_closed();
    }
    if (message_callback_ && input_buffer_.readable_bytes() > 0) {
      try {
        message_callback_(shared_from_this(), &input_buffer_, receive_time);
      } catch (...) {
        report_error(from_exception(std::current_exception()));
        force_close();
        return;
      }
    }
    if (input_buffer_.readable_bytes() == 0) {
      read_timer_.cancel();
      read_timer_ = TimerId();
    }
    if (peer_closed) {
      handle_close();
    }
  } else if (n == 0) {
    handle_close();
  } else {
    if (!sockets::is_would_block(saved_error) && !sockets::is_interrupted(saved_error)) {
      report_error(Error(sockets::make_error_code(saved_error), name_));
      handle_close();
    }
  }
}

void TcpConnection::handle_write() {
  if (!channel_->is_writing()) {
    return;
  }

  const io_size n =
      sockets::write(channel_->fd(), output_buffer_.peek(), output_buffer_.readable_bytes());
  if (n > 0) {
    bytes_written_.fetch_add(static_cast<std::uint64_t>(n), std::memory_order_relaxed);
    notify_data(0, static_cast<std::uint64_t>(n));
    const size_t previous_size = output_buffer_.readable_bytes();
    output_buffer_.retrieve(static_cast<size_t>(n));
    refresh_idle_timer();
    maybe_trigger_low_water_mark(previous_size);

    if (output_buffer_.readable_bytes() == 0) {
      write_timer_.cancel();
      write_timer_ = TimerId();
      channel_->disable_writing();
      if (write_complete_callback_) {
        auto self = shared_from_this();
        loop_->queue_in_loop([self] {
          if (self->write_complete_callback_) {
            try {
              self->write_complete_callback_(self);
            } catch (...) {
              self->report_error(from_exception(std::current_exception()));
              self->force_close();
            }
          }
        });
      }
      if (state_.load() == State::k_disconnecting) {
        shutdown_in_loop();
      }
    }
  } else if (n < 0) {
    const int error = sockets::last_error();
    if (!sockets::is_would_block(error) && !sockets::is_interrupted(error)) {
      report_error(Error(sockets::make_error_code(error), name_));
    }
  }
}

void TcpConnection::handle_close() {
  if (state_.load() == State::k_disconnected) {
    return;
  }
  if (state_.load() != State::k_connected && state_.load() != State::k_disconnecting) {
    return;
  }

  state_.store(State::k_disconnected);
  channel_->disable_all();
  cancel_timers();

  TcpConnectionPtr guard = shared_from_this();
  if (connection_callback_) {
    try {
      connection_callback_(guard);
    } catch (...) {
      report_error(from_exception(std::current_exception()));
    }
  }
  if (close_callback_) {
    try {
      close_callback_(guard);
    } catch (...) {
      report_error(from_exception(std::current_exception()));
    }
  }
}

void TcpConnection::handle_error() {
  int error = 0;
  socklen_t length = static_cast<socklen_t>(sizeof(error));
  if (::getsockopt(channel_->fd(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                   &length) < 0) {
    report_error(Error(sockets::make_error_code(sockets::last_error()), name_));
    handle_close();
    return;
  }

  if (error != 0) {
    report_error(Error(sockets::make_error_code(error), name_));
  }
  handle_close();
}

Status TcpConnection::send(std::string_view message) {
  if (message.empty()) {
    return cppkit::ok();
  }
  if (state_.load() != State::k_connected) {
    return cppkit::fail(cppkit::errc::k_closed, name_);
  }

  if (loop_->is_in_loop_thread()) {
    return send_in_loop(message);
  }

  auto self = shared_from_this();
  std::string copy(message);
  loop_->queue_in_loop(
      [self, copy = std::move(copy)]() mutable { (void)self->send_in_loop(copy); });
  return cppkit::ok();
}

Status TcpConnection::send(const void* data, size_t len) {
  if (len == 0) {
    return cppkit::ok();
  }
  if (data == nullptr) {
    return cppkit::fail(cppkit::errc::k_invalid_state, name_ + ": null send buffer");
  }
  return send(std::string_view(static_cast<const char*>(data), len));
}

Status TcpConnection::send(Buffer* buffer) {
  if (buffer == nullptr || buffer->readable_bytes() == 0) {
    return cppkit::ok();
  }
  if (state_.load() != State::k_connected) {
    return cppkit::fail(cppkit::errc::k_closed, name_);
  }

  if (loop_->is_in_loop_thread()) {
    const Status status = send_in_loop(buffer->view());
    if (status) {
      buffer->retrieve_all();
    }
    return status;
  }

  return send(buffer->retrieve_all_as_string());
}

Status TcpConnection::send_in_loop(std::string_view message) {
  if (state_.load() == State::k_disconnected) {
    return cppkit::fail(cppkit::errc::k_closed, name_);
  }
  if (filter_ == nullptr) {
    return send_raw_in_loop(message);
  }

  std::string wire;
  const Status status = filter_->on_write(message, wire);
  if (!status) {
    report_error(status.error());
    force_close();
    return status;
  }
  return send_raw_in_loop(wire);
}

Status TcpConnection::send_raw_in_loop(std::string_view message) {
  if (state_.load() == State::k_disconnected) {
    return cppkit::fail(cppkit::errc::k_closed, name_);
  }

  io_size written = 0;
  size_t remaining = message.size();

  if (!channel_->is_writing() && output_buffer_.readable_bytes() == 0) {
    written = sockets::write(channel_->fd(), message.data(), message.size());
    if (written >= 0) {
      remaining = message.size() - static_cast<size_t>(written);
      if (written > 0) {
        bytes_written_.fetch_add(static_cast<std::uint64_t>(written),
                                 std::memory_order_relaxed);
        notify_data(0, static_cast<std::uint64_t>(written));
        refresh_idle_timer();
      }
      if (remaining == 0 && write_complete_callback_) {
        auto self = shared_from_this();
        loop_->queue_in_loop([self] {
          if (self->write_complete_callback_) {
            try {
              self->write_complete_callback_(self);
            } catch (...) {
              self->report_error(from_exception(std::current_exception()));
              self->force_close();
            }
          }
        });
      }
    } else {
      written = 0;
      const int error = sockets::last_error();
      if (!sockets::is_would_block(error) && !sockets::is_interrupted(error)) {
        report_error(Error(sockets::make_error_code(error), name_));
        force_close();
        return cppkit::fail(sockets::make_error_code(error), name_);
      }
    }
  }

  if (remaining > 0) {
    const size_t old_length = output_buffer_.readable_bytes();
    if (max_output_buffer_size_ > 0 && old_length + remaining > max_output_buffer_size_) {
      report_error(Error(cppkit::make_error_code(cppkit::errc::k_overflow), name_));
      force_close();
      return cppkit::fail(cppkit::errc::k_overflow, name_);
    }

    if (old_length + remaining >= high_water_mark_ && old_length < high_water_mark_ &&
        high_water_mark_callback_) {
      const size_t total_length = old_length + remaining;
      auto self = shared_from_this();
      loop_->queue_in_loop([self, total_length] {
        if (self->high_water_mark_callback_) {
          try {
            self->high_water_mark_callback_(self, total_length);
          } catch (...) {
            self->report_error(from_exception(std::current_exception()));
            self->force_close();
          }
        }
      });
    }
    output_buffer_.append(message.data() + written, remaining);
    if (!write_timer_.valid()) {
      arm_write_timer();
    }
    if (!channel_->is_writing()) {
      channel_->enable_writing();
    }
  }

  return cppkit::ok();
}

void TcpConnection::report_error(Error error) noexcept {
  if (error_callback_) {
    try {
      error_callback_(error);
    } catch (...) {
    }
    return;
  }

  try {
    ::cppkit::log::error("TcpConnection {}: {}", name_, error.message());
  } catch (...) {
  }
}

void TcpConnection::shutdown() {
  if (state_.load() != State::k_connected) {
    return;
  }
  state_.store(State::k_disconnecting);

  if (loop_->is_in_loop_thread()) {
    shutdown_in_loop();
  } else {
    auto self = shared_from_this();
    loop_->queue_in_loop([self] { self->shutdown_in_loop(); });
  }
}

void TcpConnection::shutdown_in_loop() {
  if (state_.load() != State::k_disconnecting) {
    return;
  }
  if (channel_->is_writing()) {
    return;
  }
  if (filter_ != nullptr) {
    std::string wire;
    Status status = filter_->on_shutdown(wire);
    if (!status) {
      report_error(status.error());
      force_close_in_loop();
      return;
    }
    if (!wire.empty()) {
      status = send_raw_in_loop(wire);
      if (!status) {
        return;
      }
      if (channel_->is_writing() || output_buffer_.readable_bytes() > 0) {
        return;
      }
    }
  }
  try {
    socket_.shutdown_write();
  } catch (const std::system_error&) {
    // Best-effort: the peer may already have reset or aborted the connection.
    // Throwing here would escape an I/O callback and terminate the process.
  }
}

void TcpConnection::force_close() {
  if (state_.load() == State::k_disconnected) {
    return;
  }

  if (loop_->is_in_loop_thread()) {
    force_close_in_loop();
  } else {
    auto self = shared_from_this();
    loop_->queue_in_loop([self] { self->force_close_in_loop(); });
  }
}

void TcpConnection::force_close_in_loop() {
  loop_->assert_in_loop_thread();
  if (state_.load() == State::k_disconnected) {
    return;
  }

  state_.store(State::k_disconnected);
  channel_->disable_all();
  cancel_timers();

  TcpConnectionPtr guard = shared_from_this();
  if (connection_callback_) {
    try {
      connection_callback_(guard);
    } catch (...) {
      report_error(from_exception(std::current_exception()));
    }
  }
  if (close_callback_) {
    try {
      close_callback_(guard);
    } catch (...) {
      report_error(from_exception(std::current_exception()));
    }
  }
}

void TcpConnection::refresh_idle_timer() {
  idle_timer_.cancel();
  idle_timer_ = TimerId();
  if (idle_timeout_.count() <= 0 || state_.load() != State::k_connected) {
    return;
  }

  std::weak_ptr<TcpConnection> weak = weak_from_this();
  idle_timer_ = loop_->run_after(idle_timeout_, [weak] {
    if (auto self = weak.lock()) {
      self->handle_idle_timeout();
    }
  });
}

void TcpConnection::arm_read_timer() {
  read_timer_.cancel();
  read_timer_ = TimerId();
  if (read_timeout_.count() <= 0) {
    return;
  }

  const State state = state_.load();
  if (state != State::k_connected && state != State::k_disconnecting) {
    return;
  }

  std::weak_ptr<TcpConnection> weak = weak_from_this();
  read_timer_ = loop_->run_after(read_timeout_, [weak] {
    if (auto self = weak.lock()) {
      self->handle_read_timeout();
    }
  });
}

void TcpConnection::arm_write_timer() {
  write_timer_.cancel();
  write_timer_ = TimerId();
  if (write_timeout_.count() <= 0) {
    return;
  }

  const State state = state_.load();
  if (state != State::k_connected && state != State::k_disconnecting) {
    return;
  }

  std::weak_ptr<TcpConnection> weak = weak_from_this();
  write_timer_ = loop_->run_after(write_timeout_, [weak] {
    if (auto self = weak.lock()) {
      self->handle_write_timeout();
    }
  });
}

void TcpConnection::cancel_timers() {
  idle_timer_.cancel();
  read_timer_.cancel();
  write_timer_.cancel();
  idle_timer_ = TimerId();
  read_timer_ = TimerId();
  write_timer_ = TimerId();
}

void TcpConnection::maybe_trigger_low_water_mark(size_t previous_size) {
  if (low_water_mark_ == 0 || !low_water_mark_callback_) {
    return;
  }

  const size_t current_size = output_buffer_.readable_bytes();
  if (previous_size < low_water_mark_ || current_size >= low_water_mark_) {
    return;
  }

  auto self = shared_from_this();
  loop_->queue_in_loop([self, current_size] {
    if (self->low_water_mark_callback_) {
      self->low_water_mark_callback_(self, current_size);
    }
  });
}

void TcpConnection::handle_idle_timeout() {
  if (state_.load() != State::k_connected) {
    return;
  }
  ::cppkit::log::warn("TcpConnection {} idle timeout after {}ms", name_, idle_timeout_.count());
  force_close();
}

void TcpConnection::handle_read_timeout() {
  const State state = state_.load();
  if (state != State::k_connected && state != State::k_disconnecting) {
    return;
  }
  if (input_buffer_.readable_bytes() == 0) {
    return;
  }
  ::cppkit::log::warn("TcpConnection {} read timeout after {}ms", name_, read_timeout_.count());
  force_close();
}

void TcpConnection::handle_write_timeout() {
  const State state = state_.load();
  if (state != State::k_connected && state != State::k_disconnecting) {
    return;
  }
  if (output_buffer_.readable_bytes() == 0) {
    return;
  }
  ::cppkit::log::warn("TcpConnection {} write timeout after {}ms", name_, write_timeout_.count());
  force_close();
}

void TcpConnection::notify_data(std::uint64_t read_bytes,
                                std::uint64_t written_bytes) noexcept {
  if (!data_observer_) {
    return;
  }
  try {
    data_observer_(read_bytes, written_bytes);
  } catch (...) {
  }
}

void TcpConnection::set_tcp_no_delay(bool on) {
  sockets::set_tcp_no_delay(socket_.fd(), on);
}

}  // namespace cppkit::net