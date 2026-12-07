#pragma once

#include <cppkit/log/LogRecord.h>

#include <string>
#include <string_view>
#include <vector>

namespace cppkit::log {

// Pattern-based text formatter. Supported tokens:
//
//   %v  message                     %l  level name
//   %t  thread id                   %n  thread name
//   %P  process id
//   %s  source file basename        %g  full source file path
//   %#  source line                 %!  function name
//   %Y  year        %m  month       %d  day
//   %H  hour        %M  minute      %S  second
//   %e  milliseconds (3 digits)
//   %f  microseconds (6 digits)
//   %F  nanoseconds  (9 digits)
//   %%  literal percent sign
//
// Unknown tokens are emitted literally. When color is true, %l is wrapped in
// ANSI escape codes.
class Formatter {
 public:
  static constexpr std::string_view k_default_pattern =
      "%Y-%m-%d %H:%M:%S.%f [%l] tid=%t %n - %v";

  Formatter();
  explicit Formatter(std::string pattern);

  void set_pattern(std::string pattern);
  const std::string& pattern() const noexcept { return pattern_; }

  std::string format(const LogRecord& record, bool color = false) const;

 private:
  struct Segment {
    enum class Kind {
      k_literal,
      k_message,
      k_level,
      k_thread_id,
      k_thread_name,
      k_process_id,
      k_file_name,
      k_file_path,
      k_line,
      k_function,
      k_year,
      k_month,
      k_day,
      k_hour,
      k_minute,
      k_second,
      k_millisecond,
      k_microsecond,
      k_nanosecond,
    };

    Kind kind = Kind::k_literal;
    std::string text;
  };

  void compile();

  std::string pattern_;
  std::vector<Segment> segments_;
  bool has_time_ = false;
};

}  // namespace cppkit::log
