#include "TestHarness.h"

#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using namespace cppkit::net;

namespace {

template <typename T>
T await_future(std::future<T>& future, const char* what,
               std::chrono::milliseconds timeout = 5s) {
  if (future.wait_for(timeout) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  return future.get();
}

void await_void(std::future<void>& future, const char* what,
                std::chrono::milliseconds timeout = 5s) {
  if (future.wait_for(timeout) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  future.get();
}

void wait_until(const std::function<bool()>& predicate, const char* what,
                std::chrono::milliseconds timeout = 5s) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() > deadline) {
      throw std::runtime_error(std::string("timeout waiting until ") + what);
    }
    std::this_thread::sleep_for(1ms);
  }
}

}  // namespace

TEST(TcpServerMetrics, TracksConnectionsAndBytes) {
  EventLoopThread server_thread({}, "metrics-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "MetricsServer");
  server.set_message_callback(
      [](const TcpConnectionPtr& connection, Buffer* buffer, ReceiveTime) {
        connection->send(buffer);
      });
  EXPECT_TRUE(server.start());

  EventLoopThread client_thread({}, "metrics-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  TcpClient client(client_loop, server.listen_address(), "MetricsClient");
  std::promise<void> connected;
  std::promise<std::string> echoed;
  auto connected_future = connected.get_future();
  auto echoed_future = echoed.get_future();

  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      connected.set_value();
    }
  });
  client.set_message_callback([&](const TcpConnectionPtr&, Buffer* buffer, ReceiveTime) {
    echoed.set_value(buffer->retrieve_all_as_string());
  });
  client.connect();

  await_void(connected_future, "client connection");
  client.connection()->send("hello metrics");
  EXPECT_EQ(await_future(echoed_future, "echo"), std::string("hello metrics"));

  wait_until(
      [&] {
        const TcpServer::Metrics metrics = server.metrics();
        return metrics.bytes_received >= 13 && metrics.bytes_sent >= 13;
      },
      "byte metrics");

  {
    const TcpServer::Metrics metrics = server.metrics();
    EXPECT_EQ(metrics.accepted_connections, std::uint64_t{1});
    EXPECT_EQ(metrics.active_connections, std::size_t{1});
    EXPECT_TRUE(metrics.bytes_received >= 13);
    EXPECT_TRUE(metrics.bytes_sent >= 13);
  }

  client.disconnect();
  wait_until([&] { return server.connection_count() == 0; }, "connection close");
  wait_until(
      [&] {
        return server.metrics().closed_connections == 1;
      },
      "closed metric");

  const TcpServer::Metrics closed = server.metrics();
  EXPECT_EQ(closed.active_connections, std::size_t{0});
  EXPECT_TRUE(closed.bytes_received >= 13);
  EXPECT_TRUE(closed.bytes_sent >= 13);

  server.stop();
}
