#pragma once

#include <cppkit/log/ColorMode.h>
#include <cppkit/log/Formatter.h>
#include <cppkit/log/LogLevel.h>
#include <cppkit/log/OverflowPolicy.h>

#include <cstddef>
#include <string>

namespace cppkit::log {

// Configuration for the default console + rotating file logger. Advanced users
// can build their own sinks and pass them to create_logger().
struct LogConfig {
  LogLevel level = LogLevel::k_info;
  std::string pattern = std::string(Formatter::k_default_pattern);

  bool console = true;
  ColorMode console_color = ColorMode::k_auto;

  // Empty path disables file logging. A non-zero max_file_size rotates the
  // file; zero writes to a single, unbounded file.
  std::string file;
  std::size_t max_file_size = 10 * 1024 * 1024;
  int max_files = 5;
  bool flush_each_line = false;

  bool async = false;
  std::size_t async_queue_size = 8192;
  OverflowPolicy async_overflow = OverflowPolicy::k_block;
};

// Replaces the default logger with a console/file/async configuration.
void init(const LogConfig& config);

}  // namespace cppkit::log
