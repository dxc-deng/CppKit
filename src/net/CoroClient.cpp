#include <cppkit/net/CoroClient.h>

#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/TcpConnection.h>

#include <stdexcept>
#include <system_error>
#include <utility>

namespace cppkit::net {

CoroClient::CoroClient(net::EventLoop* loop, const net::InetAddress& server_address,
                       std::string name)
    : loop_(loop),
      name_(std::move(name)),
      client_(loop_, server_address, name_) {
  client_.set_connection_callback(
      [this](const net::TcpConnectionPtr& connection) { on_connection(connection); });
  client_.set_message_callback(
      [this](const net::TcpConnectionPtr&, net::Buffer* buffer, ReceiveTime) {
        if (connection_) {
          connection_->on_message(buffer);
        }
      });
  client_.set_write_complete_callback([this](const net::TcpConnectionPtr&) {
    if (connection_) {
      connection_->on_write_complete();
    }
  });
  client_.set_error_handler([this](const Error& error) { on_error(error); });
}

CoroClient::~CoroClient() {
  if (connection_) {
    connection_->on_close();
    connection_.reset();
  }
  client_.disconnect();
}

CoroClient::Ptr CoroClient::create(net::EventLoop* loop, const net::InetAddress& server_address,
                                   std::string name) {
  return Ptr(new CoroClient(loop, server_address, std::move(name)));
}

Task<CoroConnection::Ptr> CoroClient::connect(std::stop_token token) {
  return connect_impl(shared_from_this(), token);
}

CoroClient::ConnectAwaiter::ConnectAwaiter(CoroClient* owner, std::stop_token token_value)
    : self(owner),
      token(std::move(token_value)),
      waiter(std::make_shared<coro::detail::Waiter>(*self->loop_, token)),
      stop_tokens(token, self->loop_->stop_token()) {}

CoroClient::ConnectAwaiter::~ConnectAwaiter() {
  cancel_callback.reset();
  self->remove_connect_waiter(waiter);
  waiter->abandon();
}

bool CoroClient::ConnectAwaiter::await_ready() const noexcept {
  if (stop_tokens.token().stop_requested()) {
    waiter->mark_cancelled();
    return true;
  }
  return self->connection_ != nullptr || static_cast<bool>(self->connect_error_);
}

bool CoroClient::ConnectAwaiter::await_suspend(std::coroutine_handle<> handle) {
  waiter->set_handle(handle);

  {
    std::lock_guard<std::mutex> lock(self->waiter_mutex_);
    if (self->connection_ != nullptr || static_cast<bool>(self->connect_error_)) {
      return false;
    }
    if (self->connect_waiter_) {
      throw std::logic_error("CoroClient supports one pending connect");
    }
    self->connect_waiter_ = waiter;
  }

  try {
    cancel_callback.emplace(stop_tokens.token(), [this] { self->cancel_connect(waiter); });
  } catch (...) {
    self->remove_connect_waiter(waiter);
    throw;
  }

  waiter->arm();
  return true;
}

void CoroClient::ConnectAwaiter::await_resume() {
  cancel_callback.reset();
  if (waiter->cancelled()) {
    throw coro::TaskCancelled();
  }
}

Task<CoroConnection::Ptr> CoroClient::connect_impl(Ptr self, std::stop_token token) {
  if (self->connection_ && self->connection_->connected()) {
    co_return self->connection_;
  }
  if (self->connecting_) {
    throw std::runtime_error("CoroClient::connect already in progress");
  }

  self->connecting_ = true;
  self->connect_error_.clear();
  self->client_.connect();

  try {
    co_await ConnectAwaiter(self.get(), token);
  } catch (...) {
    self->connecting_ = false;
    throw;
  }
  self->connecting_ = false;

  if (self->connect_error_) {
    throw std::system_error(self->connect_error_, "CoroClient::connect");
  }
  if (!self->connection_) {
    throw std::runtime_error("CoroClient::connect failed without a connection");
  }
  co_return self->connection_;
}

void CoroClient::disconnect() {
  std::shared_ptr<coro::detail::Waiter> waiter;
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    if (connecting_ && connect_waiter_) {
      connect_error_ = std::make_error_code(std::errc::operation_canceled);
      waiter = std::move(connect_waiter_);
      connect_waiter_.reset();
    }
  }
  if (waiter) {
    (void)waiter->request_resume();
  }
  client_.disconnect();
}

bool CoroClient::connected() const {
  // connected_ is updated on the client loop; do not touch connection_ from
  // arbitrary threads because the wrapper/TcpConnection may be reset there.
  return connected_.load(std::memory_order_acquire);
}

void CoroClient::set_retry_delay(std::chrono::milliseconds delay) {
  client_.set_retry_delay(delay);
}

void CoroClient::set_max_retries(int max_retries) {
  client_.set_max_retries(max_retries);
}

void CoroClient::cancel_connect(const std::shared_ptr<coro::detail::Waiter>& waiter) {
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    if (connect_waiter_ != waiter) {
      return;
    }
    connect_waiter_.reset();
    connect_error_ = std::make_error_code(std::errc::operation_canceled);
  }

  waiter->mark_cancelled();
  (void)waiter->request_resume();

  // Cancel the in-flight TCP connect on the client loop.
  auto self = shared_from_this();
  if (loop_->is_in_loop_thread()) {
    self->client_.disconnect();
  } else {
    (void)loop_->post([self] { self->client_.disconnect(); });
  }
}

void CoroClient::remove_connect_waiter(const std::shared_ptr<coro::detail::Waiter>& waiter) {
  std::lock_guard<std::mutex> lock(waiter_mutex_);
  if (connect_waiter_ == waiter) {
    connect_waiter_.reset();
  }
}

void CoroClient::on_connection(const net::TcpConnectionPtr& connection) {
  if (connection->connected()) {
    connection_ = CoroConnection::create(connection);
    connected_.store(true, std::memory_order_release);

    std::shared_ptr<coro::detail::Waiter> waiter;
    {
      std::lock_guard<std::mutex> lock(waiter_mutex_);
      waiter = std::move(connect_waiter_);
    }
    if (waiter) {
      (void)waiter->request_resume();
    }
    return;
  }

  connected_.store(false, std::memory_order_release);
  if (connection_) {
    connection_->on_close();
    connection_.reset();
  }

  std::shared_ptr<coro::detail::Waiter> waiter;
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    connect_error_ = sockets::make_error_code(sockets::connection_reset_error());
    waiter = std::move(connect_waiter_);
  }
  if (waiter) {
    (void)waiter->request_resume();
  }
}

void CoroClient::on_error(const Error& error) {
  std::shared_ptr<coro::detail::Waiter> waiter;
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    connect_error_ = error.code();
    waiter = std::move(connect_waiter_);
  }
  if (waiter) {
    (void)waiter->request_resume();
  }
}

}  // namespace cppkit::net
