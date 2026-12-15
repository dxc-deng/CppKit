#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/tls/Tls.h>

#include <chrono>
#include <future>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

using namespace cppkit;
using namespace cppkit::net;
using namespace cppkit::tls;
using namespace std::chrono_literals;
using TlsStream = cppkit::tls::Stream;

namespace {

std::string cert_path() {
  return std::string(CPPKIT_TLS_TEST_DIR) + "/test-cert.pem";
}

std::string key_path() {
  return std::string(CPPKIT_TLS_TEST_DIR) + "/test-key.pem";
}

}  // namespace

TEST(Tls, ContextRequiresServerCertificate) {
  ContextOptions options;
  auto server = Context::server(options);
  EXPECT_FALSE(server.has_value());
}

TEST(Tls, ClientServerHandshakeAndEcho) {
  ContextOptions server_options;
  server_options.cert_file = cert_path();
  server_options.key_file = key_path();
  server_options.verify_peer = false;
  auto server_context = Context::server(server_options);
  EXPECT_TRUE(server_context.has_value());

  ContextOptions client_options;
  client_options.ca_file = cert_path();
  client_options.verify_peer = true;
  auto client_context = Context::client(client_options);
  EXPECT_TRUE(client_context.has_value());

  socket_t listener = sockets::create_nonblocking(AF_INET);
  sockets::set_reuse_addr(listener, true);
  sockets::bind(listener, InetAddress("127.0.0.1", 0));
  sockets::listen(listener, 4);
  const InetAddress address = sockets::get_local_addr(listener);

  std::promise<std::string> server_error;
  auto server_error_future = server_error.get_future();
  std::thread server_thread([&] {
    socket_t accepted = k_invalid_socket;
    InetAddress peer;
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (accepted == k_invalid_socket &&
           std::chrono::steady_clock::now() < deadline) {
      accepted = sockets::accept(listener, &peer);
      if (accepted == k_invalid_socket) {
        std::this_thread::sleep_for(1ms);
      }
    }
    if (accepted == k_invalid_socket) {
      server_error.set_value("accept failed");
      return;
    }

    auto stream = TlsStream::accept(*server_context, Socket(accepted), 2s);
    if (!stream) {
      server_error.set_value(stream.error().message());
      return;
    }

    char buffer[64] = {};
    auto read = stream->read(buffer, sizeof(buffer));
    if (!read) {
      server_error.set_value(read.error().message());
      return;
    }
    if (*read != 4) {
      server_error.set_value("short read");
      return;
    }
    if (!stream->write_all("pong").has_value()) {
      server_error.set_value("write failed");
      return;
    }
    stream->close();
    server_error.set_value("");
  });

  auto client = TlsStream::connect(*client_context, address, "localhost", 2s);
  EXPECT_TRUE(client.has_value());
  if (client) {
    EXPECT_TRUE(client->write_all("ping").has_value());
    char buffer[64] = {};
    auto read = client->read(buffer, sizeof(buffer));
    EXPECT_TRUE(read.has_value());
    if (read) {
      EXPECT_EQ(*read, std::size_t{4});
      EXPECT_TRUE(std::string_view(buffer, *read) == "pong");
    }
    client->close();
  }

  server_thread.join();
  EXPECT_EQ(server_error_future.get(), std::string());
  sockets::close(listener);
}
