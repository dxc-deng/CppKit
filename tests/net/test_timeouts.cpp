#include "TestHarness.h"

#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpServer.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using cppkit::net::EventLoop;
using cppkit::net::EventLoopThread;
using cppkit::net::InetAddress;
using cppkit::net::TcpClient;
using cppkit::net::TcpConnectionPtr;
using cppkit::net::TcpServer;
using cppkit::net::k_invalid_socket;
using cppkit::net::socket_t;

namespace {

struct RawSocket {
  socket_t fd = k_invalid_socket;

  explicit RawSocket(socket_t value) noexcept : fd(value) {}
  ~RawSocket() { cppkit::net::sockets::close(fd); }

  RawSocket(const RawSocket&) = delete;
  RawSocket& operator=(const RawSocket&) = delete;
};

// Connects with a blocking socket and a deliberately small receive buffer.
// The small window forces the server to keep data in its application output
// buffer instead of letting the kernel absorb the whole payload.
RawSocket connect_without_reading(const InetAddress& address) {
  cppkit::net::sockets::ensure_winsock();

  const socket_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd == k_invalid_socket) {
    throw std::runtime_error("socket() failed");
  }

  const int receive_buffer = 4096;
  (void)::setsockopt(fd, SOL_SOCKET, SO_RCVBUF,
                     reinterpret_cast<const char*>(&receive_buffer),
                     static_cast<socklen_t>(sizeof(receive_buffer)));

  if (cppkit::net::sockets::connect(fd, address) != 0) {
    const int error = cppkit::net::sockets::last_error();
    cppkit::net::sockets::close(fd);
    throw std::runtime_error(std::string("connect failed: ") +
                             cppkit::net::sockets::error_message(error));
  }
  return RawSocket(fd);
}

void set_receive_timeout(socket_t fd, std::chrono::milliseconds timeout) {
#ifdef _WIN32
  const DWORD value = static_cast<DWORD>(timeout.count());
  (void)::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&value),
                     static_cast<socklen_t>(sizeof(value)));
#else
  timeval value{};
  value.tv_sec = static_cast<time_t>(timeout.count() / 1000);
  value.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);
  (void)::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &value,
                     static_cast<socklen_t>(sizeof(value)));
#endif
}

// Sends 1 MiB chunks until the application output buffer reaches target bytes.
// Windows loopback can silently accept tens of MiB into kernel buffers, so
// chunked sends let the test stop as soon as application-level buffering
// actually begins.
void send_until_buffered(const TcpConnectionPtr& connection, size_t target) {
  const std::string chunk(1024 * 1024, 'x');
  for (int i = 0; i < 512 && connection->connected(); ++i) {
    connection->send(chunk);
    if (connection->output_buffer_size() >= target) {
      break;
    }
  }
}

}  // namespace

TEST(NetTimeouts, IdleTimeoutClosesConnection) {
  EventLoop base_loop;
  EventLoopThread server_thread({}, "idle-timeout-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer::Options options;
  options.idle_timeout = 100ms;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "IdleTimeoutServer", options);

  std::atomic<bool> notified{false};
  std::promise<void> closed_promise;
  auto closed_future = closed_promise.get_future();
  server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (!connection->connected() && !notified.exchange(true)) {
      closed_promise.set_value();
      base_loop.quit();
    }
  });
  EXPECT_TRUE(server.start());

  TcpClient client(&base_loop, server.listen_address(), "IdleTimeoutClient");
  client.connect();

  base_loop.run_after(2s, [&] { base_loop.quit(); });
  base_loop.loop();

  EXPECT_TRUE(closed_future.wait_for(1s) == std::future_status::ready);
  server.stop();
}

