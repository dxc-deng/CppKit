#include <cppkit/net/TcpClient.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Connector.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/TcpConnection.h>

#include <exception>
#include <utility>

namespace cppkit::net {

TcpClient::TcpClient(EventLoop* loop, const InetAddress& server_address, std::string name)
    : loop_(loop),
      name_(std::move(name)),
      connector_(std::make_shared<Connector>(loop_, server_address)) {
  connector_->set_new_connection_callback(
      [this](Socket socket, const InetAddress& local_address, const InetAddress& peer_address) {
        new_connection(std::move(socket), local_address, peer_address);
      });
  connector_->set_error_callback([this](int error) {
    const Error failure(sockets::make_error_code(error), name_);
    if (error_callback_) {
      try {
        error_callback_(error);
      } catch (...) {
      }
    }
    if (error_handler_) {
      try {
        error_handler_(failure);
      } catch (...) {
      }
    }
    report_connect_result(&failure);
    if (connect_.load() && auto_reconnect_) {
      schedule_reconnect();
    }
  });
}

TcpClient::~TcpClient() {
  disconnect();

  TcpConnectionPtr connection;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    connection.swap(connection_);
  }
  if (connection) {
    connection->set_close_callback(nullptr);
    connection->force_close();
  }
}

void TcpClient::connect() {
  connect_callback_ = {};
  start_connect();
}

void TcpClient::connect(ConnectCallback callback) {
  connect_callback_ = std::move(callback);
  start_connect();
}

void TcpClient::start_connect() {
  connect_.store(true);
  reconnect_timer_.cancel();
  reconnect_attempts_ = 0;
  connector_->start();
}

void TcpClient::report_connect_result(const Error* error) {
  if (!connect_callback_) {
    return;
  }

  auto callback = std::move(connect_callback_);
  connect_callback_ = {};
  try {
    if (error != nullptr) {
      callback(Status(std::unexpected(*error)));
    } else {
      callback(cppkit::ok());
    }
  } catch (...) {
    if (error_handler_) {
      try {
        error_handler_(from_exception(std::current_exception()));
      } catch (...) {
      }
    }
  }
}

void TcpClient::disconnect() {
  connect_.store(false);
  reconnect_timer_.cancel();

  TcpConnectionPtr connection;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    connection = connection_;
  }
  if (connection) {
    connection->shutdown();
  }
  connector_->stop();
}

TcpConnectionPtr TcpClient::connection() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return connection_;
}

void TcpClient::set_retry_delay(std::chrono::milliseconds delay) {
  connector_->set_retry_delay(delay);
}

void TcpClient::set_max_retries(int max_retries) {
  connector_->set_max_retries(max_retries);
}

void TcpClient::new_connection(Socket socket, const InetAddress& local_address,
                              const InetAddress& peer_address) {
  loop_->assert_in_loop_thread();
  if (!connect_.load()) {
    return;
  }

  reconnect_timer_.cancel();

  const std::string connection_name = name_ + "#" + std::to_string(next_connection_id_++);
  auto connection = std::make_shared<TcpConnection>(loop_, connection_name, std::move(socket),
                                                    local_address, peer_address);
  connection->set_connection_callback(connection_callback_);
  connection->set_message_callback(message_callback_);
  connection->set_write_complete_callback(write_complete_callback_);
  if (error_handler_) {
    connection->set_error_callback(error_handler_);
  }
  connection->set_close_callback(
      [this](const TcpConnectionPtr& conn) { remove_connection(conn); });

  {
    std::lock_guard<std::mutex> lock(mutex_);
    connection_ = connection;
  }

  connection->connect_established();
  report_connect_result(nullptr);
}

void TcpClient::remove_connection(const TcpConnectionPtr& connection) {
  loop_->assert_in_loop_thread();

  bool was_current = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (connection_ == connection) {
      connection_.reset();
      was_current = true;
    }
  }

  EventLoop* io_loop = connection->get_loop();
  io_loop->queue_in_loop([connection] { connection->connect_destroyed(); });

  if (was_current) {
    schedule_reconnect();
  }
}

void TcpClient::schedule_reconnect() {
  if (!connect_.load() || !auto_reconnect_ || !connector_) {
    return;
  }
  if (max_reconnect_attempts_ >= 0 && reconnect_attempts_ >= max_reconnect_attempts_) {
    ::cppkit::log::warn("TcpClient {} reconnect attempts exhausted", name_);
    return;
  }

  ++reconnect_attempts_;
  reconnect_timer_.cancel();
  reconnect_timer_ = loop_->run_after(reconnect_delay_, [this] {
    if (!connect_.load() || !auto_reconnect_) {
      return;
    }
    connector_->stop();
    connector_->start();
  });
}

}  // namespace cppkit::net