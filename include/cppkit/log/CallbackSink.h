#pragma once

#include <cppkit/log/Sink.h>

#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace cppkit::log {

// Forwards formatted records to a user callback. Useful for embedding logs in
// an existing transport or for tests. Exceptions thrown by the callback are
// caught by the logger, not propagated from log statement sites.
class CallbackSink : public TextSink {
 public:
  using Callback = std::function<void(const LogRecord&, std::string_view)>;

  explicit CallbackSink(Callback callback);

  void set_callback(Callback callback);

 protected:
  void write(const LogRecord& record, std::string_view line) override;
  void flush_impl() override {}

 private:
  Callback callback_;
};

}  // namespace cppkit::log
