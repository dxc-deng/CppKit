#include <cppkit/http/WebSocketServer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>

#include <iostream>

int main() {
  cppkit::net::EventLoop loop;

  cppkit::http::WebSocketServer::Options options;
  options.path = "/ws";
  cppkit::http::WebSocketServer server(
      &loop, cppkit::net::InetAddress("0.0.0.0", 8090), "WsExample", options);

  server.set_open_handler([&](const cppkit::http::WebSocketConnection::Ptr& connection) {
    std::cout << "WebSocket connected: " << connection->request().target << '\n';
  });

  server.set_message_handler(
      [](const cppkit::http::WebSocketConnection::Ptr& connection,
         const cppkit::http::WebSocketMessage& message) {
        if (message.binary) {
          connection->send_binary(message.data);
        } else {
          connection->send_text(message.data);
        }
      });

  server.set_close_handler([](const cppkit::http::WebSocketConnection::Ptr&,
                              std::uint16_t code, std::string_view reason) {
    std::cout << "WebSocket closed: " << code << " " << reason << '\n';
  });

  if (!server.start()) {
    std::cerr << "failed to start WebSocket server\n";
    return 1;
  }

  std::cout << "WebSocket server listening on " << server.listen_address().to_ip_port()
            << " path /ws\n";
  loop.loop();
  server.stop();
}
