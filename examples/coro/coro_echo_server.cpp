#include <cppkit/log/Logger.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/net/CoroServer.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <string>

namespace {

using cppkit::net::CoroConnection;
using cppkit::coro::Task;

Task<void> echo(CoroConnection::Ptr connection) {
  cppkit::net::Buffer buffer;
  while (true) {
    const size_t bytes = co_await connection->read(buffer);
    if (bytes == 0) {
      break;
    }
    co_await connection->write(buffer.view());
    buffer.retrieve_all();
  }
}

}  // namespace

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
    cppkit::net::CoroServer server(&loop, cppkit::net::InetAddress("0.0.0.0", port),
                                    "CoroEchoServer");
    server.set_thread_num(threads);
    server.set_handler(echo);

    cppkit::log::info("CoroEchoServer listening on {} with {} I/O thread(s)",
                      server.listen_address().to_ip_port(), threads);
    server.start();
    loop.loop();
  } catch (const std::exception& ex) {
    cppkit::log::error("server failed: {}", ex.what());
    return 1;
  }

  return 0;
}