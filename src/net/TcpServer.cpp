#include <cppkit/net/TcpServer.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Acceptor.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThreadPool.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/SocketsOps.h>

#include <cassert>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace cppkit::net {

TcpServer::TcpServer(EventLoop* loop, const InetAddress& listen_address, std::string name,
                     Option option)
    : TcpServer(loop, listen_address, std::move(name),
                Options{0, option == k_reuse_port, SOMAXCONN}) {}

TcpServer::TcpServer(EventLoop* loop, const InetAddress& listen_address, std::string name,
                     Options options)
    : loop_(loop),
      name_(std::move(name)),
      options_(std::move(options)),
      acceptor_(std::make_unique<Acceptor>(loop_, listen_address, options_.reuse_port,
                                           options_.backlog)),
      thread_pool_(std::make_shared<EventLoopThreadPool>(loop_, name_)) {
  thread_pool_->set_thread_num(options_.thread_num);
  acceptor_->set_new_connection_callback(
      [this](socket_t sockfd, const InetAddress& peer_address) {
        new_connection(sockfd, peer_address);
      });
}

TcpServer::~TcpServer() {
  try {
    stop();
  } catch (...) {
  }

  if (!connections_.empty()) {
    ::cppkit::log::warn("TcpServer {} destroyed with {} live connection(s)", name_,
                        connections_.size());
  }
  acceptor_.reset();
  thread_pool_.reset();
}

void TcpServer::set_thread_num(int num_threads) {
  assert(!started_.load());
  thread_pool_->set_thread_num(num_threads);
}

Status TcpServer::start() {
  if (stopped_.load()) {
    return cppkit::fail(cppkit::errc::k_shutdown, name_ + " is stopped");
  }
  if (stopping_.load()) {
    return cppkit::fail(cppkit::errc::k_shutdown, name_ + " is stopping");
  }
  if (started_.exchange(true)) {
    return cppkit::fail(cppkit::errc::k_invalid_state, name_ + " is already started");
  }

  try {
    thread_pool_->start(thread_init_callback_);
    loop_->run_in_loop([this] { acceptor_->listen(); });
  } catch (...) {
    started_.store(false);
    return std::unexpected(cppkit::from_exception(std::current_exception()));
  }
  return cppkit::ok();
}

void TcpServer::stop() {
  if (stopped_.load()) {
    return;
  }
  if (stopping_.exchange(true)) {
    std::unique_lock<std::mutex> lock(stop_mutex_);
    stop_cv_.wait(lock, [this] { return stopped_.load() || !stopping_.load(); });
    return;
  }

  try {
    if (!loop_->is_in_loop_thread() && !loop_->is_looping()) {
      throw std::logic_error(
          "TcpServer::stop requires its loop thread or a running EventLoop");
    }

    std::vector<TcpConnectionPtr> connections;
    const auto collect = [this, &connections] {
      acceptor_->stop();
      connections.reserve(connections_.size());
      for (auto& entry : connections_) {
        connections.push_back(std::move(entry.second));
      }
      connections_.clear();
      connection_count_.store(0, std::memory_order_relaxed);
      closed_connections_.fetch_add(connections.size(), std::memory_order_relaxed);
    };

    if (loop_->is_in_loop_thread()) {
      collect();
    } else {
      std::promise<void> collected;
      auto future = collected.get_future();
      loop_->run_in_loop([&collect, &collected] {
        collect();
        collected.set_value();
      });
      future.wait();
    }

    if (!connections.empty()) {
      std::mutex wait_mutex;
      std::condition_variable wait_cv;
      std::size_t remaining = connections.size();

      for (const auto& connection : connections) {
        auto close = [connection, &wait_mutex, &wait_cv, &remaining] {
          try {
            connection->connect_destroyed();
          } catch (...) {
          }
          {
            std::lock_guard<std::mutex> lock(wait_mutex);
            --remaining;
            // Notify while holding the lock: the waiter may destroy this
            // condition variable as soon as the predicate becomes true.
            wait_cv.notify_all();
          }
        };

        EventLoop* io_loop = connection->get_loop();
        if (io_loop == loop_ && loop_->is_in_loop_thread()) {
          close();
        } else {
          io_loop->queue_in_loop(std::move(close));
        }
      }

      std::unique_lock<std::mutex> lock(wait_mutex);
      wait_cv.wait(lock, [&remaining] { return remaining == 0; });
      connections.clear();
    }

    thread_pool_->stop();
    started_.store(false);
    stopped_.store(true);
    stopping_.store(false);
    stop_cv_.notify_all();
  } catch (...) {
    stopping_.store(false);
    stop_cv_.notify_all();
    throw;
  }
}

