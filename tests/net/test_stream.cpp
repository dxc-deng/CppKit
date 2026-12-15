#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/Stream.h>

#include <array>
#include <chrono>
#include <string_view>

using namespace cppkit::net;
using namespace std::chrono_literals;

TEST(Stream, TcpStreamReadWriteAndClose) {
  socket_t read_end = k_invalid_socket;
  socket_t write_end = k_invalid_socket;
  sockets::create_wakeup_pair(&read_end, &write_end);

  TcpStream reader(Socket(read_end), 500ms);
  TcpStream writer(Socket(write_end), 500ms);
  EXPECT_TRUE(reader.valid());
  EXPECT_TRUE(writer.valid());

  EXPECT_TRUE(writer.write_all("hello stream").has_value());

  std::array<char, 64> buffer{};
  auto read_result = reader.read(buffer.data(), buffer.size());
  EXPECT_TRUE(read_result.has_value());
  EXPECT_EQ(*read_result, std::size_t{12});
  EXPECT_TRUE(std::string_view(buffer.data(), *read_result) == "hello stream");

  reader.close();
  EXPECT_FALSE(reader.valid());
  auto closed = reader.read(buffer.data(), buffer.size());
  EXPECT_FALSE(closed.has_value());
  EXPECT_EQ(closed.error().code(), cppkit::make_error_code(cppkit::errc::k_closed));
}

TEST(Stream, ReadTimeout) {
  socket_t read_end = k_invalid_socket;
  socket_t write_end = k_invalid_socket;
  sockets::create_wakeup_pair(&read_end, &write_end);

  TcpStream reader(Socket(read_end), 50ms);
  TcpStream writer(Socket(write_end), 50ms);

  char byte = 0;
  auto result = reader.read(&byte, 1);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), cppkit::make_error_code(cppkit::errc::k_timeout));
}

TEST(Stream, AdapterNullConnectionIsClosed) {
  CoroConnectionStream stream(nullptr);
  EXPECT_TRUE(stream.closed());
}
