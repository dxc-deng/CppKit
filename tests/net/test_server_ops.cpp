#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Prometheus.h>
#include <cppkit/net/RateLimiter.h>
#include <cppkit/net/Stream.h>
#include <cppkit/net/TcpServer.h>

#include <chrono>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>

using namespace cppkit::net;
using namespace std::chrono_literals;

namespace {

void wait_until(const std::function<bool()>& predicate, const char* what,
                std::chrono::milliseconds timeout = 2s) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() > deadline) {
      throw std::runtime_error(std::string("timeout waiting for ") + what);
    }
    std::this_thread::sleep_for(1ms);
  }
}

}  // namespace

TEST(ServerOps, MaxConnectionsRejectsExcessClients) {
  EventLoopThread loop_thread({}, "max-conn-server");
  auto* loop = loop_thread.start_loop().value();

  TcpServer::Options options;
  options.max_connections = 1;
  TcpServer server(loop, InetAddress("127.0.0.1", 0), "MaxConnServer", options);
  EXPECT_TRUE(server.start());

  const InetAddress address = server.listen_address();
  auto first = TcpStream::connect(address, 1s);
  EXPECT_TRUE(first.has_value());
  wait_until([&] { return server.connection_count() == 1; }, "first connection");

  auto second = TcpStream::connect(address, 1s);
  if (second) {
    // The TCP handshake may complete before the server rejects the socket.
    second->close();
  }
  wait_until([&] { return server.metrics().rejected_connections >= 1; },
             "rejected connection");

  first->close();
  wait_until([&] { return server.connection_count() == 0; }, "first cleanup");
  server.stop();
}

TEST(ServerOps, GracefulStopWaitThenClosesRemaining) {
  EventLoopThread loop_thread({}, "graceful-server");
  auto* loop = loop_thread.start_loop().value();

  TcpServer server(loop, InetAddress("127.0.0.1", 0), "GracefulServer");
  EXPECT_TRUE(server.start());

  auto client = TcpStream::connect(server.listen_address(), 1s);
  EXPECT_TRUE(client.has_value());
  wait_until([&] { return server.connection_count() == 1; }, "client connection");

  const auto start = std::chrono::steady_clock::now();
  server.stop_graceful(50ms);
  const auto elapsed = std::chrono::steady_clock::now() - start;
  EXPECT_TRUE(elapsed >= 40ms);
  EXPECT_FALSE(server.running());
  EXPECT_EQ(server.connection_count(), std::size_t{0});
}

TEST(ServerOps, PrometheusFormattingAndTokenBucket) {
  TcpServer::Metrics metrics;
  metrics.accepted_connections = 3;
  metrics.rejected_connections = 1;
  metrics.closed_connections = 2;
  metrics.active_connections = 1;
  metrics.bytes_received = 100;
  metrics.bytes_sent = 200;
  metrics.pending_tasks = 4;

  const std::string text = prometheus_metrics("my-server", metrics);
  EXPECT_TRUE(text.find("my_server_accepted_connections_total 3") !=
              std::string::npos);
  EXPECT_TRUE(text.find("my_server_active_connections 1") != std::string::npos);
  EXPECT_TRUE(text.find("my_server_bytes_sent_total 200") != std::string::npos);

  TokenBucket bucket(100.0, 2.0);
  EXPECT_TRUE(bucket.try_acquire());
  EXPECT_TRUE(bucket.try_acquire());
  EXPECT_FALSE(bucket.try_acquire());
  bucket.reset();
  EXPECT_TRUE(bucket.try_acquire());
}
