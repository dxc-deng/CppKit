#include <cppkit/log/Sink.h>

#include <mutex>
#include <string>
#include <utility>

namespace cppkit::log {

void TextSink::log(const LogRecord& record) {
  if (!should_log(record.level)) {
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  const std::string line = formatter_.format(record, color_enabled());
  write(record, line);
}

void TextSink::flush() {
  std::lock_guard<std::mutex> lock(mutex_);
  flush_impl();
}

void TextSink::set_pattern(std::string pattern) {
  std::lock_guard<std::mutex> lock(mutex_);
  formatter_.set_pattern(std::move(pattern));
}

std::string TextSink::pattern() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return formatter_.pattern();
}

}  // namespace cppkit::log
