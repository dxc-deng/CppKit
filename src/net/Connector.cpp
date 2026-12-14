#include <cppkit/net/Connector.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/SocketsOps.h>

#include <system_error>
#include <utility>

namespace cppkit::net {

Connector::Connector(EventLoop* loop, const InetAddress& server_address)
    : loop_(loop), server_address_(server_address) {}

Connector::~Connector() {
  if (channel_ == nullptr) {
    return;
  }

  if (!loop_->is_in_loop_thread()) {
    if (loop_->is_looping()) {
      auto channel = std::move(channel_);
      loop_->queue_in_loop([channel = std::move(channel)] {
        if (channel->index() != Channel::k_new) {
          channel->disable_all();
          channel->remove();
        }
      });
    } else {
      channel_.reset();
    }
    return;
  }

  if (channel_->index() != Channel::k_new) {
    channel_->disable_all();
    channel_->remove();
  }
}

void Connector::start() {
  connect_.store(true);
  auto self = shared_from_this();
  loop_->run_in_loop([self] { self->start_in_loop(); });
}

void Connector::stop() {
  connect_.store(false);
  auto self = shared_from_this();
  loop_->run_in_loop([self] { self->stop_in_loop(); });
}

void Connector::start_in_loop() {
  loop_->assert_in_loop_thread();
  if (!connect_.load() || state_ != State::k_disconnected) {
    return;
  }
  retries_ = 0;
  connect();
}

void Connector::stop_in_loop() {
  loop_->assert_in_loop_thread();
  retry_timer_.cancel();
  remove_and_reset_channel();
  socket_.reset();
  state_ = State::k_disconnected;
}

void Connector::connect() {
  loop_->assert_in_loop_thread();
  if (!connect_.load() || state_ != State::k_disconnected) {
    return;
  }

  auto socket = std::make_unique<Socket>(sockets::create_nonblocking(server_address_.family()));
  const int rc = sockets::connect(socket->fd(), server_address_);
  const int saved_error = sockets::last_error();
  if (rc == 0) {
    state_ = State::k_connected;
    const InetAddress local_address = sockets::get_local_addr(socket->fd());
    NewConnectionCallback callback = new_connection_callback_;
    if (callback) {
      callback(std::move(*socket), local_address, server_address_);
    }
    return;
  }

  if (sockets::is_in_progress(saved_error)) {
    state_ = State::k_connecting;
    socket_ = std::move(socket);
    channel_ = std::make_shared<Channel>(loop_, socket_->fd());
    channel_->tie(shared_from_this());
    channel_->set_write_callback([this] { handle_write(); });
    channel_->set_error_callback([this] { handle_error(); });
    channel_->enable_writing();
    return;
  }

  retry(saved_error);
}

void Connector::handle_write() {
  loop_->assert_in_loop_thread();
  if (state_ != State::k_connecting) {
    return;
  }

  int error = 0;
  socklen_t length = static_cast<socklen_t>(sizeof(error));
  if (::getsockopt(socket_->fd(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                   &length) < 0) {
    error = sockets::last_error();
  }

  if (error != 0) {
    retry(error);
    return;
  }

  state_ = State::k_connected;
  const InetAddress local_address = sockets::get_local_addr(socket_->fd());
  NewConnectionCallback callback = new_connection_callback_;

  Socket connected_socket = std::move(*socket_);
  socket_.reset();
  remove_and_reset_channel();

  if (callback) {
    callback(std::move(connected_socket), local_address, server_address_);
  }
}

void Connector::handle_error() {
  loop_->assert_in_loop_thread();
  if (state_ != State::k_connecting) {
    return;
  }

  int error = 0;
  socklen_t length = static_cast<socklen_t>(sizeof(error));
  if (::getsockopt(socket_->fd(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                   &length) < 0) {
    error = sockets::last_error();
  }

  if (error == 0) {
    handle_write();
  } else {
    retry(error);
  }
}

void Connector::retry(int error) {
  loop_->assert_in_loop_thread();

  state_ = State::k_disconnected;
  remove_and_reset_channel();
  socket_.reset();

  if (!connect_.load()) {
    return;
  }

  if (max_retries_ >= 0 && retries_ >= max_retries_) {
    ::cppkit::log::warn("Connector failed to connect to {} after {} retries: {}",
                        server_address_.to_ip_port(), retries_,
                        sockets::error_message(error));
    if (error_callback_) {
      error_callback_(Error(sockets::make_error_code(error),
                            "connect to " + server_address_.to_ip_port()));
    }
    return;
  }

  ++retries_;
  ::cppkit::log::debug("Connector retry {}/{} for {}", retries_, max_retries_,
                       server_address_.to_ip_port());

  auto self = shared_from_this();
  retry_timer_ = loop_->run_after(retry_delay_, [self] { self->connect(); });
}

void Connector::remove_and_reset_channel() {
  if (channel_ != nullptr) {
    channel_->disable_all();
    channel_->remove();

    // The channel may currently be dispatching an event (handle_write or
    // handle_error). Keep it alive until the current loop iteration finishes.
    std::shared_ptr<Channel> old_channel = std::move(channel_);
    loop_->queue_in_loop([old_channel] {});
  }
}

}  // namespace cppkit::net