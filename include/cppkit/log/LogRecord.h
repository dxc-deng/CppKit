#pragma once

#include <cppkit/log/LogLevel.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace cppkit::log {

// A single log event. The record owns its message and thread name so it can be
// copied into an asynchronous queue. file and function must refer to static
// storage; std::source_location satisfies this requirement.
struct LogRecord {
  LogLevel level = LogLevel::k_info;
  std::chrono::system_clock::time_point time{};
  std::string message;
  std::string thread_name;
  std::uint64_t thread_id = 0;
  std::string_view file;
  std::string_view function;
  int line = 0;
  int saved_errno = 0;
};

}  // namespace cppkit::log
