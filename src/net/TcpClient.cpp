#include <cppkit/net/TcpClient.h>

#include <cppkit/net/Connector.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TcpConnection.h>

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
    if (error_callback_) {
      error_callback_(error);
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
  connect_.store(true);
  connector_->start();
}

void TcpClient::disconnect() {
  connect_.store(false);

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

  const std::string connection_name = name_ + "#" + std::to_string(next_connection_id_++);
  auto connection = std::make_shared<TcpConnection>(loop_, connection_name, std::move(socket),
                                                    local_address, peer_address);
  connection->set_connection_callback(connection_callback_);
  connection->set_message_callback(message_callback_);
  connection->set_write_complete_callback(write_complete_callback_);
  connection->set_close_callback(
      [this](const TcpConnectionPtr& conn) { remove_connection(conn); });

  {
    std::lock_guard<std::mutex> lock(mutex_);
    connection_ = connection;
  }

  connection->connect_established();
}

void TcpClient::remove_connection(const TcpConnectionPtr& connection) {
  loop_->assert_in_loop_thread();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (connection_ == connection) {
      connection_.reset();
    }
  }

  EventLoop* io_loop = connection->get_loop();
  io_loop->queue_in_loop([connection] { connection->connect_destroyed(); });
}

}  // namespace cppkit::net