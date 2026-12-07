#include <cppkit/net/CoroConnection.h>

#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TcpConnection.h>

#include <stdexcept>
#include <utility>

namespace cppkit::net {

CoroConnection::CoroConnection(net::TcpConnectionPtr connection)
    : connection_(std::move(connection)), loop_stop_token_(connection_->get_loop()->stop_token()) {}

CoroConnection::Ptr CoroConnection::create(net::TcpConnectionPtr connection) {
  return Ptr(new CoroConnection(std::move(connection)));
}

Task<size_t> CoroConnection::read(net::Buffer& buffer, std::stop_token token) {
  return read_impl(shared_from_this(), buffer, token);
}

Task<void> CoroConnection::write(std::string_view data, std::stop_token token) {
  return write_impl(shared_from_this(), std::string(data), token);
}

CoroConnection::ReadAwaiter::ReadAwaiter(CoroConnection* owner, std::stop_token token_value)
    : self(owner),
      token(std::move(token_value)),
      waiter(std::make_shared<coro::detail::Waiter>(*self->connection_->get_loop(), token)),
      stop_tokens(token, self->loop_stop_token_) {}

CoroConnection::ReadAwaiter::~ReadAwaiter() {
  cancel_callback.reset();
  self->remove_read_waiter(waiter);
  waiter->abandon();
}

bool CoroConnection::ReadAwaiter::await_ready() const noexcept {
  if (stop_tokens.token().stop_requested()) {
    waiter->mark_cancelled();
    return true;
  }
  return self->read_buffer_.readable_bytes() > 0 || self->closed_;
}

bool CoroConnection::ReadAwaiter::await_suspend(std::coroutine_handle<> handle) {
  waiter->set_handle(handle);

  {
    std::lock_guard<std::mutex> lock(self->waiter_mutex_);
    if (self->read_buffer_.readable_bytes() > 0 || self->closed_) {
      return false;
    }
    if (self->read_waiter_) {
      throw std::logic_error("CoroConnection supports one pending read");
    }
    self->read_waiter_ = waiter;
  }

  try {
    cancel_callback.emplace(stop_tokens.token(), [this] { self->cancel_read(waiter); });
  } catch (...) {
    self->remove_read_waiter(waiter);
    throw;
  }

  waiter->arm();
  return true;
}

void CoroConnection::ReadAwaiter::await_resume() {
  cancel_callback.reset();
  if (waiter->cancelled()) {
    throw coro::TaskCancelled();
  }
}

CoroConnection::WriteAwaiter::WriteAwaiter(CoroConnection* owner, std::stop_token token_value)
    : self(owner),
      token(std::move(token_value)),
      waiter(std::make_shared<coro::detail::Waiter>(*self->connection_->get_loop(), token)),
      stop_tokens(token, self->loop_stop_token_) {}

CoroConnection::WriteAwaiter::~WriteAwaiter() {
  cancel_callback.reset();
  self->remove_write_waiter(waiter);
  waiter->abandon();
}

bool CoroConnection::WriteAwaiter::await_ready() const noexcept {
  if (stop_tokens.token().stop_requested()) {
    waiter->mark_cancelled();
    return true;
  }
  return self->closed_ || self->connection_->output_buffer_size() == 0;
}

bool CoroConnection::WriteAwaiter::await_suspend(std::coroutine_handle<> handle) {
  waiter->set_handle(handle);

  {
    std::lock_guard<std::mutex> lock(self->waiter_mutex_);
    if (self->closed_ || self->connection_->output_buffer_size() == 0) {
      return false;
    }
    if (self->write_waiter_) {
      throw std::logic_error("CoroConnection supports one pending write");
    }
    self->write_waiter_ = waiter;
  }

  try {
    cancel_callback.emplace(stop_tokens.token(), [this] { self->cancel_write(waiter); });
  } catch (...) {
    self->remove_write_waiter(waiter);
    throw;
  }

  waiter->arm();
  return true;
}

void CoroConnection::WriteAwaiter::await_resume() {
  cancel_callback.reset();
  if (waiter->cancelled()) {
    throw coro::TaskCancelled();
  }
}

Task<size_t> CoroConnection::read_impl(Ptr self, net::Buffer& buffer, std::stop_token token) {
  while (self->read_buffer_.readable_bytes() == 0 && !self->closed_) {
    co_await ReadAwaiter(self.get(), token);
  }

  if (self->read_buffer_.readable_bytes() == 0) {
    co_return 0;
  }

  const size_t bytes = self->read_buffer_.readable_bytes();
  buffer.append(self->read_buffer_.view());
  self->read_buffer_.retrieve_all();
  co_return bytes;
}

Task<void> CoroConnection::write_impl(Ptr self, std::string data, std::stop_token token) {
  if (data.empty()) {
    co_return;
  }
  if (self->closed_ || !self->connection_->connected()) {
    throw std::runtime_error("CoroConnection::write on a closed connection");
  }

  self->connection_->send(data);
  co_await WriteAwaiter(self.get(), token);

  if (self->closed_) {
    throw std::runtime_error("CoroConnection closed while writing");
  }
}

void CoroConnection::send(std::string_view data) {
  if (!closed_) {
    connection_->send(data);
  }
}

void CoroConnection::shutdown() {
  if (!closed_) {
    connection_->shutdown();
  }
}

void CoroConnection::force_close() { connection_->force_close(); }

bool CoroConnection::connected() const { return connection_ && connection_->connected(); }

const std::string& CoroConnection::name() const { return connection_->name(); }

const net::InetAddress& CoroConnection::peer_address() const { return connection_->peer_address(); }

const net::InetAddress& CoroConnection::local_address() const {
  return connection_->local_address();
}

void CoroConnection::cancel_read(const std::shared_ptr<coro::detail::Waiter>& waiter) {
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    if (read_waiter_ != waiter) {
      return;
    }
    read_waiter_.reset();
  }
  waiter->mark_cancelled();
  (void)waiter->request_resume();
}

