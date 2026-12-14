#include "TestHarness.h"

#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using namespace cppkit::net;
using cppkit::net::ReceiveTime;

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

TEST(TcpClient, ConnectFailureReportsError) {
  EventLoop loop;

  cppkit::net::socket_t fd = cppkit::net::sockets::create_nonblocking(AF_INET);
  cppkit::net::sockets::set_reuse_addr(fd, true);
  cppkit::net::sockets::bind(fd, InetAddress("127.0.0.1", 0));
  const InetAddress unused_address = cppkit::net::sockets::get_local_addr(fd);
  cppkit::net::sockets::close(fd);

  TcpClient client(&loop, unused_address, "FailingClient");
  client.set_retry_delay(10ms);
  client.set_max_retries(1);

  std::promise<cppkit::Error> error_promise;
  auto error_future = error_promise.get_future();
  client.set_error_handler([&](const cppkit::Error& error) {
    error_promise.set_value(error);
    loop.quit();
  });

  client.connect();
  // Windows can take a couple of seconds to report a refused non-blocking
  // connect on loopback, so keep a generous loop deadline.
  loop.run_after(10s, [&] { loop.quit(); });
  loop.loop();

  if (error_future.wait_for(1s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for connect error");
  }
  const cppkit::Error error = error_future.get();
  const int error_value = error.code().value();
#ifdef _WIN32
  EXPECT_TRUE(error_value == WSAECONNREFUSED || error_value == WSAEADDRNOTAVAIL);
#else
  EXPECT_TRUE(error_value == ECONNREFUSED || error_value == EADDRNOTAVAIL);
#endif
}

TEST(TcpEcho, SingleClientRoundTrip) {
  EventLoopThread server_thread({}, "echo-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  auto server = std::make_unique<TcpServer>(server_loop, InetAddress("127.0.0.1", 0), "EchoServer");
  server->set_thread_num(2);

  std::promise<void> server_connected;
  std::promise<void> server_disconnected;
  auto server_connected_future = server_connected.get_future();
  auto server_disconnected_future = server_disconnected.get_future();

  server->set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      server_connected.set_value();
    } else {
      server_disconnected.set_value();
    }
  });
  server->set_message_callback([](const TcpConnectionPtr& connection, Buffer* buffer, ReceiveTime) {
    connection->send(buffer);
  });
  server->start();

  const InetAddress server_address = server->listen_address();

  EventLoopThread client_thread({}, "echo-client");
  EventLoop* client_loop = client_thread.start_loop().value();

  TcpClient client(client_loop, server_address, "EchoClient");
  std::promise<void> client_connected;
  std::promise<void> client_disconnected;
  std::promise<std::string> echoed;
  auto client_connected_future = client_connected.get_future();
  auto client_disconnected_future = client_disconnected.get_future();
  auto echoed_future = echoed.get_future();

  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      client_connected.set_value();
    } else {
      client_disconnected.set_value();
    }
  });
  client.set_message_callback([&](const TcpConnectionPtr&, Buffer* buffer, ReceiveTime) {
    echoed.set_value(buffer->retrieve_all_as_string());
  });
  client.connect();

  await_void(server_connected_future, "server connection");
  await_void(client_connected_future, "client connection");

  const TcpConnectionPtr connection = client.connection();
  EXPECT_TRUE(connection != nullptr);
  EXPECT_TRUE(connection->connected());
  connection->send("hello cppkit");

  const std::string reply = await_future(echoed_future, "echo reply");
  EXPECT_EQ(reply, std::string("hello cppkit"));

  client.disconnect();
  await_void(client_disconnected_future, "client disconnect");
  await_void(server_disconnected_future, "server disconnect");

  wait_until([&] { return client.connection() == nullptr; }, "client connection cleanup");
  wait_until([&] { return server->connection_count() == 0; }, "server connection cleanup");
  run_in_loop_sync(server_loop, [&] { server.reset(); });
}

