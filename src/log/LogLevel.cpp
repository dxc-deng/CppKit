#include <cppkit/log/LogLevel.h>

#include <cctype>
#include <cstddef>

namespace cppkit::log {
namespace {

bool equals_ignore_case(std::string_view left, std::string_view right) noexcept {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t i = 0; i < left.size(); ++i) {
    const auto l = static_cast<unsigned char>(left[i]);
    const auto r = static_cast<unsigned char>(right[i]);
    if (std::tolower(l) != std::tolower(r)) {
      return false;
    }
  }
  return true;
}

}  // namespace

std::string_view log_level_name(LogLevel level) noexcept {
  switch (level) {
    case LogLevel::k_trace:
      return "TRACE";
    case LogLevel::k_debug:
      return "DEBUG";
    case LogLevel::k_info:
      return "INFO";
    case LogLevel::k_warn:
      return "WARN";
    case LogLevel::k_error:
      return "ERROR";
    case LogLevel::k_fatal:
      return "FATAL";
    case LogLevel::k_off:
      return "OFF";
  }
  return "UNKNOWN";
}

std::optional<LogLevel> parse_log_level(std::string_view name) noexcept {
  if (equals_ignore_case(name, "trace")) {
    return LogLevel::k_trace;
  }
  if (equals_ignore_case(name, "debug")) {
    return LogLevel::k_debug;
  }
  if (equals_ignore_case(name, "info")) {
    return LogLevel::k_info;
  }
  if (equals_ignore_case(name, "warn") || equals_ignore_case(name, "warning")) {
    return LogLevel::k_warn;
  }
  if (equals_ignore_case(name, "error")) {
    return LogLevel::k_error;
  }
  if (equals_ignore_case(name, "fatal")) {
    return LogLevel::k_fatal;
  }
  if (equals_ignore_case(name, "off") || equals_ignore_case(name, "none")) {
    return LogLevel::k_off;
  }
  return std::nullopt;
}

}  // namespace cppkit::log
