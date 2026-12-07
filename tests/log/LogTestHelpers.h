#pragma once

#include "TestHarness.h"

#include <cppkit/log/Logging.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace cppkit::test::logtest {

namespace log = ::cppkit::log;

inline long process_id() noexcept {
#ifdef _WIN32
  return static_cast<long>(::_getpid());
#else
  return static_cast<long>(::getpid());
#endif
}

class TempDir {
 public:
  TempDir() {
    static std::atomic<int> counter{0};
    const int index = counter.fetch_add(1, std::memory_order_relaxed);
    path_ = std::filesystem::temp_directory_path() /
            ("cppkit_log_test_" + std::to_string(process_id()) + "_" + std::to_string(index));
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    std::filesystem::create_directories(path_, error);
    if (error) {
      throw std::runtime_error("cannot create temporary directory: " + error.message());
    }
  }

  ~TempDir() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  const std::filesystem::path& path() const noexcept { return path_; }

 private:
  std::filesystem::path path_;
};

inline std::string read_file(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::ostringstream contents;
  contents << input.rdbuf();
  return contents.str();
}

inline std::size_t count_lines(const std::string& text) {
  return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
}

inline log::LogRecord make_record(log::LogLevel level, std::string message) {
  log::LogRecord record;
  record.level = level;
  record.time = std::chrono::system_clock::now();
  record.message = std::move(message);
  record.thread_id = 1;
  record.thread_name = "test-thread";
  record.file = "/tmp/cppkit/test_log.cpp";
  record.function = "test_function";
  record.line = 10;
  return record;
}

// Saves and restores the process-wide default logger around tests that mutate it.
class LoggerGuard {
 public:
  LoggerGuard()
      : logger_(log::default_logger()),
        level_(logger_->level()),
        pattern_(logger_->pattern()),
        sinks_(logger_->sinks()) {}

  ~LoggerGuard() {
    try {
      logger_->clear_sinks();
      for (const auto& sink : sinks_) {
        logger_->add_sink(sink);
      }
      logger_->set_pattern(pattern_);
      logger_->set_level(level_);
      log::set_default_logger(logger_);
    } catch (...) {
    }
  }

  LoggerGuard(const LoggerGuard&) = delete;
  LoggerGuard& operator=(const LoggerGuard&) = delete;

  const std::shared_ptr<log::Logger>& logger() const noexcept { return logger_; }

 private:
  std::shared_ptr<log::Logger> logger_;
  log::LogLevel level_;
  std::string pattern_;
  std::vector<std::shared_ptr<log::Sink>> sinks_;
};

}  // namespace cppkit::test::logtest
