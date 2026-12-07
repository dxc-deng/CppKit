#include <cppkit/net/TcpConnection.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/SocketsOps.h>

#include <cassert>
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
  if (state_.load() != State::k_disconnected) {
    ::cppkit::log::warn("TcpConnection {} destroyed while not disconnected", name_);
  }
  if (channel_ != nullptr && channel_->index() != Channel::k_new) {
    channel_->disable_all();
    channel_->remove();
  }
}

void TcpConnection::set_high_water_mark_callback(HighWaterMarkCallback callback, size_t high_water_mark) {
  high_water_mark_callback_ = std::move(callback);
  high_water_mark_ = high_water_mark;
}

void TcpConnection::connect_established() {
  loop_->assert_in_loop_thread();
  if (state_.load() != State::k_connecting) {
    return;
  }

  state_.store(State::k_connected);
  channel_->tie(shared_from_this());
  channel_->enable_reading();

  if (connection_callback_) {
    connection_callback_(shared_from_this());
  }
}

void TcpConnection::connect_destroyed() {
  loop_->assert_in_loop_thread();
  if (state_.load() == State::k_connected || state_.load() == State::k_disconnecting) {
    state_.store(State::k_disconnected);
    channel_->disable_all();
    if (connection_callback_) {
      connection_callback_(shared_from_this());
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
  const io_size n = input_buffer_.read_fd(channel_->fd(), &saved_error);
  if (n > 0) {
    if (message_callback_) {
      message_callback_(shared_from_this(), &input_buffer_, receive_time);
    }
  } else if (n == 0) {
    handle_close();
  } else {
    if (!sockets::is_would_block(saved_error) && !sockets::is_interrupted(saved_error)) {
      ::cppkit::log::error("TcpConnection::handle_read {}: {}", name_,
                           sockets::error_message(saved_error));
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
    output_buffer_.retrieve(static_cast<size_t>(n));
    if (output_buffer_.readable_bytes() == 0) {
      channel_->disable_writing();
      if (write_complete_callback_) {
        auto self = shared_from_this();
        loop_->queue_in_loop([self] {
          if (self->write_complete_callback_) {
            self->write_complete_callback_(self);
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
      ::cppkit::log::error("TcpConnection::handle_write {}: {}", name_,
                           sockets::error_message(error));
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

  TcpConnectionPtr guard = shared_from_this();
  if (connection_callback_) {
    connection_callback_(guard);
  }
  if (close_callback_) {
    close_callback_(guard);
  }
}

void TcpConnection::handle_error() {
  int error = 0;
  socklen_t length = static_cast<socklen_t>(sizeof(error));
  if (::getsockopt(channel_->fd(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                   &length) < 0) {
    ::cppkit::log::error("TcpConnection::handle_error getsockopt {}: {}", name_,
                         sockets::error_message(sockets::last_error()));
    handle_close();
    return;
  }

  if (error != 0) {
    ::cppkit::log::error("TcpConnection::handle_error {}: {}", name_,
                         sockets::error_message(error));
  }
  handle_close();
}

void TcpConnection::send(std::string_view message) {
  if (message.empty() || state_.load() != State::k_connected) {
    return;
  }

  if (loop_->is_in_loop_thread()) {
    send_in_loop(message);
  } else {
    auto self = shared_from_this();
    std::string copy(message);
    loop_->queue_in_loop(
        [self, copy = std::move(copy)]() mutable { self->send_in_loop(copy); });
  }
}

void TcpConnection::send(const void* data, size_t len) {
  if (len == 0) {
    return;
  }
  send(std::string_view(static_cast<const char*>(data), len));
}

void TcpConnection::send(Buffer* buffer) {
  if (buffer == nullptr || buffer->readable_bytes() == 0 ||
      state_.load() != State::k_connected) {
    return;
  }

  if (loop_->is_in_loop_thread()) {
    send_in_loop(buffer->view());
    buffer->retrieve_all();
  } else {
    send(buffer->retrieve_all_as_string());
  }
}

void TcpConnection::send_in_loop(std::string_view message) {
  if (state_.load() == State::k_disconnected) {
    return;
  }

  io_size written = 0;
  size_t remaining = message.size();
  bool fault_error = false;

  if (!channel_->is_writing() && output_buffer_.readable_bytes() == 0) {
    written = sockets::write(channel_->fd(), message.data(), message.size());
    if (written >= 0) {
      remaining = message.size() - static_cast<size_t>(written);
      if (remaining == 0 && write_complete_callback_) {
        auto self = shared_from_this();
        loop_->queue_in_loop([self] {
          if (self->write_complete_callback_) {
            self->write_complete_callback_(self);
          }
        });
      }
    } else {
      written = 0;
      const int error = sockets::last_error();
      if (!sockets::is_would_block(error) && !sockets::is_interrupted(error)) {
        ::cppkit::log::error("TcpConnection::send_in_loop {}: {}", name_,
                             sockets::error_message(error));
        if (sockets::is_connection_reset(error)) {
          fault_error = true;
        }
      }
    }
  }

  if (!fault_error && remaining > 0) {
    const size_t old_length = output_buffer_.readable_bytes();
    if (old_length + remaining >= high_water_mark_ && old_length < high_water_mark_ &&
        high_water_mark_callback_) {
      const size_t total_length = old_length + remaining;
      auto self = shared_from_this();
      loop_->queue_in_loop([self, total_length] {
        if (self->high_water_mark_callback_) {
          self->high_water_mark_callback_(self, total_length);
        }
      });
    }
    output_buffer_.append(message.data() + written, remaining);
    if (!channel_->is_writing()) {
      channel_->enable_writing();
    }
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
  if (!channel_->is_writing()) {
    socket_.shutdown_write();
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

  TcpConnectionPtr guard = shared_from_this();
  if (connection_callback_) {
    connection_callback_(guard);
  }
  if (close_callback_) {
    close_callback_(guard);
  }
}

void TcpConnection::set_tcp_no_delay(bool on) {
  sockets::set_tcp_no_delay(socket_.fd(), on);
}

}  // namespace cppkit::net