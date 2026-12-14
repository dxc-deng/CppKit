#include "TestHarness.h"

#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/CoroClient.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/CoroServer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/SocketsOps.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using namespace cppkit::coro;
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

Task<void> connect_and_read(CoroClient::Ptr client, CoroConnection::Ptr& connection,
                            std::promise<void>& connected, std::atomic<bool>& caught) {
  connection = co_await client->connect();
  connected.set_value();

  try {
    Buffer buffer;
    (void)co_await connection->read(buffer);
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> connect_cancel_task(CoroClient::Ptr client, std::atomic<bool>& caught) {
  try {
    auto connection = co_await client->connect();
    (void)connection;
  } catch (const TaskCancelled&) {
    caught.store(true);
  }
}

Task<void> cancellable_loop_sleep(EventLoop* loop, std::promise<void>& started,
                                  std::atomic<bool>& caught) {
  started.set_value();
  try {
    co_await sleep_for(loop, 10s);
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

}  // namespace

TEST(CoroCancel, CoroClientConnectCancellation) {
  EventLoopThread client_thread({}, "connect-cancel-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  socket_t fd = sockets::create_nonblocking(AF_INET);
  sockets::bind(fd, InetAddress("127.0.0.1", 0));
  const InetAddress unused_address = sockets::get_local_addr(fd);
  sockets::close(fd);

  auto client = CoroClient::create(client_loop, unused_address, "ConnectCancelClient");
  std::atomic<bool> caught{false};

  auto handle = spawn(client_loop, connect_cancel_task(client, caught));
  handle.cancel();
  handle.join();

  EXPECT_TRUE(caught.load());
  client->disconnect();
}

TEST(CoroCancel, EventLoopStopCancelsSleep) {
  EventLoopThread loop_thread({}, "coro-stop-loop");
  EventLoop* loop = loop_thread.start_loop().value();

  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(loop, cancellable_loop_sleep(loop, started, caught));
  await_void(started_future, "loop sleep start");

  loop->request_stop();
  auto& future = handle.future();
  if (future.wait_for(5s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for loop stop cancellation");
  }
  bool cancelled_join = false;
  try {
    handle.join();
  } catch (const TaskCancelled&) {
    cancelled_join = true;
  }
  EXPECT_TRUE(cancelled_join);
  EXPECT_TRUE(caught.load());

  loop_thread.stop();
}

TEST(CoroCancel, ReadCancellationOnNetConnection) {
  EventLoopThread server_thread({}, "coro-cancel-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  auto server =
      std::make_unique<CoroServer>(server_loop, InetAddress("127.0.0.1", 0), "CancelServer");
  server->set_handler([](CoroConnection::Ptr connection) -> Task<void> {
    Buffer buffer;
    (void)co_await connection->read(buffer);
  });
  server->start();

  EventLoopThread client_thread({}, "coro-cancel-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  auto client = CoroClient::create(client_loop, server->listen_address(), "CancelClient");
  CoroConnection::Ptr connection;
  std::promise<void> connected;
  auto connected_future = connected.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(client_loop, connect_and_read(client, connection, connected, caught));
  await_void(connected_future, "client connection");

  handle.cancel();
  auto& future = handle.future();
  if (future.wait_for(5s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for cancelled read");
  }
  bool cancelled_join = false;
  try {
    handle.join();
  } catch (const TaskCancelled&) {
    cancelled_join = true;
  }
  EXPECT_TRUE(cancelled_join);
  EXPECT_TRUE(caught.load());

  run_in_loop_sync(client_loop, [&] {
    client->disconnect();
    connection.reset();
    client.reset();
  });
  wait_until([&] { return server->connection_count() == 0; }, "server connection cleanup");
  run_in_loop_sync(server_loop, [&] { server.reset(); });
}