TEST(NetTimeouts, ReadTimeoutClosesIncompleteRequest) {
  EventLoop base_loop;
  EventLoopThread server_thread({}, "read-timeout-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer::Options options;
  options.read_timeout = 100ms;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "ReadTimeoutServer", options);

  std::atomic<bool> notified{false};
  std::promise<void> closed_promise;
  auto closed_future = closed_promise.get_future();
  server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (!connection->connected() && !notified.exchange(true)) {
      closed_promise.set_value();
      base_loop.quit();
    }
  });
  // Leave the bytes in the input buffer to simulate a stalled request.
  server.set_message_callback(
      [](const TcpConnectionPtr&, cppkit::net::Buffer*, cppkit::net::ReceiveTime) {});
  EXPECT_TRUE(server.start());

  TcpClient client(&base_loop, server.listen_address(), "ReadTimeoutClient");
  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      connection->send("partial");
    }
  });
  client.connect();

  base_loop.run_after(2s, [&] { base_loop.quit(); });
  base_loop.loop();

  EXPECT_TRUE(closed_future.wait_for(1s) == std::future_status::ready);
  server.stop();
}

TEST(NetTimeouts, OutputBufferLimitClosesSlowClient) {
  EventLoopThread server_thread({}, "buffer-limit-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer::Options options;
  options.max_output_buffer_size = 1024;
  options.send_buffer_size = 4096;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "BufferLimitServer", options);

  std::atomic<bool> notified{false};
  std::promise<void> closed_promise;
  auto closed_future = closed_promise.get_future();
  server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      send_until_buffered(connection, 1);
    } else if (!notified.exchange(true)) {
      closed_promise.set_value();
    }
  });
  EXPECT_TRUE(server.start());

  RawSocket client = connect_without_reading(server.listen_address());
  (void)client;

  EXPECT_TRUE(closed_future.wait_for(2s) == std::future_status::ready);
  server.stop();
}

TEST(NetTimeouts, WriteTimeoutClosesSlowClient) {
  EventLoopThread server_thread({}, "write-timeout-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer::Options options;
  options.write_timeout = 100ms;
  options.send_buffer_size = 4096;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "WriteTimeoutServer", options);

  std::atomic<bool> notified{false};
  std::promise<void> closed_promise;
  auto closed_future = closed_promise.get_future();
  server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      send_until_buffered(connection, 1);
    } else if (!notified.exchange(true)) {
      closed_promise.set_value();
    }
  });
  EXPECT_TRUE(server.start());

  RawSocket client = connect_without_reading(server.listen_address());
  (void)client;

  EXPECT_TRUE(closed_future.wait_for(2s) == std::future_status::ready);
  server.stop();
}

TEST(NetBackpressure, LowWaterMarkCallbackFires) {
  EventLoopThread server_thread({}, "low-water-server");
  EventLoop* server_loop = server_thread.start_loop().value();

  TcpServer::Options options;
  options.send_buffer_size = 4096;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "LowWaterServer", options);

  std::atomic<bool> notified{false};
  std::promise<void> low_water_promise;
  auto low_water_future = low_water_promise.get_future();
  server.set_low_water_mark_callback(
      [&](const TcpConnectionPtr&, size_t) {
        if (!notified.exchange(true)) {
          low_water_promise.set_value();
        }
      },
      1024);
  server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      send_until_buffered(connection, 2 * 1024 * 1024);
    }
  });
  EXPECT_TRUE(server.start());

  RawSocket client = connect_without_reading(server.listen_address());
  set_receive_timeout(client.fd, 1s);

  // Give the server time to queue data in its output buffer, then drain it
  // until the low-water callback fires.
  std::this_thread::sleep_for(100ms);

  const auto deadline = std::chrono::steady_clock::now() + 3s;
  std::string buffer(64 * 1024, '\0');
  while (!notified.load() && std::chrono::steady_clock::now() < deadline) {
    const cppkit::net::io_size n =
        cppkit::net::sockets::receive(client.fd, buffer.data(), buffer.size());
    if (n > 0) {
      continue;
    }
    if (n < 0 && cppkit::net::sockets::is_interrupted(cppkit::net::sockets::last_error())) {
      continue;
    }
    break;
  }

  EXPECT_TRUE(low_water_future.wait_for(2s) == std::future_status::ready);
  server.stop();
}