TEST(TcpEcho, IPv6LoopbackRoundTrip) {
  EventLoopThread server_thread({}, "echo-server-v6");
  EventLoop* server_loop = server_thread.start_loop().value();

  auto server = std::make_unique<TcpServer>(server_loop, InetAddress("::1", 0), "EchoServerV6");
  server->set_message_callback([](const TcpConnectionPtr& connection, Buffer* buffer, ReceiveTime) {
    connection->send(buffer);
  });
  server->start();

  const InetAddress server_address = server->listen_address();
  EXPECT_EQ(server_address.family(), AF_INET6);

  EventLoopThread client_thread({}, "echo-client-v6");
  EventLoop* client_loop = client_thread.start_loop().value();

  TcpClient client(client_loop, server_address, "EchoClientV6");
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

  await_void(connected_future, "IPv6 client connection");
  const TcpConnectionPtr connection = client.connection();
  EXPECT_TRUE(connection != nullptr);
  connection->send("hello ipv6");

  EXPECT_EQ(await_future(echoed_future, "IPv6 echo reply"), std::string("hello ipv6"));

  client.disconnect();
  wait_until([&] { return server->connection_count() == 0; }, "IPv6 connection cleanup");
  run_in_loop_sync(server_loop, [&] { server.reset(); });
}

TEST(TcpEcho, MultipleClientsWithThreadPool) {
  constexpr int k_clients = 2;
  constexpr int k_messages_per_client = 10;
  constexpr size_t k_payload_size = 4096;
  constexpr size_t k_expected_bytes = k_clients * k_messages_per_client * k_payload_size;

  EventLoopThread server_thread({}, "echo-server-multi");
  EventLoop* server_loop = server_thread.start_loop().value();

  auto server =
      std::make_unique<TcpServer>(server_loop, InetAddress("127.0.0.1", 0), "MultiEchoServer");
  server->set_thread_num(4);

  std::atomic<int> server_connected{0};
  std::atomic<int> server_disconnected{0};
  std::atomic<size_t> server_received_bytes{0};
  std::promise<void> all_servers_disconnected;
  auto all_servers_disconnected_future = all_servers_disconnected.get_future();

  server->set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      server_connected.fetch_add(1);
    } else if (server_disconnected.fetch_add(1) + 1 == k_clients) {
      all_servers_disconnected.set_value();
    }
  });
  server->set_message_callback([&](const TcpConnectionPtr& connection, Buffer* buffer, ReceiveTime) {
    server_received_bytes.fetch_add(buffer->readable_bytes());
    connection->send(buffer);
  });
  server->start();

  const InetAddress server_address = server->listen_address();

  EventLoopThread client_thread({}, "echo-client-multi");
  EventLoop* client_loop = client_thread.start_loop().value();

  std::atomic<int> received_bytes{0};
  std::atomic<int> client_disconnected{0};
  std::promise<void> all_bytes_received;
  auto all_bytes_received_future = all_bytes_received.get_future();
  std::promise<void> all_clients_disconnected;
  auto all_clients_disconnected_future = all_clients_disconnected.get_future();

  std::vector<std::unique_ptr<TcpClient>> clients;
  clients.reserve(k_clients);

  for (int i = 0; i < k_clients; ++i) {
    auto client = std::make_unique<TcpClient>(client_loop, server_address,
                                              "MultiClient" + std::to_string(i));
    client->set_connection_callback([&, i](const TcpConnectionPtr& connection) {
      if (connection->connected()) {
        const std::string payload(k_payload_size, static_cast<char>('a' + i));
        for (int message = 0; message < k_messages_per_client; ++message) {
          connection->send(payload);
        }
      } else if (client_disconnected.fetch_add(1) + 1 == k_clients) {
        all_clients_disconnected.set_value();
      }
    });
    client->set_message_callback([&](const TcpConnectionPtr&, Buffer* buffer, ReceiveTime) {
      received_bytes.fetch_add(static_cast<int>(buffer->readable_bytes()));
      buffer->retrieve_all();
      if (static_cast<size_t>(received_bytes.load()) == k_expected_bytes) {
        all_bytes_received.set_value();
      }
    });
    client->connect();
    clients.push_back(std::move(client));
  }

  await_void(all_bytes_received_future, "all echoed bytes", 10s);
  EXPECT_EQ(static_cast<size_t>(received_bytes.load()), k_expected_bytes);
  EXPECT_EQ(server_connected.load(), k_clients);
  EXPECT_EQ(server_received_bytes.load(), k_expected_bytes);

  for (auto& client : clients) {
    client->disconnect();
  }

  await_void(all_clients_disconnected_future, "all clients disconnected");
  await_void(all_servers_disconnected_future, "all server connections closed");

  wait_until(
      [&] {
        for (const auto& client : clients) {
          if (client->connection() != nullptr) {
            return false;
          }
        }
        return true;
      },
      "client connections cleanup");
  wait_until([&] { return server->connection_count() == 0; }, "server connections cleanup");
  run_in_loop_sync(server_loop, [&] { server.reset(); });
}