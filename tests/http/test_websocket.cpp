#include "TestHarness.h"

#include <cppkit/http/WebSocket.h>
#include <cppkit/http/WebSocketClient.h>
#include <cppkit/http/WebSocketFrame.h>
#include <cppkit/http/WebSocketServer.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>

#include <chrono>
#include <future>
#include <memory>
#include <string>

using namespace std::chrono_literals;
using namespace cppkit::http;
using cppkit::net::EventLoopThread;
using cppkit::net::InetAddress;

TEST(WebSocket, AcceptKeyMatchesRfcVector) {
  EXPECT_EQ(websocket_accept_key("dGhlIHNhbXBsZSBub25jZQ=="),
            std::string("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
}

TEST(WebSocket, MaskedFrameRoundTrip) {
  WebSocketFrameParser parser(true);
  const std::string frame =
      websocket_encode_frame(WebSocketOpcode::k_text, "hello", true, true);

  EXPECT_TRUE(parser.feed(frame) == WebSocketFrameParser::Result::k_ok);
  EXPECT_TRUE(parser.has_message());
  WebSocketMessage message = parser.take_message();
  EXPECT_FALSE(message.binary);
  EXPECT_EQ(message.data, std::string("hello"));
}

TEST(WebSocket, FragmentedMessage) {
  WebSocketFrameParser parser(true);
  const std::string first =
      websocket_encode_frame(WebSocketOpcode::k_text, "hel", false, true);
  const std::string second =
      websocket_encode_frame(WebSocketOpcode::k_continuation, "lo", true, true);

  EXPECT_TRUE(parser.feed(first) == WebSocketFrameParser::Result::k_ok);
  EXPECT_FALSE(parser.has_message());
  EXPECT_TRUE(parser.feed(second) == WebSocketFrameParser::Result::k_ok);
  EXPECT_TRUE(parser.has_message());
  EXPECT_EQ(parser.take_message().data, std::string("hello"));
}

TEST(WebSocket, ControlFrames) {
  WebSocketFrameParser parser(true);
  const std::string ping =
      websocket_encode_frame(WebSocketOpcode::k_ping, "ping", true, true);

  EXPECT_TRUE(parser.feed(ping) == WebSocketFrameParser::Result::k_ok);
  EXPECT_TRUE(parser.has_control());
  WebSocketControl control = parser.take_control();
  EXPECT_TRUE(control.opcode == WebSocketOpcode::k_ping);
  EXPECT_EQ(control.payload, std::string("ping"));
}

TEST(WebSocket, RejectsUnmaskedClientFrame) {
  WebSocketFrameParser parser(true);
  const std::string frame =
      websocket_encode_frame(WebSocketOpcode::k_text, "hello", true, false);
  EXPECT_TRUE(parser.feed(frame) == WebSocketFrameParser::Result::k_error);
}

TEST(WebSocket, RejectsInvalidUtf8Text) {
  WebSocketFrameParser parser(true);
  const std::string invalid(1, static_cast<char>(0xFF));
  const std::string frame =
      websocket_encode_frame(WebSocketOpcode::k_text, invalid, true, true);
  EXPECT_TRUE(parser.feed(frame) == WebSocketFrameParser::Result::k_error);
}

TEST(WebSocket, RejectsInvalidCloseCode) {
  WebSocketFrameParser parser(true);
  std::string payload;
  payload.push_back(static_cast<char>(0x03));
  payload.push_back(static_cast<char>(0xED));  // 1005 is not allowed on the wire.
  const std::string frame =
      websocket_encode_frame(WebSocketOpcode::k_close, payload, true, true);
  EXPECT_TRUE(parser.feed(frame) == WebSocketFrameParser::Result::k_error);
}

TEST(WebSocketServer, SubprotocolNegotiation) {
  EventLoopThread loop_thread({}, "ws-protocol-server");
  auto* loop = loop_thread.start_loop().value();

  WebSocketServer::Options options;
  options.path = "/ws";
  options.subprotocols = {"chat", "superchat"};
  WebSocketServer server(loop, InetAddress("127.0.0.1", 0), "WsProtocolServer", options);

  std::promise<std::string> protocol;
  auto protocol_future = protocol.get_future();
  server.set_open_handler([&](const WebSocketConnection::Ptr& connection) {
    protocol.set_value(connection->protocol());
  });
  EXPECT_TRUE(server.start());

  WebSocketClientOptions client_options;
  client_options.subprotocols = {"superchat", "chat"};
  WebSocketClient client(client_options);
  EXPECT_TRUE(client.connect("ws://127.0.0.1:" +
                             std::to_string(server.listen_address().port()) + "/ws")
                  .has_value());

  EXPECT_EQ(client.protocol(), std::string("chat"));
  EXPECT_EQ(protocol_future.get(), std::string("chat"));
  client.close();
  server.stop();
}

TEST(WebSocketServer, EchoTextAndBinary) {
  EventLoopThread loop_thread({}, "ws-test-server");
  auto* loop = loop_thread.start_loop().value();

  WebSocketServer::Options options;
  options.path = "/ws";
  WebSocketServer server(loop, InetAddress("127.0.0.1", 0), "WsTestServer", options);

  std::promise<void> opened;
  auto opened_future = opened.get_future();
  server.set_open_handler(
      [&](const WebSocketConnection::Ptr&) { opened.set_value(); });
  server.set_message_handler([](const WebSocketConnection::Ptr& connection,
                                const WebSocketMessage& message) {
    if (message.binary) {
      connection->send_binary(message.data);
    } else {
      connection->send_text(message.data);
    }
  });
  EXPECT_TRUE(server.start());

  WebSocketClient client;
  const std::string url =
      "ws://127.0.0.1:" + std::to_string(server.listen_address().port()) + "/ws";
  EXPECT_TRUE(client.connect(url).has_value());
  EXPECT_TRUE(client.connected());
  EXPECT_TRUE(opened_future.wait_for(5s) == std::future_status::ready);

  EXPECT_TRUE(client.send_text("hello websocket").has_value());
  auto received = client.receive();
  EXPECT_TRUE(received.has_value());
  EXPECT_TRUE(received->has_value());
  EXPECT_FALSE(received->value().binary);
  EXPECT_EQ(received->value().data, std::string("hello websocket"));

  EXPECT_TRUE(client.send_binary(std::string("\x00\x01\x02", 3)).has_value());
  received = client.receive();
  EXPECT_TRUE(received.has_value());
  EXPECT_TRUE(received->has_value());
  EXPECT_TRUE(received->value().binary);
  EXPECT_EQ(received->value().data, std::string("\x00\x01\x02", 3));

  EXPECT_TRUE(client.ping("ping").has_value());
  EXPECT_TRUE(client.send_text("after ping").has_value());
  received = client.receive();
  EXPECT_TRUE(received.has_value());
  EXPECT_TRUE(received->has_value());
  EXPECT_EQ(received->value().data, std::string("after ping"));

  client.close();
  EXPECT_FALSE(client.connected());
  server.stop();
}

TEST(WebSocketServer, DestroyWithOpenConnection) {
  EventLoopThread loop_thread({}, "ws-destroy-server");
  auto* loop = loop_thread.start_loop().value();

  auto server = std::make_unique<WebSocketServer>(
      loop, InetAddress("127.0.0.1", 0), "WsDestroyServer");
  std::promise<void> opened;
  auto opened_future = opened.get_future();
  server->set_open_handler(
      [&](const WebSocketConnection::Ptr&) { opened.set_value(); });
  EXPECT_TRUE(server->start());

  WebSocketClient client;
  EXPECT_TRUE(client.connect("ws://127.0.0.1:" +
                             std::to_string(server->listen_address().port()) + "/")
                  .has_value());
  EXPECT_TRUE(client.connected());
  EXPECT_TRUE(opened_future.wait_for(5s) == std::future_status::ready);

  // Destroying the server with a live connection must shut it down safely.
  server.reset();
  auto closed = client.receive();
  EXPECT_TRUE(closed.has_value());
  EXPECT_FALSE(closed->has_value());
}

TEST(WebSocketClient, WssWithoutTransportFactoryIsUnsupported) {
  WebSocketClient client;
  auto status = client.connect("wss://127.0.0.1:1/");
  EXPECT_FALSE(status.has_value());
  if (!status) {
    EXPECT_EQ(status.error().code(),
              cppkit::make_error_code(cppkit::errc::k_unsupported));
  }
}