void CoroConnection::cancel_write(const std::shared_ptr<coro::detail::Waiter>& waiter) {
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    if (write_waiter_ != waiter) {
      return;
    }
    write_waiter_.reset();
  }
  waiter->mark_cancelled();
  (void)waiter->request_resume();
}

void CoroConnection::remove_read_waiter(const std::shared_ptr<coro::detail::Waiter>& waiter) {
  std::lock_guard<std::mutex> lock(waiter_mutex_);
  if (read_waiter_ == waiter) {
    read_waiter_.reset();
  }
}

void CoroConnection::remove_write_waiter(const std::shared_ptr<coro::detail::Waiter>& waiter) {
  std::lock_guard<std::mutex> lock(waiter_mutex_);
  if (write_waiter_ == waiter) {
    write_waiter_.reset();
  }
}

void CoroConnection::on_message(net::Buffer* buffer) {
  auto keep_alive = shared_from_this();
  if (closed_ || buffer == nullptr) {
    return;
  }

  read_buffer_.append(buffer->peek(), buffer->readable_bytes());
  buffer->retrieve_all();

  std::shared_ptr<coro::detail::Waiter> waiter;
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    waiter = std::move(read_waiter_);
  }
  if (waiter) {
    (void)waiter->request_resume();
  }
}

void CoroConnection::on_write_complete() {
  auto keep_alive = shared_from_this();

  // A write_complete callback can be queued before a subsequent send appends
  // more data. Only resume when the output buffer is actually empty.
  if (connection_->output_buffer_size() != 0) {
    return;
  }

  std::shared_ptr<coro::detail::Waiter> waiter;
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    waiter = std::move(write_waiter_);
  }
  if (waiter) {
    (void)waiter->request_resume();
  }
}

void CoroConnection::on_close() {
  auto keep_alive = shared_from_this();
  if (closed_) {
    return;
  }

  closed_ = true;

  std::shared_ptr<coro::detail::Waiter> read_waiter;
  std::shared_ptr<coro::detail::Waiter> write_waiter;
  {
    std::lock_guard<std::mutex> lock(waiter_mutex_);
    read_waiter = std::move(read_waiter_);
    write_waiter = std::move(write_waiter_);
  }
  if (read_waiter) {
    (void)read_waiter->request_resume();
  }
  if (write_waiter) {
    (void)write_waiter->request_resume();
  }
}

}  // namespace cppkit::net
