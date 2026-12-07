#include <cppkit/log/Formatter.h>

#include "../common/PlatformUtil.h"

#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace cppkit::log {
namespace {

void append_padded(std::string& output, int value, int width) {
  char buffer[16] = {};
  const int written = std::snprintf(buffer, sizeof(buffer), "%0*d", width, value);
  if (written > 0) {
    output.append(buffer, static_cast<std::size_t>(written));
  }
}

template <typename T>
void append_integer(std::string& output, T value) {
  char buffer[32] = {};
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (result.ec == std::errc{}) {
    output.append(buffer, result.ptr);
  }
}

std::string_view basename(std::string_view path) {
  const std::size_t separator = path.find_last_of("/\\");
  return separator == std::string_view::npos ? path : path.substr(separator + 1);
}

std::string_view level_color(LogLevel level) noexcept {
  switch (level) {
    case LogLevel::k_trace:
      return "\x1b[90m";
    case LogLevel::k_debug:
      return "\x1b[36m";
    case LogLevel::k_info:
      return "\x1b[32m";
    case LogLevel::k_warn:
      return "\x1b[33m";
    case LogLevel::k_error:
      return "\x1b[31m";
    case LogLevel::k_fatal:
      return "\x1b[1;31m";
    case LogLevel::k_off:
      return "";
  }
  return "";
}

}  // namespace

Formatter::Formatter() : Formatter(std::string(k_default_pattern)) {}

Formatter::Formatter(std::string pattern) : pattern_(std::move(pattern)) { compile(); }

void Formatter::set_pattern(std::string pattern) {
  pattern_ = std::move(pattern);
  compile();
}

void Formatter::compile() {
  segments_.clear();
  has_time_ = false;

  std::string literal;
  const auto flush_literal = [this, &literal] {
    if (!literal.empty()) {
      segments_.push_back(Segment{Segment::Kind::k_literal, std::move(literal)});
      literal.clear();
    }
  };

  for (std::size_t i = 0; i < pattern_.size(); ++i) {
    const char character = pattern_[i];
    if (character != '%' || i + 1 >= pattern_.size()) {
      literal.push_back(character);
      continue;
    }

    const char token = pattern_[++i];
    std::optional<Segment::Kind> kind;
    switch (token) {
      case 'v':
        kind = Segment::Kind::k_message;
        break;
      case 'l':
        kind = Segment::Kind::k_level;
        break;
      case 't':
        kind = Segment::Kind::k_thread_id;
        break;
      case 'n':
        kind = Segment::Kind::k_thread_name;
        break;
      case 'P':
        kind = Segment::Kind::k_process_id;
        break;
      case 's':
        kind = Segment::Kind::k_file_name;
        break;
      case 'g':
        kind = Segment::Kind::k_file_path;
        break;
      case '#':
        kind = Segment::Kind::k_line;
        break;
      case '!':
        kind = Segment::Kind::k_function;
        break;
      case 'Y':
        kind = Segment::Kind::k_year;
        break;
      case 'm':
        kind = Segment::Kind::k_month;
        break;
      case 'd':
        kind = Segment::Kind::k_day;
        break;
      case 'H':
        kind = Segment::Kind::k_hour;
        break;
      case 'M':
        kind = Segment::Kind::k_minute;
        break;
      case 'S':
        kind = Segment::Kind::k_second;
        break;
      case 'e':
        kind = Segment::Kind::k_millisecond;
        break;
      case 'f':
        kind = Segment::Kind::k_microsecond;
        break;
      case 'F':
        kind = Segment::Kind::k_nanosecond;
        break;
      case '%':
        literal.push_back('%');
        break;
      default:
        literal.push_back('%');
        literal.push_back(token);
        break;
    }

    if (!kind) {
      continue;
    }

    flush_literal();
    segments_.push_back(Segment{*kind, std::string{}});
    switch (*kind) {
      case Segment::Kind::k_year:
      case Segment::Kind::k_month:
      case Segment::Kind::k_day:
      case Segment::Kind::k_hour:
      case Segment::Kind::k_minute:
      case Segment::Kind::k_second:
      case Segment::Kind::k_millisecond:
      case Segment::Kind::k_microsecond:
      case Segment::Kind::k_nanosecond:
        has_time_ = true;
        break;
      default:
        break;
    }
  }

  flush_literal();
}

std::string Formatter::format(const LogRecord& record, bool color) const {
  std::string output;
  output.reserve(pattern_.size() + record.message.size() + 64);

  std::tm time_parts{};
  int nanoseconds = 0;
  if (has_time_) {
    const auto seconds = std::chrono::floor<std::chrono::seconds>(record.time);
    const std::time_t time = std::chrono::system_clock::to_time_t(seconds);
#ifdef _WIN32
    if (::localtime_s(&time_parts, &time) != 0) {
      time_parts = std::tm{};
    }
#else
    if (::localtime_r(&time, &time_parts) == nullptr) {
      time_parts = std::tm{};
    }
#endif
    nanoseconds = static_cast<int>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(record.time - seconds).count());
  }
  const int microseconds = nanoseconds / 1000;

  for (const Segment& segment : segments_) {
    switch (segment.kind) {
      case Segment::Kind::k_literal:
        output += segment.text;
        break;
      case Segment::Kind::k_message:
        output += record.message;
        break;
      case Segment::Kind::k_level:
        if (color) {
          output += level_color(record.level);
          output += log_level_name(record.level);
          output += "\x1b[0m";
        } else {
          output += log_level_name(record.level);
        }
        break;
      case Segment::Kind::k_thread_id:
        append_integer(output, record.thread_id);
        break;
      case Segment::Kind::k_thread_name:
        output += record.thread_name;
        break;
      case Segment::Kind::k_process_id:
        append_integer(output, static_cast<int>(detail::current_process_id()));
        break;
      case Segment::Kind::k_file_name:
        output += basename(record.file);
        break;
      case Segment::Kind::k_file_path:
        output += record.file;
        break;
      case Segment::Kind::k_line:
        append_integer(output, record.line);
        break;
      case Segment::Kind::k_function:
        output += record.function;
        break;
      case Segment::Kind::k_year:
        append_padded(output, time_parts.tm_year + 1900, 4);
        break;
      case Segment::Kind::k_month:
        append_padded(output, time_parts.tm_mon + 1, 2);
        break;
      case Segment::Kind::k_day:
        append_padded(output, time_parts.tm_mday, 2);
        break;
      case Segment::Kind::k_hour:
        append_padded(output, time_parts.tm_hour, 2);
        break;
      case Segment::Kind::k_minute:
        append_padded(output, time_parts.tm_min, 2);
        break;
      case Segment::Kind::k_second:
        append_padded(output, time_parts.tm_sec, 2);
        break;
      case Segment::Kind::k_millisecond:
        append_padded(output, microseconds / 1000, 3);
        break;
      case Segment::Kind::k_microsecond:
        append_padded(output, microseconds, 6);
        break;
      case Segment::Kind::k_nanosecond:
        append_padded(output, nanoseconds, 9);
        break;
    }
  }

  return output;
}

}  // namespace cppkit::log
