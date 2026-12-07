#pragma once

#include <optional>
#include <string_view>

namespace cppkit::log {

enum class LogLevel : int {
  k_trace = 0,
  k_debug,
  k_info,
  k_warn,
  k_error,
  k_fatal,
  k_off,
};

std::string_view log_level_name(LogLevel level) noexcept;

// Parses "trace", "debug", "info", "warn"/"warning", "error", "fatal",
// "off"/"none" case-insensitively. Returns std::nullopt for unknown names.
std::optional<LogLevel> parse_log_level(std::string_view name) noexcept;

}  // namespace cppkit::log
