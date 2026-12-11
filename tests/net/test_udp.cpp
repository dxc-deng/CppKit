#include "TestHarness.h"

#include <cppkit/net/UdpSocket.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using cppkit::net::InetAddress;
using cppkit::net::io_size;
using cppkit::net::UdpSocket;

namespace {

io_size receive_with_retry(UdpSocket& socket, void* data, std::size_t len,
                           InetAddress* peer) {
  io_size result = -1;
  for (int i = 0; i < 2000; ++i) {
    result = socket.receive_from(data, len, peer);
    if (result >= 0) {
      break;
    }
    std::this_thread::sleep_for(1ms);
  }
  return result;
}

}  // namespace

TEST(UdpSocket, LoopbackRoundTrip) {
  UdpSocket receiver(AF_INET);
  receiver.set_reuse_addr(true);
  receiver.bind(InetAddress("127.0.0.1", 0));

  UdpSocket sender(AF_INET);
  sender.bind(InetAddress("127.0.0.1", 0));

  const InetAddress destination = receiver.local_address();
  const std::string message = "hello udp";
  EXPECT_EQ(sender.send_to(message, destination), static_cast<io_size>(message.size()));

  char buffer[128] = {};
  InetAddress peer;
  const io_size received = receive_with_retry(receiver, buffer, sizeof(buffer), &peer);
  EXPECT_EQ(received, static_cast<io_size>(message.size()));
  EXPECT_EQ(std::string(buffer, static_cast<std::size_t>(received)), message);
  EXPECT_EQ(peer.ip(), std::string("127.0.0.1"));
  EXPECT_EQ(peer.port(), sender.local_address().port());
}

TEST(UdpSocket, IPv6LoopbackRoundTrip) {
  UdpSocket receiver(AF_INET6);
  receiver.bind(InetAddress("::1", 0));

  UdpSocket sender(AF_INET6);
  sender.bind(InetAddress("::1", 0));

  const std::string message = "hello udp6";
  EXPECT_EQ(sender.send_to(message, receiver.local_address()),
            static_cast<io_size>(message.size()));

  char buffer[128] = {};
  InetAddress peer;
  const io_size received = receive_with_retry(receiver, buffer, sizeof(buffer), &peer);
  EXPECT_EQ(received, static_cast<io_size>(message.size()));
  EXPECT_EQ(std::string(buffer, static_cast<std::size_t>(received)), message);
  EXPECT_EQ(peer.family(), AF_INET6);
}
