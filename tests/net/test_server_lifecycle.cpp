#include "TestHarness.h"

#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/CoroServer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <atomic>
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

void await_void(std::future<void>& future, const char* what) {
  if (future.wait_for(5s) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  future.get();
}

void wait_until(const std::function<bool()>& predicate, const char* what) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() > deadline) {
      throw std::runtime_error(std::string("timeout waiting until ") + what);
    }
    std::this_thread::sleep_for(1ms);
  }
}

}  // namespace

TEST(TcpServerLifecycle, StopClosesLiveConnections) {
  EventLoopThread server_thread({}, "lifecycle-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer::Options options;
  options.thread_num = 2;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "LifecycleServer", options);

  std::atomic<int> server_up{0};
  std::atomic<int> server_down{0};
  server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      server_up.fetch_add(1, std::memory_order_relaxed);
    } else {
      server_down.fetch_add(1, std::memory_order_relaxed);
    }
  });

  EXPECT_TRUE(server.start());
  EXPECT_FALSE(server.start());
  EXPECT_TRUE(server.running());

  EventLoopThread client_thread({}, "lifecycle-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  auto client =
      std::make_unique<TcpClient>(client_loop, server.listen_address(), "LifecycleClient");
  std::atomic<int> client_up{0};
  std::atomic<int> client_down{0};
  client->set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      client_up.fetch_add(1, std::memory_order_relaxed);
    } else {
      client_down.fetch_add(1, std::memory_order_relaxed);
    }
  });

  client->connect();
  wait_until([&] { return client_up.load() == 1; }, "client connect");
  wait_until([&] { return server_up.load() == 1; }, "server accept");
  EXPECT_EQ(server.connection_count(), 1u);

  server.stop();
  server.stop();  // idempotent

  EXPECT_FALSE(server.running());
  EXPECT_EQ(server.connection_count(), 0u);
  wait_until([&] { return server_down.load() == 1; }, "server-side close");
  wait_until([&] { return client_down.load() == 1; }, "client-side close");

  client->disconnect();
  std::promise<void> client_destroyed;
  auto client_destroyed_future = client_destroyed.get_future();
  client_loop->run_in_loop([&] {
    client.reset();
    client_destroyed.set_value();
  });
  await_void(client_destroyed_future, "client destruction");

  client_thread.stop();
  server_thread.stop();
}

TEST(TcpServerLifecycle, StopWithoutStartIsSafe) {
  EventLoopThread loop_thread({}, "idle-server");
  EventLoop* loop = loop_thread.start_loop().value();

  TcpServer server(loop, InetAddress("127.0.0.1", 0), "IdleServer");

  server.stop();
  server.stop();

  EXPECT_FALSE(server.running());
  EXPECT_FALSE(server.start());
  EXPECT_EQ(server.connection_count(), 0u);

  loop_thread.stop();
}

TEST(TcpServerLifecycle, DestructorStopsLiveServer) {
  EventLoopThread server_thread({}, "dtor-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  EventLoopThread client_thread({}, "dtor-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  std::atomic<int> client_down{0};
  std::unique_ptr<TcpClient> client;
  {
    TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "DestructorServer");
    server.start();

    client =
        std::make_unique<TcpClient>(client_loop, server.listen_address(), "DestructorClient");
    client->set_connection_callback([&](const TcpConnectionPtr& connection) {
      if (!connection->connected()) {
        client_down.fetch_add(1, std::memory_order_relaxed);
      }
    });
    client->connect();

    wait_until([&] { return client->connection() != nullptr; }, "destructor client connect");
    // Destroying the server must stop it and close the live connection.
  }

  wait_until([&] { return client_down.load() == 1; }, "destructor close");

  std::promise<void> client_destroyed;
  auto client_destroyed_future = client_destroyed.get_future();
  client_loop->run_in_loop([&] {
    client.reset();
    client_destroyed.set_value();
  });
  await_void(client_destroyed_future, "destructor client cleanup");

  client_thread.stop();
  server_thread.stop();
}

TEST(CoroServerLifecycle, StopClosesLiveHandlers) {
  EventLoopThread server_thread({}, "coro-lifecycle-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  CoroServer server(server_loop, InetAddress("127.0.0.1", 0), "CoroLifecycleServer");
  std::atomic<bool> handler_done{false};
  server.set_handler([&](CoroConnection::Ptr connection) -> cppkit::coro::Task<void> {
    Buffer buffer;
    while (true) {
      const size_t bytes = co_await connection->read(buffer);
      if (bytes == 0) {
        break;
      }
      co_await connection->write(buffer.view());
      buffer.retrieve_all();
    }
    handler_done.store(true);
  });
  server.start();

  EventLoopThread client_thread({}, "coro-lifecycle-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  auto client = std::make_unique<TcpClient>(client_loop, server.listen_address(),
                                            "CoroLifecycleClient");
  std::atomic<int> client_down{0};
  client->set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (!connection->connected()) {
      client_down.fetch_add(1, std::memory_order_relaxed);
    }
  });
  client->connect();

  wait_until([&] { return client->connection() != nullptr; }, "coro client connect");
  wait_until([&] { return server.connection_count() == 1; }, "coro server accept");

  server.stop();
  wait_until([&] { return handler_done.load(); }, "coroutine handler completion");
  wait_until([&] { return client_down.load() == 1; }, "coro client close");
  EXPECT_EQ(server.connection_count(), 0u);

  std::promise<void> client_destroyed;
  auto client_destroyed_future = client_destroyed.get_future();
  client_loop->run_in_loop([&] {
    client.reset();
    client_destroyed.set_value();
  });
  await_void(client_destroyed_future, "coro client cleanup");

  client_thread.stop();
  server_thread.stop();
}
