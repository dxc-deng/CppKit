#include <cppkit/log/Logger.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>

#include <chrono>
#include <cstdint>
#include <exception>
#include <string>

using namespace std::chrono_literals;

int main(int argc, char* argv[]) {
  if (argc < 3) {
    cppkit::log::error("usage: {} <ip> <port> [message]", argv[0]);
    return 1;
  }

  const std::string ip = argv[1];
  uint16_t port = 0;
  try {
    port = static_cast<uint16_t>(std::stoi(argv[2]));
  } catch (const std::exception& ex) {
    cppkit::log::error("invalid port: {}", ex.what());
    return 1;
  }
  const std::string message = argc > 3 ? argv[3] : "hello cppkit";

  cppkit::net::EventLoop loop;
  cppkit::net::TcpClient client(&loop, cppkit::net::InetAddress(ip, port), "EchoClient");

  bool success = false;
  cppkit::net::TimerId timeout = loop.run_after(5s, [&] {
    if (!success) {
      cppkit::log::error("connect or echo timed out");
      loop.quit();
    }
  });

  client.set_connection_callback([&](const cppkit::net::TcpConnectionPtr& connection) {
    if (connection->connected()) {
      cppkit::log::info("connected to {}", connection->peer_address().to_ip_port());
      connection->send(message);
    } else {
      cppkit::log::info("disconnected");
    }
  });
  client.set_message_callback([&](const cppkit::net::TcpConnectionPtr&,
                                cppkit::net::Buffer* buffer, cppkit::net::ReceiveTime) {
    cppkit::log::info("echo: {}", buffer->retrieve_all_as_string());
    success = true;
    timeout.cancel();
    loop.quit();
  });
  client.set_error_handler([&](const cppkit::Error& error) {
    cppkit::log::error("connect failed: {}", error.message());
    loop.quit();
  });

  client.connect();
  loop.loop();
  return success ? 0 : 1;
}