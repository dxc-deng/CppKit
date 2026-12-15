#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/http/HttpClient.h>
#include <cppkit/http/HttpServer.h>
#include <cppkit/http/WebSocketClient.h>
#include <cppkit/http/WebSocketServer.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/Stream.h>
#include <cppkit/tls/Http.h>
#include <cppkit/tls/Tls.h>
#include <cppkit/tls/WebSocket.h>

#include <chrono>
#include <future>
#include <memory>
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

TEST(Tls, HttpsClientServerRoundTripAndKeepAlive) {
  ContextOptions server_options;
  server_options.cert_file = cert_path();
  server_options.key_file = key_path();
  server_options.verify_peer = false;
  auto server_context = Context::server(server_options);
  EXPECT_TRUE(server_context.has_value());
  if (!server_context) {
    return;
  }

  ContextOptions client_options;
  client_options.ca_file = cert_path();
  client_options.verify_peer = true;
  auto client_context = Context::client(client_options);
  EXPECT_TRUE(client_context.has_value());
  if (!client_context) {
    return;
  }

  EventLoopThread loop_thread({}, "https-server");
  auto* loop = loop_thread.start_loop().value();

  http::HttpServer::Options http_options;
  http_options.connection_filter_factory =
      make_server_filter_factory(*server_context);
  http::HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpsServer",
                          std::move(http_options));
  server.tcp_server().set_error_handler([](const Error&) {});
  server.add_route("/ping", [](const http::HttpRequest&, http::HttpResponse& response) {
    response.body = "pong";
  });
  server.add_route(http::Method::k_post, "/echo",
                   [](const http::HttpRequest& request, http::HttpResponse& response) {
                     response.body = request.body;
                   });
  EXPECT_TRUE(server.start());

  http::HttpClientOptions client_http_options;
  client_http_options.transport_factory =
      make_http_transport_factory(*client_context);
  http::HttpClient client(std::move(client_http_options));
  const std::string base =
      "https://127.0.0.1:" + std::to_string(server.listen_address().port());

  for (int i = 0; i < 3; ++i) {
    auto response = client.get(base + "/ping");
    EXPECT_TRUE(response.has_value());
    if (response) {
      EXPECT_EQ(response->status, 200);
      EXPECT_EQ(response->body, std::string("pong"));
    }
  }
  EXPECT_EQ(server.tcp_server().metrics().accepted_connections, std::uint64_t{1});

  const std::string body(192 * 1024, 'z');
  auto echoed = client.post(base + "/echo", body);
  EXPECT_TRUE(echoed.has_value());
  if (echoed) {
    EXPECT_EQ(echoed->status, 200);
    EXPECT_EQ(echoed->body.size(), body.size());
    EXPECT_TRUE(echoed->body == body);
  }
  EXPECT_EQ(server.tcp_server().metrics().accepted_connections, std::uint64_t{1});

  server.stop();
}

TEST(Tls, HttpsClientReadTimeout) {
  ContextOptions server_options;
  server_options.cert_file = cert_path();
  server_options.key_file = key_path();
  server_options.verify_peer = false;
  auto server_context = Context::server(server_options);
  EXPECT_TRUE(server_context.has_value());
  if (!server_context) {
    return;
  }

  ContextOptions client_options;
  client_options.ca_file = cert_path();
  client_options.verify_peer = true;
  auto client_context = Context::client(client_options);
  EXPECT_TRUE(client_context.has_value());
  if (!client_context) {
    return;
  }

  EventLoopThread loop_thread({}, "https-timeout-server");
  auto* loop = loop_thread.start_loop().value();

  http::HttpServer::Options http_options;
  http_options.connection_filter_factory =
      make_server_filter_factory(*server_context);
  http::HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpsTimeoutServer",
                          std::move(http_options));
  server.tcp_server().set_error_handler([](const Error&) {});
  server.add_route("/slow", [](const http::HttpRequest&, http::HttpResponse& response) {
    std::this_thread::sleep_for(300ms);
    response.body = "late";
  });
  EXPECT_TRUE(server.start());

  http::HttpClientOptions client_http_options;
  client_http_options.transport_factory =
      make_http_transport_factory(*client_context);
  client_http_options.read_timeout = 100ms;
  http::HttpClient client(std::move(client_http_options));
  auto response = client.get(
      "https://127.0.0.1:" + std::to_string(server.listen_address().port()) +
      "/slow");
  EXPECT_FALSE(response.has_value());
  if (!response) {
    EXPECT_EQ(response.error().code(), make_error_code(errc::k_timeout));
  }

  server.stop();
}

