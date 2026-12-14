#include "TestHarness.h"

#include <cppkit/net/CoroClient.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/CoroServer.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>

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

Task<int> add_one(int value) {
  co_return value + 1;
}

Task<void> value_task(EventLoop* loop, std::atomic<int>& result) {
  co_await sleep_for(loop, 5ms);
  result.store(co_await add_one(41));
  loop->quit();
}

Task<std::unique_ptr<int>> make_unique_value() {
  co_return std::make_unique<int>(7);
}

Task<void> move_only_value_task(EventLoop* loop, std::atomic<int>& result) {
  auto value = co_await make_unique_value();
  result.store(*value);
  loop->quit();
}

Task<void> throwing_task() {
  throw std::runtime_error("coro boom");
  co_return;
}

Task<void> exception_task(EventLoop* loop, std::string& message) {
  co_await sleep_for(loop, 5ms);
  try {
    co_await throwing_task();
  } catch (const std::exception& ex) {
    message = ex.what();
  }
  loop->quit();
}

Task<void> echo_handler(CoroConnection::Ptr connection, std::atomic<int>& handled,
                       std::promise<void>& done) {
  Buffer buffer;
  while (true) {
    const size_t bytes = co_await connection->read(buffer);
    if (bytes == 0) {
      break;
    }
    co_await connection->write(buffer.view());
    buffer.retrieve_all();
  }
  handled.fetch_add(1);
  done.set_value();
}

Task<void> coro_client_flow(CoroClient::Ptr client, std::string payload, std::string& reply,
                          std::promise<void>& done) {
  auto connection = co_await client->connect();

  const std::string expected = payload + payload + payload;
  co_await connection->write(payload);
  co_await connection->write(payload);
  co_await connection->write(payload);

  Buffer buffer;
  while (buffer.readable_bytes() < expected.size()) {
    const size_t bytes = co_await connection->read(buffer);
    if (bytes == 0) {
      break;
    }
  }
  reply = buffer.retrieve_all_as_string();

  client->disconnect();
  done.set_value();
}

}  // namespace

TEST(Coro, TaskValueAndSleep) {
  EventLoop loop;
  std::atomic<int> result{0};

  spawn(&loop, value_task(&loop, result));
  loop.run_after(1s, [&] { loop.quit(); });
  loop.loop();

  EXPECT_EQ(result.load(), 42);
}

TEST(Coro, MoveOnlyValue) {
  EventLoop loop;
  std::atomic<int> result{0};

  spawn(&loop, move_only_value_task(&loop, result));
  loop.run_after(1s, [&] { loop.quit(); });
  loop.loop();

  EXPECT_EQ(result.load(), 7);
}

TEST(Coro, ExceptionPropagation) {
  EventLoop loop;
  std::string message;

  spawn(&loop, exception_task(&loop, message));
  loop.run_after(1s, [&] { loop.quit(); });
  loop.loop();

  EXPECT_EQ(message, std::string("coro boom"));
}

TEST(Coro, EchoServer) {
  EventLoopThread server_thread({}, "coro-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  auto server =
      std::make_unique<CoroServer>(server_loop, InetAddress("127.0.0.1", 0), "CoroEchoServer");
  server->set_thread_num(2);

  std::atomic<int> handled{0};
  std::promise<void> handler_done;
  auto handler_done_future = handler_done.get_future();

  server->set_handler([&](CoroConnection::Ptr connection) {
    return echo_handler(std::move(connection), handled, handler_done);
  });
  server->start();

  const InetAddress server_address = server->listen_address();

  EventLoopThread client_thread({}, "coro-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  const std::string payload = "hello coroutine";
  const std::string expected = payload + payload + payload;
  std::string reply;
  std::promise<void> client_done;
  auto client_done_future = client_done.get_future();

  auto client = CoroClient::create(client_loop, server_address, "CoroClient");
  spawn(client_loop, coro_client_flow(client, payload, reply, client_done));

  await_void(client_done_future, "coroutine client flow");
  EXPECT_EQ(reply, expected);

  await_void(handler_done_future, "coroutine handler completion");
  EXPECT_EQ(handled.load(), 1);

  wait_until([&] { return !client->connected(); }, "client cleanup");
  wait_until([&] { return server->connection_count() == 0; }, "server cleanup");
  run_in_loop_sync(client_loop, [&] { client.reset(); });
  run_in_loop_sync(server_loop, [&] { server.reset(); });
}