#include <cppkit/log/Logger.h>
#include <cppkit/net/CoroClient.h>
#include <cppkit/net/CoroConnection.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>

#include <cstdint>
#include <exception>
#include <string>

namespace {

using cppkit::net::CoroClient;
using cppkit::coro::Task;

Task<void> run_client(cppkit::net::EventLoop* loop, CoroClient::Ptr client, std::string message,
                     bool& success) {
  try {
    auto connection = co_await client->connect();
    co_await connection->write(message);

    cppkit::net::Buffer buffer;
    const size_t bytes = co_await connection->read(buffer);
    if (bytes > 0) {
      cppkit::log::info("echo: {}", buffer.retrieve_all_as_string());
      success = true;
    }
    client->disconnect();
  } catch (const std::exception& ex) {
    cppkit::log::error("coroutine client failed: {}", ex.what());
  }
  loop->quit();
}

}  // namespace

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
  auto client = CoroClient::create(&loop, cppkit::net::InetAddress(ip, port), "CoroEchoClient");

  bool success = false;
  cppkit::coro::spawn(&loop, run_client(&loop, client, message, success));
  loop.loop();
  return success ? 0 : 1;
}