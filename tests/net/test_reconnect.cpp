#include "TestHarness.h"

#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using cppkit::net::EventLoop;
using cppkit::net::EventLoopThread;
using cppkit::net::InetAddress;
using cppkit::net::TcpClient;
using cppkit::net::TcpConnectionPtr;
using cppkit::net::TcpServer;

namespace {

struct ServerAndClient {
  EventLoop base_loop;
  EventLoopThread server_thread;
  TcpServer server;

  ServerAndClient()
      : server_thread({}, "reconnect-server"),
        server(server_thread.start_loop().value(), InetAddress("127.0.0.1", 0), "ReconnectServer") {}
};

}  // namespace

TEST(Reconnect, ReconnectsAfterPeerClose) {
  ServerAndClient fixture;
  std::atomic<int> server_connections{0};

  fixture.server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      ++server_connections;
      connection->force_close();
    }
  });
  EXPECT_TRUE(fixture.server.start());

  TcpClient client(&fixture.base_loop, fixture.server.listen_address(), "ReconnectClient");
  client.set_auto_reconnect(true, 10ms, 10);
  std::atomic<int> client_connections{0};
  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (!connection->connected()) {
      return;
    }
    if (++client_connections == 3) {
      client.disconnect();
      fixture.base_loop.run_after(50ms, [&] { fixture.base_loop.quit(); });
    }
  });
  client.connect();

  fixture.base_loop.run_after(2s, [&] { fixture.base_loop.quit(); });
  fixture.base_loop.loop();

  EXPECT_EQ(client_connections.load(), 3);
  EXPECT_TRUE(server_connections.load() >= 3);
  fixture.server.stop();
}

TEST(Reconnect, ExplicitDisconnectStopsReconnect) {
  ServerAndClient fixture;

  std::atomic<int> server_connections{0};
  fixture.server.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      ++server_connections;
    }
  });
  EXPECT_TRUE(fixture.server.start());

  TcpClient client(&fixture.base_loop, fixture.server.listen_address(), "NoReconnectClient");
  client.set_auto_reconnect(true, 10ms, 10);
  std::atomic<int> client_connections{0};
  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (!connection->connected()) {
      return;
    }
    ++client_connections;
    client.disconnect();
  });
  client.connect();

  fixture.base_loop.run_after(200ms, [&] { fixture.base_loop.quit(); });
  fixture.base_loop.loop();

  EXPECT_EQ(client_connections.load(), 1);
  EXPECT_EQ(server_connections.load(), 1);
  fixture.server.stop();
}

TEST(Reconnect, StopsAfterMaxAttempts) {
  ServerAndClient fixture;

  fixture.server.set_connection_callback([](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      connection->force_close();
    }
  });
  EXPECT_TRUE(fixture.server.start());

  TcpClient client(&fixture.base_loop, fixture.server.listen_address(), "MaxReconnectClient");
  client.set_auto_reconnect(true, 10ms, 2);
  std::atomic<int> client_connections{0};
  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      ++client_connections;
    }
  });
  client.connect();

  fixture.base_loop.run_after(500ms, [&] { fixture.base_loop.quit(); });
  fixture.base_loop.loop();

  // Initial connection + two reconnect attempts.
  EXPECT_EQ(client_connections.load(), 3);
  client.disconnect();
  fixture.server.stop();
}