TEST(Tls, HttpsRejectsPlaintextAndBadHostname) {
  ContextOptions server_options;
  server_options.cert_file = cert_path();
  server_options.key_file = key_path();
  server_options.verify_peer = false;
  auto server_context = Context::server(server_options);
  EXPECT_TRUE(server_context.has_value());
  if (!server_context) {
    return;
  }

  ContextOptions client_options;
  client_options.ca_file = cert_path();
  client_options.verify_peer = true;
  auto client_context = Context::client(client_options);
  EXPECT_TRUE(client_context.has_value());
  if (!client_context) {
    return;
  }

  EventLoopThread loop_thread({}, "https-reject-server");
  auto* loop = loop_thread.start_loop().value();

  http::HttpServer::Options http_options;
  http_options.connection_filter_factory =
      make_server_filter_factory(*server_context);
  http::HttpServer server(loop, InetAddress("127.0.0.1", 0), "HttpsRejectServer",
                          std::move(http_options));
  server.tcp_server().set_error_handler([](const Error&) {});
  server.add_route("/ping", [](const http::HttpRequest&, http::HttpResponse& response) {
    response.body = "pong";
  });
  EXPECT_TRUE(server.start());

  const std::string port = std::to_string(server.listen_address().port());

  http::HttpClient plain_client;
  auto plain_response = plain_client.get("http://127.0.0.1:" + port + "/ping");
  EXPECT_FALSE(plain_response.has_value());

  auto wrong_name = TlsStream::connect(*client_context, server.listen_address(),
                                       "wrong.example", 2s);
  EXPECT_FALSE(wrong_name.has_value());
  if (!wrong_name) {
    EXPECT_EQ(wrong_name.error().code(), make_error_code(errc::k_handshake_failed));
  }

  http::HttpClientOptions client_http_options;
  client_http_options.transport_factory =
      make_http_transport_factory(*client_context);
  http::HttpClient client(std::move(client_http_options));
  auto response = client.get("https://127.0.0.1:" + port + "/ping");
  EXPECT_TRUE(response.has_value());
  if (response) {
    EXPECT_EQ(response->status, 200);
    EXPECT_EQ(response->body, std::string("pong"));
  }

  server.stop();
}

TEST(Tls, WssClientServerEcho) {
  ContextOptions server_options;
  server_options.cert_file = cert_path();
  server_options.key_file = key_path();
  server_options.verify_peer = false;
  auto server_context = Context::server(server_options);
  EXPECT_TRUE(server_context.has_value());
  if (!server_context) {
    return;
  }

  ContextOptions client_options;
  client_options.ca_file = cert_path();
  client_options.verify_peer = true;
  auto client_context = Context::client(client_options);
  EXPECT_TRUE(client_context.has_value());
  if (!client_context) {
    return;
  }

  EventLoopThread loop_thread({}, "wss-test-server");
  auto* loop = loop_thread.start_loop().value();

  http::WebSocketServer::Options ws_options;
  ws_options.path = "/ws";
  ws_options.connection_filter_factory =
      make_server_filter_factory(*server_context);
  http::WebSocketServer server(loop, InetAddress("127.0.0.1", 0), "WssTestServer",
                               std::move(ws_options));
  server.tcp_server().set_error_handler([](const Error&) {});
  server.set_message_handler([](const http::WebSocketConnection::Ptr& connection,
                                const http::WebSocketMessage& message) {
    if (message.binary) {
      connection->send_binary(message.data);
    } else {
      connection->send_text(message.data);
    }
  });
  EXPECT_TRUE(server.start());

  http::WebSocketClientOptions ws_client_options;
  ws_client_options.transport_factory =
      make_websocket_transport_factory(*client_context);
  http::WebSocketClient client(std::move(ws_client_options));
  const std::string url =
      "wss://127.0.0.1:" + std::to_string(server.listen_address().port()) + "/ws";
  EXPECT_TRUE(client.connect(url).has_value());
  EXPECT_TRUE(client.connected());

  EXPECT_TRUE(client.send_text("hello wss").has_value());
  auto received = client.receive();
  EXPECT_TRUE(received.has_value());
  EXPECT_TRUE(received->has_value());
  if (received && *received) {
    EXPECT_FALSE(received->value().binary);
    EXPECT_EQ(received->value().data, std::string("hello wss"));
  }

  std::string binary(128 * 1024, '\0');
  for (std::size_t i = 0; i < binary.size(); ++i) {
    binary[i] = static_cast<char>(i & 0xFF);
  }
  EXPECT_TRUE(client.send_binary(binary).has_value());
  received = client.receive();
  EXPECT_TRUE(received.has_value());
  EXPECT_TRUE(received->has_value());
  if (received && *received) {
    EXPECT_TRUE(received->value().binary);
    EXPECT_EQ(received->value().data.size(), binary.size());
    EXPECT_TRUE(received->value().data == binary);
  }

  client.close(1000, "done");
  EXPECT_FALSE(client.connected());
  server.stop();
}
