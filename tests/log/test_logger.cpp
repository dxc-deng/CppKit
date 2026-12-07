#include "LogTestHelpers.h"

#include <cppkit/Version.h>

#include <atomic>
#include <cerrno>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace cppkit::log;
using namespace cppkit::test::logtest;

TEST(Log, LevelNamesAndParsing) {
  EXPECT_EQ(log_level_name(LogLevel::k_trace), std::string_view("TRACE"));
  EXPECT_EQ(log_level_name(LogLevel::k_warn), std::string_view("WARN"));
  EXPECT_EQ(log_level_name(LogLevel::k_off), std::string_view("OFF"));

  const auto debug = parse_log_level("DeBuG");
  EXPECT_TRUE(debug.has_value());
  EXPECT_TRUE(debug.has_value() && *debug == LogLevel::k_debug);

  const auto warning = parse_log_level("warning");
  EXPECT_TRUE(warning.has_value());
  EXPECT_TRUE(warning.has_value() && *warning == LogLevel::k_warn);

  EXPECT_FALSE(parse_log_level("verbose").has_value());
}

TEST(Log, LoggerFiltersByLevel) {
  LoggerGuard guard;
  std::shared_ptr<Logger> logger = guard.logger();
  logger->clear_sinks();

  std::mutex mutex;
  std::vector<std::string> lines;
  logger->add_sink(std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.emplace_back(line);
      }));
  logger->set_pattern("%v");
  logger->set_level(LogLevel::k_warn);

  cppkit::log::debug("debug");
  cppkit::log::warn("warn");
  cppkit::log::error("error");
  logger->flush();

  std::lock_guard<std::mutex> lock(mutex);
  EXPECT_EQ(lines.size(), std::size_t(2));
  if (lines.size() == 2) {
    EXPECT_EQ(lines[0], std::string("warn"));
    EXPECT_EQ(lines[1], std::string("error"));
  }
}

TEST(Log, SyserrIncludesErrnoDetail) {
  LoggerGuard guard;
  std::shared_ptr<Logger> logger = guard.logger();
  logger->clear_sinks();

  std::mutex mutex;
  std::string captured;
  logger->add_sink(std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view line) {
        std::lock_guard<std::mutex> lock(mutex);
        captured.assign(line);
      }));
  logger->set_pattern("%v");
  logger->set_level(LogLevel::k_error);

  errno = ENOENT;
  cppkit::log::syserr("open failed");
  logger->flush();

  std::lock_guard<std::mutex> lock(mutex);
  EXPECT_TRUE(captured.find("open failed") != std::string::npos);
  EXPECT_TRUE(captured.find("errno=" + std::to_string(ENOENT)) != std::string::npos);
}

TEST(Log, ConcurrentLoggingDeliversEveryRecord) {
  LoggerGuard guard;
  std::shared_ptr<Logger> logger = guard.logger();
  logger->clear_sinks();

  std::atomic<int> count{0};
  logger->add_sink(std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view) {
        count.fetch_add(1, std::memory_order_relaxed);
      }));
  logger->set_pattern("%v");
  logger->set_level(LogLevel::k_info);

  constexpr int kThreads = 8;
  constexpr int kMessagesPerThread = 1000;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([] {
      for (int message = 0; message < 1000; ++message) {
        cppkit::log::info("concurrent {}", message);
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  logger->flush();

  EXPECT_EQ(count.load(), kThreads * kMessagesPerThread);
}

TEST(Log, InitConfiguresConsoleAndFileSinks) {
  LoggerGuard guard;
  TempDir directory;
  const std::filesystem::path path = directory.path() / "init.log";

  LogConfig config;
  config.level = LogLevel::k_debug;
  config.console = false;
  config.file = path.string();
  config.pattern = "%l %v";
  config.async = false;
  cppkit::log::init(config);

  cppkit::log::debug("configured");
  cppkit::log::flush();

  const std::string contents = read_file(path);
  EXPECT_TRUE(contents.find("DEBUG configured\n") != std::string::npos);
}

TEST(Log, NamedLoggerUsesFormatApi) {
  std::mutex mutex;
  std::vector<std::string> lines;
  auto sink = std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.emplace_back(line);
      });

  auto logger = create_logger("named-format-test", {sink}, LogLevel::k_info);
  logger->set_pattern("%v");
  logger->info("hello {}", 42);
  logger->debug("hidden");
  logger->warn("warn {}", "message");
  logger->flush();

  {
    std::lock_guard<std::mutex> lock(mutex);
    EXPECT_EQ(lines.size(), std::size_t(2));
    if (lines.size() == 2) {
      EXPECT_EQ(lines[0], std::string("hello 42"));
      EXPECT_EQ(lines[1], std::string("warn message"));
    }
  }
  drop_logger("named-format-test");
}

TEST(Log, SinkLevelFiltersRecords) {
  std::mutex mutex;
  std::vector<std::string> lines;
  auto sink = std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.emplace_back(line);
      });
  sink->set_level(LogLevel::k_warn);

  auto logger = create_logger("sink-level-test", {sink}, LogLevel::k_trace);
  logger->set_pattern("%v");
  logger->info("info");
  logger->warn("warn");
  logger->error("error");
  logger->flush();

  {
    std::lock_guard<std::mutex> lock(mutex);
    EXPECT_EQ(lines.size(), std::size_t(2));
    if (lines.size() == 2) {
      EXPECT_EQ(lines[0], std::string("warn"));
      EXPECT_EQ(lines[1], std::string("error"));
    }
  }
  drop_logger("sink-level-test");
}

TEST(Log, RegistryRejectsDuplicateLoggerName) {
  auto logger = create_logger("duplicate-logger-test");
  bool threw = false;
  try {
    (void)create_logger("duplicate-logger-test");
  } catch (const std::invalid_argument&) {
    threw = true;
  }
  EXPECT_TRUE(threw);
  drop_logger("duplicate-logger-test");
}

TEST(Log, GlobalFormatFunctionsUseDefaultLogger) {
  LoggerGuard guard;
  std::shared_ptr<Logger> logger = guard.logger();
  logger->clear_sinks();

  std::mutex mutex;
  std::string captured;
  logger->add_sink(std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view line) {
        std::lock_guard<std::mutex> lock(mutex);
        captured.assign(line);
      }));
  logger->set_pattern("%v");
  logger->set_level(LogLevel::k_info);

  cppkit::log::info("global {}", 7);
  logger->flush();

  std::lock_guard<std::mutex> lock(mutex);
  EXPECT_EQ(captured, std::string("global 7"));
}

TEST(Log, VersionHeader) {
  EXPECT_TRUE(CPPKIT_VERSION_STRING[0] != '\0');
  EXPECT_EQ(std::string(cppkit::version_string()), std::string(CPPKIT_VERSION_STRING));
}
