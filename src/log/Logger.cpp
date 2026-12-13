#include <cppkit/log/Logger.h>

#include "../common/PlatformUtil.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cppkit::log {
namespace {

std::uint64_t current_thread_id() noexcept {
  thread_local const std::uint64_t id = detail::current_thread_id();
  return id;
}

const std::string& current_thread_name() {
  thread_local const std::string name = [] {
    std::string captured = detail::current_thread_name();
    if (captured.empty()) {
      return std::format("thread-{}", detail::current_thread_id());
    }
    return captured;
  }();
  return name;
}

}  // namespace

Logger::Logger(std::string name, std::vector<std::shared_ptr<Sink>> sinks, LogLevel level,
               std::string pattern)
    : name_(std::move(name)), level_(level), pattern_(std::move(pattern)) {
  SinkList valid_sinks;
  valid_sinks.reserve(sinks.size());
  for (auto& sink : sinks) {
    if (!sink) {
      continue;
    }
    sink->set_pattern(pattern_);
    valid_sinks.push_back(std::move(sink));
  }
  sinks_ = std::make_shared<const SinkList>(std::move(valid_sinks));
}

Logger::~Logger() {
  try {
    flush();
  } catch (...) {
  }
}

void Logger::set_level(LogLevel level_value) noexcept {
  level_.store(level_value, std::memory_order_relaxed);
}

LogLevel Logger::level() const noexcept {
  return level_.load(std::memory_order_relaxed);
}

bool Logger::should_log(LogLevel record_level) const noexcept {
  const LogLevel active_level = level();
  return record_level != LogLevel::k_off && active_level != LogLevel::k_off &&
         record_level >= active_level;
}

void Logger::set_pattern(std::string pattern) {
  std::lock_guard<std::mutex> lock(mutex_);
  pattern_ = std::move(pattern);
  if (sinks_) {
    for (const auto& sink : *sinks_) {
      sink->set_pattern(pattern_);
    }
  }
}

std::string Logger::pattern() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return pattern_;
}

void Logger::add_sink(std::shared_ptr<Sink> sink) {
  if (!sink) {
    throw std::invalid_argument("Logger::add_sink requires a non-null sink");
  }

  std::lock_guard<std::mutex> lock(mutex_);
  sink->set_pattern(pattern_);

  SinkList sinks;
  if (sinks_) {
    sinks = *sinks_;
  }
  sinks.push_back(std::move(sink));
  sinks_ = std::make_shared<const SinkList>(std::move(sinks));
}

void Logger::remove_sink(const std::shared_ptr<Sink>& sink) {
  if (!sink) {
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (!sinks_) {
    return;
  }

  SinkList sinks;
  sinks.reserve(sinks_->size());
  for (const auto& existing : *sinks_) {
    if (existing != sink) {
      sinks.push_back(existing);
    }
  }
  sinks_ = std::make_shared<const SinkList>(std::move(sinks));
}

void Logger::clear_sinks() {
  std::lock_guard<std::mutex> lock(mutex_);
  sinks_ = std::make_shared<const SinkList>();
}

std::vector<std::shared_ptr<Sink>> Logger::sinks() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return sinks_ ? *sinks_ : SinkList{};
}

void Logger::log(LogLevel level, std::string message, std::source_location location) noexcept {
  log_impl(level, std::move(message), location, 0);
}

void Logger::log_impl(LogLevel level, std::string message, std::source_location location,
                      int saved_errno) noexcept {
  if (!should_log(level)) {
    return;
  }

  try {
    LogRecord record;
    record.level = level;
    record.time = std::chrono::system_clock::now();
    record.message = std::move(message);
    record.thread_id = current_thread_id();
    record.thread_name = current_thread_name();
    if (location.file_name() != nullptr) {
      record.file = location.file_name();
    }
    if (location.function_name() != nullptr) {
      record.function = location.function_name();
    }
    record.line = static_cast<int>(location.line());
    record.saved_errno = saved_errno;
    log(std::move(record));
  } catch (...) {
  }
}

void Logger::log(LogRecord record) noexcept {
  if (!should_log(record.level)) {
    return;
  }

  const bool fatal = record.level == LogLevel::k_fatal;
  try {
    std::shared_ptr<const SinkList> sinks;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      sinks = sinks_;
    }

    if (sinks) {
      for (const auto& sink : *sinks) {
        if (!sink) {
          continue;
        }
        try {
          sink->log(record);
        } catch (...) {
          // A broken destination must not break the application.
          try {
            ErrorCallback handler;
            {
              std::lock_guard<std::mutex> lock(mutex_);
              handler = error_handler_;
            }
            if (handler) {
              handler(from_exception(std::current_exception()));
            }
          } catch (...) {
          }
        }
      }
    }
  } catch (...) {
  }

  if (fatal) {
    try {
      flush();
    } catch (...) {
    }
    std::abort();
  }
}

void Logger::flush() {
  std::shared_ptr<const SinkList> sinks;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    sinks = sinks_;
  }
  if (!sinks) {
    return;
  }

  for (const auto& sink : *sinks) {
    if (!sink) {
      continue;
    }
    try {
      sink->flush();
    } catch (...) {
      try {
        ErrorCallback handler;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          handler = error_handler_;
        }
        if (handler) {
          handler(from_exception(std::current_exception()));
        }
      } catch (...) {
      }
    }
  }
}

}  // namespace cppkit::log
