#pragma once

#include <cppkit/Error.h>
#include <cppkit/log/Formatter.h>
#include <cppkit/log/LogLevel.h>
#include <cppkit/log/LogRecord.h>
#include <cppkit/log/Sink.h>

#include <atomic>
#include <cerrno>
#include <format>
#include <memory>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace cppkit::log {

// A named logger owning a sink set and a pattern. Thread-safe; level checks are
// lock-free, while sink and pattern updates take a short configuration lock.
// Loggers are normally created and looked up through create_logger()/get_logger().
class Logger {
 public:
  explicit Logger(std::string name, std::vector<std::shared_ptr<Sink>> sinks = {},
                  LogLevel level = LogLevel::k_info,
                  std::string pattern = std::string(Formatter::k_default_pattern));
  ~Logger();

  Logger(const Logger&) = delete;
  Logger& operator=(const Logger&) = delete;

  const std::string& name() const noexcept { return name_; }

  void set_level(LogLevel level) noexcept;
  LogLevel level() const noexcept;
  bool should_log(LogLevel level) const noexcept;

  void set_pattern(std::string pattern);
  std::string pattern() const;

  void add_sink(std::shared_ptr<Sink> sink);
  void remove_sink(const std::shared_ptr<Sink>& sink);
  void clear_sinks();
  std::vector<std::shared_ptr<Sink>> sinks() const;

  // Receives sink failures (open/write/rotate/flush). Logging itself remains
  // noexcept; the handler must not throw.
  void set_error_handler(ErrorCallback handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    error_handler_ = std::move(handler);
  }

  // Logs a preformatted message. The location is optional; callers that need
  // file/line metadata can pass std::source_location::current().
  void log(LogLevel level, std::string message,
           std::source_location location = std::source_location{}) noexcept;

  // Delivers a fully formed record. Fatal records flush this logger and abort.
  void log(LogRecord record) noexcept;

  void flush();

  template <typename... Args>
  void trace(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_trace, fmt, std::forward<Args>(args)...);
  }

  template <typename... Args>
  void debug(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_debug, fmt, std::forward<Args>(args)...);
  }

  template <typename... Args>
  void info(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_info, fmt, std::forward<Args>(args)...);
  }

  template <typename... Args>
  void warn(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_warn, fmt, std::forward<Args>(args)...);
  }

  template <typename... Args>
  void error(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_error, fmt, std::forward<Args>(args)...);
  }

  // Logs the formatted message plus the current errno and its description.
  template <typename... Args>
  void syserr(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_syserr(LogLevel::k_error, fmt, std::forward<Args>(args)...);
  }

  // Like syserr(), but flushes and aborts after writing.
  template <typename... Args>
  void sysfatal(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_syserr(LogLevel::k_fatal, fmt, std::forward<Args>(args)...);
  }

  template <typename... Args>
  void fatal(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_fatal, fmt, std::forward<Args>(args)...);
  }

  // Alias for fatal() matching spdlog's level naming. Like fatal(), it flushes
  // and aborts the process after writing the message.
  template <typename... Args>
  void critical(std::format_string<Args...> fmt, Args&&... args) noexcept {
    log_formatted(LogLevel::k_fatal, fmt, std::forward<Args>(args)...);
  }

 private:
  using SinkList = std::vector<std::shared_ptr<Sink>>;

  void log_impl(LogLevel level, std::string message, std::source_location location,
                int saved_errno) noexcept;

  template <typename... Args>
  void log_formatted(LogLevel level, std::format_string<Args...> fmt, Args&&... args) noexcept {
    if (!should_log(level)) {
      return;
    }

    std::string message;
    try {
      message = std::format(fmt, std::forward<Args>(args)...);
    } catch (const std::format_error& error) {
      try {
        message = std::string("log format error: ") + error.what();
      } catch (...) {
        return;
      }
    } catch (...) {
      return;
    }

    log_impl(level, std::move(message), std::source_location{}, 0);
  }

  template <typename... Args>
  void log_syserr(LogLevel level, std::format_string<Args...> fmt, Args&&... args) noexcept {
    const int saved_errno = errno;
    if (!should_log(level)) {
      return;
    }

    try {
      std::string message = std::format(fmt, std::forward<Args>(args)...);
      message = std::format("{} (errno={}: {})", message, saved_errno,
                            std::error_code(saved_errno, std::generic_category()).message());
      log_impl(level, std::move(message), std::source_location{}, saved_errno);
    } catch (...) {
    }
  }

  std::string name_;
  std::atomic<LogLevel> level_{LogLevel::k_info};
  mutable std::mutex mutex_;
  std::shared_ptr<const SinkList> sinks_;
  std::string pattern_;
  ErrorCallback error_handler_;
};

// Creates a new logger and registers it by name. Throws std::invalid_argument
// if the name is empty or already registered.
std::shared_ptr<Logger> create_logger(
    std::string name, std::vector<std::shared_ptr<Sink>> sinks = {},
    LogLevel level = LogLevel::k_info,
    std::string pattern = std::string(Formatter::k_default_pattern));

// Returns nullptr when no logger with that name is registered.
std::shared_ptr<Logger> get_logger(std::string_view name);

// Returns the process-wide default logger, creating a console logger on first
// use. The free logging functions target this logger. After shutdown(), the
// next call recreates the console default.
std::shared_ptr<Logger> default_logger();

// Registers the logger under its name and makes it the default. Throws
// std::invalid_argument for a null logger.
void set_default_logger(std::shared_ptr<Logger> logger);

void drop_logger(std::string_view name);
void drop_all_loggers();
std::vector<std::string> logger_names();

// Flushes every registered logger, then removes all loggers.
void shutdown();

// Convenience wrappers for the default logger.
void set_level(LogLevel level) noexcept;
LogLevel level() noexcept;
bool should_log(LogLevel level) noexcept;
void set_pattern(std::string pattern);
void add_sink(std::shared_ptr<Sink> sink);
void flush();
void flush_all();

// Format-string logging through the default logger.
template <typename... Args>
void trace(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->trace(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void debug(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->debug(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->info(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->warn(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->error(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void syserr(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->syserr(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void sysfatal(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->sysfatal(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void fatal(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->fatal(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
void critical(std::format_string<Args...> fmt, Args&&... args) {
  default_logger()->critical(fmt, std::forward<Args>(args)...);
}

}  // namespace cppkit::log
