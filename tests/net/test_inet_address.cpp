#include "TestHarness.h"

#include <cppkit/net/InetAddress.h>

#include <stdexcept>
#include <string>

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
  const InetAddress copy(original.get_sock_addr());
  EXPECT_EQ(copy.ip(), std::string("10.0.0.7"));
  EXPECT_EQ(copy.port(), uint16_t{65000});
}