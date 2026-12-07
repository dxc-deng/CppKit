#pragma once

#include <cppkit/log/Formatter.h>
#include <cppkit/log/LogRecord.h>

#include <atomic>
#include <mutex>
#include <string>
#include <string_view>

namespace cppkit::log {

// Base class for log destinations. Sinks must be safe to call from multiple
// threads; the logger may invoke them concurrently. Sink implementations
// should not throw, because a failing destination must never take down the
// application.
class Sink {
 public:
  virtual ~Sink() = default;

  virtual void log(const LogRecord& record) = 0;
  virtual void flush() = 0;

  // Applies a text pattern to the sink. Composite sinks forward it to their
  // targets; sinks without text formatting ignore it.
  virtual void set_pattern(std::string pattern) { (void)pattern; }

  // Per-sink severity filter, applied on top of the owning logger's level.
  // The default (trace) accepts every level except off. Custom Sink
  // implementations should call should_log(record.level) before writing.
  void set_level(LogLevel level) noexcept { level_.store(level, std::memory_order_relaxed); }

  LogLevel level() const noexcept { return level_.load(std::memory_order_relaxed); }

  bool should_log(LogLevel record_level) const noexcept {
    const LogLevel sink_level = level_.load(std::memory_order_relaxed);
    return record_level != LogLevel::k_off && sink_level != LogLevel::k_off &&
           record_level >= sink_level;
  }

 private:
  std::atomic<LogLevel> level_{LogLevel::k_trace};
};

// Common base for sinks that format records as text. Formatting and writing
// are serialized by an internal mutex so concurrent log calls cannot interleave
// partial lines.
class TextSink : public Sink {
 public:
  void log(const LogRecord& record) final;
  void flush() final;
  void set_pattern(std::string pattern) final;

  std::string pattern() const;

 protected:
  virtual void write(const LogRecord& record, std::string_view line) = 0;
  virtual void flush_impl() = 0;
  virtual bool color_enabled() const noexcept { return false; }

  mutable std::mutex mutex_;

 private:
  Formatter formatter_;
};

}  // namespace cppkit::log
