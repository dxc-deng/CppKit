#include "LogTestHelpers.h"

#include <cstdio>
#include <filesystem>
#include <string>

using namespace cppkit::log;
using namespace cppkit::test::logtest;

TEST(Log, ConsoleSinkWritesToStream) {
  std::FILE* file = std::tmpfile();
  EXPECT_TRUE(file != nullptr);
  if (file == nullptr) {
    return;
  }

  {
    ConsoleSink sink(file, ColorMode::k_never, true);
    sink.set_pattern("%l %v");
    sink.log(make_record(LogLevel::k_info, "console"));
    sink.flush();
  }

  std::rewind(file);
  char buffer[256] = {};
  const std::size_t read = std::fread(buffer, 1, sizeof(buffer) - 1, file);
  buffer[read] = '\0';
  std::fclose(file);

  EXPECT_EQ(std::string(buffer), std::string("INFO console\n"));
}

TEST(Log, FileSinkWritesAndFlushes) {
  TempDir directory;
  const std::filesystem::path path = directory.path() / "nested" / "app.log";

  FileSink sink(path.string(), true, true, false, true);
  EXPECT_TRUE(sink.is_open());
  sink.set_pattern("%l %v");
  sink.log(make_record(LogLevel::k_info, "first"));
  sink.log(make_record(LogLevel::k_warn, "second"));
  sink.flush();

  const std::string contents = read_file(path);
  EXPECT_TRUE(contents.find("INFO first\n") != std::string::npos);
  EXPECT_TRUE(contents.find("WARN second\n") != std::string::npos);
}

TEST(Log, FileSinkReportsOpenFailureWithoutThrowing) {
  TempDir directory;
  const std::filesystem::path path = directory.path() / "missing" / "app.log";

  FileSink sink(path.string(), false, false, false);
  EXPECT_FALSE(sink.is_open());
  sink.set_pattern("%v");
  sink.log(make_record(LogLevel::k_info, "dropped"));
}

TEST(Log, RotatingFileSinkKeepsBoundedBackups) {
  TempDir directory;
  const std::filesystem::path active = directory.path() / "app.log";

  RotatingFileSink sink(active.string(), 128, 3, true, false, true);
  EXPECT_TRUE(sink.is_open());
  sink.set_pattern("%v");

  for (int i = 0; i < 80; ++i) {
    char message[32] = {};
    (void)std::snprintf(message, sizeof(message), "rotating-%03d", i);
    sink.log(make_record(LogLevel::k_info, message));
  }
  sink.flush();

  const std::filesystem::path first = directory.path() / "app.1.log";
  const std::filesystem::path second = directory.path() / "app.2.log";
  const std::filesystem::path third = directory.path() / "app.3.log";

  EXPECT_TRUE(std::filesystem::exists(active));
  EXPECT_TRUE(std::filesystem::exists(first));
  EXPECT_TRUE(std::filesystem::exists(second));
  EXPECT_FALSE(std::filesystem::exists(third));

  const std::string active_contents = read_file(active);
  EXPECT_TRUE(active_contents.find("rotating-079") != std::string::npos);
  const std::size_t total = count_lines(active_contents) + count_lines(read_file(first)) +
                            count_lines(read_file(second));
  EXPECT_TRUE(total > 0);
  EXPECT_TRUE(total < 80);
  EXPECT_TRUE(std::filesystem::file_size(active) <= 128);
}