void TcpServer::stop_graceful(std::chrono::milliseconds timeout) {
  if (stopped_.load()) {
    return;
  }
  if (!started_.load() || loop_->is_in_loop_thread() || !loop_->is_looping()) {
    stop();
    return;
  }

  std::promise<void> accept_stopped;
  auto accept_stopped_future = accept_stopped.get_future();
  loop_->run_in_loop([this, &accept_stopped] {
    acceptor_->stop();
    accept_stopped.set_value();
  });
  accept_stopped_future.wait();

  const auto deadline = timeout.count() <= 0
                            ? std::chrono::steady_clock::time_point::max()
                            : std::chrono::steady_clock::now() + timeout;
  while (connection_count_.load(std::memory_order_relaxed) > 0 &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  stop();
}

InetAddress TcpServer::listen_address() const {
  return acceptor_->listen_address();
}

TcpServer::Metrics TcpServer::metrics() const {
  std::size_t pending_tasks = loop_->pending_task_count();
  for (EventLoop* io_loop : thread_pool_->get_all_loops()) {
    if (io_loop != loop_) {
      pending_tasks += io_loop->pending_task_count();
    }
  }

  return Metrics{
      accepted_connections_.load(std::memory_order_relaxed),
      closed_connections_.load(std::memory_order_relaxed),
      connection_count_.load(std::memory_order_relaxed),
      bytes_received_.load(std::memory_order_relaxed),
      bytes_sent_.load(std::memory_order_relaxed),
      pending_tasks,
      rejected_connections_.load(std::memory_order_relaxed),
  };
}

void TcpServer::new_connection(socket_t sockfd, const InetAddress& peer_address) {
  loop_->assert_in_loop_thread();
  if (options_.max_connections > 0 &&
      connection_count_.load(std::memory_order_relaxed) >=
          options_.max_connections) {
    rejected_connections_.fetch_add(1, std::memory_order_relaxed);
    sockets::close(sockfd);
    return;
  }
  EventLoop* io_loop = thread_pool_->get_next_loop();

  const std::string connection_name = name_ + "#" + std::to_string(next_connection_id_++);
  Socket socket(sockfd);
  if (options_.send_buffer_size > 0) {
    sockets::set_send_buffer_size(socket.fd(), options_.send_buffer_size);
  }
  const InetAddress local_address = sockets::get_local_addr(socket.fd());

  auto connection = std::make_shared<TcpConnection>(io_loop, connection_name, std::move(socket),
                                                    local_address, peer_address);
  if (options_.connection_filter_factory) {
    try {
      auto filter = options_.connection_filter_factory();
      if (filter == nullptr) {
        const Error error(cppkit::make_error_code(cppkit::errc::k_invalid_state),
                          "connection filter factory returned null");
        if (error_handler_) {
          try {
            error_handler_(error);
          } catch (...) {
          }
        } else {
          try {
            ::cppkit::log::error("TcpServer {}: {}", name_, error.message());
          } catch (...) {
          }
        }
        return;
      }
      connection->set_connection_filter(std::move(filter));
    } catch (...) {
      const Error error = from_exception(std::current_exception());
      if (error_handler_) {
        try {
          error_handler_(error);
        } catch (...) {
        }
      } else {
        try {
          ::cppkit::log::error("TcpServer {}: connection filter creation failed: {}", name_,
                               error.message());
        } catch (...) {
        }
      }
      return;
    }
  }
  connection->set_connection_callback(connection_callback_);
  connection->set_message_callback(message_callback_);
  connection->set_write_complete_callback(write_complete_callback_);
  if (error_handler_) {
    connection->set_error_callback(error_handler_);
  }
  connection->set_timeouts(options_.read_timeout, options_.idle_timeout, options_.write_timeout);
  connection->set_max_output_buffer_size(options_.max_output_buffer_size);
  if (high_water_mark_callback_) {
    connection->set_high_water_mark_callback(high_water_mark_callback_, high_water_mark_);
  }
  if (low_water_mark_callback_) {
    connection->set_low_water_mark_callback(low_water_mark_callback_, low_water_mark_);
  }
  connection->set_data_observer([this](std::uint64_t read_bytes, std::uint64_t written_bytes) {
    bytes_received_.fetch_add(read_bytes, std::memory_order_relaxed);
    bytes_sent_.fetch_add(written_bytes, std::memory_order_relaxed);
  });
  connection->set_close_callback(
      [this](const TcpConnectionPtr& conn) { remove_connection(conn); });

  connections_[connection_name] = connection;
  connection_count_.fetch_add(1, std::memory_order_relaxed);
  accepted_connections_.fetch_add(1, std::memory_order_relaxed);
  io_loop->run_in_loop([connection] { connection->connect_established(); });
}

void TcpServer::remove_connection(const TcpConnectionPtr& connection) {
  loop_->run_in_loop([this, connection] { remove_connection_in_loop(connection); });
}

void TcpServer::remove_connection_in_loop(const TcpConnectionPtr& connection) {
  loop_->assert_in_loop_thread();
  const size_t removed = connections_.erase(connection->name());
  if (removed != 0) {
    connection_count_.fetch_sub(1, std::memory_order_relaxed);
    closed_connections_.fetch_add(1, std::memory_order_relaxed);
  }

  EventLoop* io_loop = connection->get_loop();
  io_loop->queue_in_loop([connection] { connection->connect_destroyed(); });
}

}  // namespace cppkit::net