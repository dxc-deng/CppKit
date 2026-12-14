#include "TestHarness.h"

#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <chrono>
#include <cstdint>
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

void run_in_loop_sync(EventLoop* loop, const std::function<void()>& function) {
  if (loop->is_in_loop_thread()) {
    function();
    return;
  }
  std::promise<void> promise;
  auto future = promise.get_future();
  loop->run_in_loop([&] {
    function();
    promise.set_value();
  });
  await_void(future, "synchronous loop task");
}

}  // namespace

TEST(NetChurn, TcpConnectDisconnectChurn) {
  constexpr int kRounds = 40;

  EventLoopThread server_thread({}, "churn-server");
  EventLoop* server_loop = server_thread.start_loop().value();
  auto server = std::make_unique<TcpServer>(server_loop, InetAddress("127.0.0.1", 0),
                                            "ChurnServer");
  server->set_thread_num(2);
  server->set_message_callback(
      [](const TcpConnectionPtr& connection, Buffer* buffer, ReceiveTime) {
        connection->send(buffer);
      });
  EXPECT_TRUE(server->start());

  const InetAddress address = server->listen_address();
  EventLoopThread client_thread({}, "churn-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  for (int round = 0; round < kRounds; ++round) {
    TcpClient client(client_loop, address, "ChurnClient");
    std::promise<void> connected;
    std::promise<void> disconnected;
    std::promise<std::string> echoed;
    auto connected_future = connected.get_future();
    auto disconnected_future = disconnected.get_future();
    auto echoed_future = echoed.get_future();

    client.set_connection_callback([&](const TcpConnectionPtr& connection) {
      if (connection->connected()) {
        connected.set_value();
      } else {
        disconnected.set_value();
      }
    });
    client.set_message_callback([&](const TcpConnectionPtr&, Buffer* buffer, ReceiveTime) {
      echoed.set_value(buffer->retrieve_all_as_string());
    });
    client.connect();

    await_void(connected_future, "churn client connection");
    const TcpConnectionPtr connection = client.connection();
    EXPECT_TRUE(connection != nullptr);
    const std::string payload = "churn-" + std::to_string(round);
    connection->send(payload);
    EXPECT_EQ(await_future(echoed_future, "churn echo"), payload);

    client.disconnect();
    await_void(disconnected_future, "churn client disconnect");
  }

  wait_until([&] { return server->connection_count() == 0; }, "churn connection cleanup");
  EXPECT_TRUE(server->metrics().accepted_connections >=
              static_cast<std::uint64_t>(kRounds));

  server->stop();
  run_in_loop_sync(server_loop, [&] { server.reset(); });
}
