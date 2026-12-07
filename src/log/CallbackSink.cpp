#include <cppkit/log/CallbackSink.h>

#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace cppkit::log {

CallbackSink::CallbackSink(Callback callback) : callback_(std::move(callback)) {}

void CallbackSink::set_callback(Callback callback) {
  std::lock_guard<std::mutex> lock(mutex_);
  callback_ = std::move(callback);
}

void CallbackSink::write(const LogRecord& record, std::string_view line) {
  if (callback_) {
    callback_(record, line);
  }
}

}  // namespace cppkit::log
