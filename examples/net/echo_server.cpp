#include <cppkit/log/Logger.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <string>

int main(int argc, char* argv[]) {
  uint16_t port = 9000;
  int threads = 2;

  try {
    if (argc > 1) {
      port = static_cast<uint16_t>(std::stoi(argv[1]));
    }
    if (argc > 2) {
      threads = std::stoi(argv[2]);
    }
  } catch (const std::exception& ex) {
    cppkit::log::error("invalid arguments: {}", ex.what());
    return 1;
  }

  try {
    cppkit::net::EventLoop loop;
    cppkit::net::TcpServer server(&loop, cppkit::net::InetAddress("0.0.0.0", port),
                                  "EchoServer");
    server.set_thread_num(threads);

    server.set_connection_callback([](const cppkit::net::TcpConnectionPtr& connection) {
      if (connection->connected()) {
        cppkit::log::info("{} {} -> {} UP", connection->name(),
                          connection->peer_address().to_ip_port(),
                          connection->local_address().to_ip_port());
      } else {
        cppkit::log::info("{} {} DOWN", connection->name(),
                          connection->peer_address().to_ip_port());
      }
    });
    server.set_message_callback([](const cppkit::net::TcpConnectionPtr& connection,
                                 cppkit::net::Buffer* buffer, cppkit::net::ReceiveTime) {
      connection->send(buffer);
    });

    cppkit::log::info("EchoServer listening on {} with {} I/O thread(s)",
                      server.listen_address().to_ip_port(), threads);
    server.start();
    loop.loop();
  } catch (const std::exception& ex) {
    cppkit::log::error("server failed: {}", ex.what());
    return 1;
  }

  return 0;
}