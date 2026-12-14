#include "TestHarness.h"

#include <cppkit/ThreadPool.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/SocketsOps.h>

#include <stdexcept>
#include <string>

using cppkit::ThreadPool;
using cppkit::net::InetAddress;

TEST(InetAddress, Construction) {
  const InetAddress address("127.0.0.1", 8080);
  EXPECT_EQ(address.ip(), std::string("127.0.0.1"));
  EXPECT_EQ(address.port(), uint16_t{8080});
  EXPECT_EQ(address.to_ip_port(), std::string("127.0.0.1:8080"));
}

TEST(InetAddress, DefaultIsAnyAddress) {
  const InetAddress address;
  EXPECT_EQ(address.ip(), std::string("0.0.0.0"));
  EXPECT_EQ(address.port(), uint16_t{0});
}

TEST(InetAddress, Equality) {
  const InetAddress first("192.168.1.10", 9000);
  const InetAddress second("192.168.1.10", 9000);
  const InetAddress third("192.168.1.11", 9000);
  EXPECT_TRUE(first == second);
  EXPECT_TRUE(first != third);
}

TEST(InetAddress, InvalidAddressThrows) {
  bool threw = false;
  try {
    const InetAddress address("not-an-ip", 80);
    EXPECT_EQ(address.port(), uint16_t{80});
  } catch (const std::invalid_argument&) {
    threw = true;
  }
  EXPECT_TRUE(threw);
}

TEST(InetAddress, SockAddrRoundTrip) {
  const InetAddress original("10.0.0.7", 65000);
  const InetAddress copy(original.get_sock_addr(), original.length());
  EXPECT_EQ(copy.ip(), std::string("10.0.0.7"));
  EXPECT_EQ(copy.port(), uint16_t{65000});
}

TEST(InetAddress, IPv6ConstructionAndEquality) {
  const InetAddress address("::1", 8080);
  EXPECT_EQ(address.family(), AF_INET6);
  EXPECT_EQ(address.ip(), std::string("::1"));
  EXPECT_EQ(address.port(), uint16_t{8080});
  EXPECT_EQ(address.to_ip_port(), std::string("[::1]:8080"));

  const InetAddress same("::1", 8080);
  const InetAddress different("::2", 8080);
  EXPECT_TRUE(address == same);
  EXPECT_TRUE(address != different);

  const InetAddress copy(address.get_sock_addr(), address.length());
  EXPECT_TRUE(address == copy);
}

TEST(InetAddress, ResolveAsync) {
  ThreadPool pool(1);
  auto future = InetAddress::resolve_async(pool, "localhost", 80);
  auto result = future.get();
  EXPECT_TRUE(result.has_value());
  if (result) {
    EXPECT_EQ(result->port(), uint16_t{80});
    EXPECT_FALSE(result->ip().empty());
  }
}

TEST(InetAddress, IPv6SocketBind) {
  const cppkit::net::socket_t fd = cppkit::net::sockets::create_nonblocking(AF_INET6);
  cppkit::net::sockets::bind(fd, InetAddress("::1", 0));
  cppkit::net::sockets::listen(fd, 1);

  const InetAddress bound = cppkit::net::sockets::get_local_addr(fd);
  EXPECT_EQ(bound.family(), AF_INET6);
  EXPECT_TRUE(bound.port() != 0);

  cppkit::net::sockets::close(fd);
}