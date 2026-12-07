#include "LogTestHelpers.h"

#include <chrono>
#include <string>

using namespace cppkit::log;
using namespace cppkit::test::logtest;

TEST(Log, FormatterSupportsMetadataTokens) {
  LogRecord record = make_record(LogLevel::k_warn, "hello world");
  record.thread_id = 77;
  record.thread_name = "worker-1";
  record.file = "/tmp/source/Widget.cpp";
  record.function = "do_work";
  record.line = 42;

  Formatter formatter("[%l] %t %n %s:%# %! %v %% %x");
  EXPECT_EQ(formatter.format(record),
            std::string("[WARN] 77 worker-1 Widget.cpp:42 do_work hello world % %x"));
}

TEST(Log, FormatterColorizesLevel) {
  LogRecord record = make_record(LogLevel::k_error, "boom");
  Formatter formatter("%l %v");
  EXPECT_EQ(formatter.format(record, false), std::string("ERROR boom"));
  EXPECT_TRUE(formatter.format(record, true).find("\x1b[31mERROR\x1b[0m") != std::string::npos);
}

TEST(Log, FormatterSubsecondTokens) {
  LogRecord record = make_record(LogLevel::k_info, "time");
  // system_clock's resolution is nanoseconds on Linux but 100ns on Windows.
  // Use a millisecond-aligned timestamp so the expected tokens are identical
  // on every platform.
  record.time = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
      std::chrono::system_clock::from_time_t(1700000000) + std::chrono::milliseconds(123));

  Formatter formatter("%Y-%m-%d %H:%M:%S.%e %f %F");
  const std::string line = formatter.format(record);
  EXPECT_EQ(line.size(), std::size_t(40));
  EXPECT_EQ(line[4], '-');
  EXPECT_EQ(line[7], '-');
  EXPECT_EQ(line[10], ' ');
  EXPECT_EQ(line[13], ':');
  EXPECT_EQ(line[16], ':');
  EXPECT_EQ(line[19], '.');
  EXPECT_EQ(line.substr(20, 3), std::string("123"));
  EXPECT_EQ(line.substr(24, 6), std::string("123000"));
  EXPECT_EQ(line.substr(31, 9), std::string("123000000"));
}
