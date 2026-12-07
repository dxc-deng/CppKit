#include <cppkit/net/CoroServer.h>

#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TcpConnection.h>

#include <stdexcept>
#include <memory>
#include <utility>

namespace cppkit::net {
namespace {

// Keep the type-erased handler alive for the whole coroutine. A lambda
// coroutine's `this` points into the std::function target, so a local copy
// would dangle as soon as on_connection() returns.
cppkit::coro::Task<void> invoke_handler(std::shared_ptr<CoroServer::Handler> handler,
                                        CoroConnection::Ptr connection) {
  co_await (*handler)(std::move(connection));
}

}  // namespace

CoroServer::CoroServer(net::EventLoop* loop, const net::InetAddress& listen_address,
                       std::string name)
    : server_(loop, listen_address, std::move(name)) {
  server_.set_connection_callback(
      [this](const net::TcpConnectionPtr& connection) { on_connection(connection); });
}

void CoroServer::set_thread_num(int num_threads) {
  server_.set_thread_num(num_threads);
}

void CoroServer::set_handler(Handler handler) {
  std::lock_guard<std::mutex> lock(mutex_);
  handler_ = std::move(handler);
}

void CoroServer::start() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!handler_) {
      throw std::logic_error("CoroServer::start requires a handler");
    }
  }
  server_.start();
}

net::InetAddress CoroServer::listen_address() const {
  return server_.listen_address();
}

size_t CoroServer::connection_count() const {
  return server_.connection_count();
}

void CoroServer::on_connection(const net::TcpConnectionPtr& connection) {
  if (connection->connected()) {
    auto wrapper = CoroConnection::create(connection);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      connections_[connection->name()] = wrapper;
    }

    std::weak_ptr<CoroConnection> weak = wrapper;
    connection->set_message_callback(
        [weak](const net::TcpConnectionPtr&, net::Buffer* buffer, ReceiveTime) {
          if (auto alive = weak.lock()) {
            alive->on_message(buffer);
          }
        });
    connection->set_write_complete_callback([weak](const net::TcpConnectionPtr&) {
      if (auto alive = weak.lock()) {
        alive->on_write_complete();
      }
    });

    Handler handler;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      handler = handler_;
    }
    if (!handler) {
      connection->force_close();
      return;
    }

    auto handler_holder = std::make_shared<Handler>(std::move(handler));
    coro::spawn(connection->get_loop(),
                invoke_handler(std::move(handler_holder), std::move(wrapper)));
  } else {
    CoroConnection::Ptr wrapper;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = connections_.find(connection->name());
      if (it != connections_.end()) {
        wrapper = std::move(it->second);
        connections_.erase(it);
      }
    }
    if (wrapper) {
      wrapper->on_close();
    }
  }
}

}  // namespace cppkit::net