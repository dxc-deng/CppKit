#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/ThreadPool.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpServer.h>
#include <cppkit/net/UdpSocket.h>

#include <future>
#include <string>

using namespace cppkit;
using namespace cppkit::net;
using namespace std::chrono_literals;

TEST(NetError, ResolveReturnsStructuredError) {
  auto invalid = InetAddress::try_resolve("256.256.256.256", 80);
  EXPECT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.error().code(), make_error_code(errc::k_resolution_failed));

  auto valid = InetAddress::try_resolve("127.0.0.1", 80);
  EXPECT_TRUE(valid.has_value());
  EXPECT_EQ(valid->port(), 80);
}

TEST(NetError, AsyncResolveReturnsStructuredError) {
  ThreadPool pool(2);
  auto future = InetAddress::try_resolve_async(pool, "127.0.0.1", 8080);
  auto result = future.get();
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result->port(), 8080);
}

TEST(NetError, TcpServerStartStatus) {
  EventLoopThread thread({}, "error-server");
  EventLoop* loop = thread.start_loop();

  TcpServer server(loop, InetAddress("127.0.0.1", 0), "ErrorServer");
  auto first = server.try_start();
  EXPECT_TRUE(first.has_value());

  auto second = server.try_start();
  EXPECT_FALSE(second.has_value());
  EXPECT_EQ(second.error().code(), make_error_code(errc::k_invalid_state));

  server.stop();
  auto after_stop = server.try_start();
  EXPECT_FALSE(after_stop.has_value());
  EXPECT_EQ(after_stop.error().code(), make_error_code(errc::k_shutdown));
}

TEST(NetError, EventLoopThreadStartAfterStop) {
  EventLoopThread thread({}, "error-loop");
  auto started = thread.try_start_loop();
  EXPECT_TRUE(started.has_value());
  thread.stop();

  auto stopped = thread.try_start_loop();
  EXPECT_FALSE(stopped.has_value());
  EXPECT_EQ(stopped.error().code(), make_error_code(errc::k_shutdown));
}

TEST(NetError, TcpClientConnectCallbackReportsFailure) {
  EventLoopThread server_thread({}, "connect-error-server");
  EventLoop* server_loop = server_thread.start_loop();
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "ConnectErrorServer");
  EXPECT_TRUE(server.try_start().has_value());
  const std::uint16_t port = server.listen_address().port();
  server.stop();

  EventLoopThread client_thread({}, "connect-error-client");
  EventLoop* client_loop = client_thread.start_loop();
  TcpClient client(client_loop, InetAddress("127.0.0.1", port), "ConnectErrorClient");

  std::promise<Status> result;
  auto future = result.get_future();
  client.connect([&](Status status) {
    try {
      result.set_value(std::move(status));
    } catch (...) {
    }
  });

  if (future.wait_for(10s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for connect failure");
  }
  const Status status = future.get();
  EXPECT_FALSE(status.has_value());
  EXPECT_TRUE(status.error().code().value() != 0);
}

TEST(NetError, UdpNonBlockingReceiveIsNotAnError) {
  UdpSocket socket(AF_INET);
  socket.bind(InetAddress("127.0.0.1", 0));

  char buffer[16] = {};
  auto result = socket.try_receive_from(buffer, sizeof(buffer));
  EXPECT_TRUE(result.has_value());
  EXPECT_FALSE(result->has_value());

  socket.close();
  auto closed = socket.try_send_to("x", InetAddress("127.0.0.1", 9));
  EXPECT_FALSE(closed.has_value());
  EXPECT_EQ(closed.error().code(), make_error_code(errc::k_closed));
}
