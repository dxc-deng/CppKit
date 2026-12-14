#include "TestHarness.h"

#include <cppkit/net/UnixAddress.h>
#include <cppkit/net/UnixSocket.h>

#include <chrono>
#include <atomic>
#include <filesystem>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using cppkit::net::io_size;
using cppkit::net::UnixAddress;
using cppkit::net::UnixSocket;

namespace {

std::filesystem::path make_socket_path() {
  static std::atomic<int> counter{0};
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() /
         ("cppkit_unix_" + std::to_string(stamp) + "_" +
          std::to_string(counter.fetch_add(1)) + ".sock");
}

cppkit::Result<io_size> receive_with_retry(UnixSocket& socket, void* data,
                                           std::size_t len) {
  for (int i = 0; i < 2000; ++i) {
    auto result = socket.receive(data, len);
    if (!result) {
      return std::unexpected(result.error());
    }
    if (result->has_value()) {
      return **result;
    }
    std::this_thread::sleep_for(1ms);
  }
  return cppkit::fail(cppkit::errc::k_timeout, "Unix socket receive timed out");
}

}  // namespace

TEST(UnixSocket, LoopbackRoundTrip) {
  const std::filesystem::path path = make_socket_path();
  std::error_code error;
  std::filesystem::remove(path, error);

  {
    UnixSocket listener;
    listener.bind(UnixAddress(path.string()));
    listener.listen(4);

    UnixSocket client;
    EXPECT_TRUE(client.connect(UnixAddress(path.string())).has_value());

    UnixSocket accepted;
    for (int i = 0; i < 2000; ++i) {
      accepted = listener.accept();
      if (accepted.valid()) {
        break;
      }
      std::this_thread::sleep_for(1ms);
    }
    EXPECT_TRUE(accepted.valid());

    const std::string message = "hello unix socket";
    auto sent = client.send(message);
    EXPECT_TRUE(sent.has_value());
    EXPECT_EQ(*sent, static_cast<cppkit::net::io_size>(message.size()));

    char buffer[128] = {};
    auto received_result = receive_with_retry(accepted, buffer, sizeof(buffer));
    EXPECT_TRUE(received_result.has_value());
    const cppkit::net::io_size received = received_result.value_or(0);
    EXPECT_EQ(received, static_cast<cppkit::net::io_size>(message.size()));
    EXPECT_EQ(std::string(buffer, static_cast<std::size_t>(received)), message);
    const UnixAddress local = listener.local_address();
    EXPECT_EQ(local.path(), path.string());
  }

  std::filesystem::remove(path, error);
}
