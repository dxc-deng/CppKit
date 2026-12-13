#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/log/Logger.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

using namespace cppkit;
using namespace cppkit::log;

namespace {

class ThrowingSink final : public Sink {
 public:
  void log(const LogRecord&) override { throw std::runtime_error("sink boom"); }
  void flush() override {}
};

}  // namespace

TEST(LogError, SinkFailureReachesErrorHandler) {
  auto sink = std::make_shared<ThrowingSink>();
  Logger logger("error-logger", {sink}, LogLevel::k_info, "%v");

  std::optional<Error> captured;
  logger.set_error_handler([&](const Error& error) { captured = error; });

  logger.info("hello");

  EXPECT_TRUE(captured.has_value());
  if (captured) {
    EXPECT_EQ(captured->code(), make_error_code(errc::k_unknown));
    EXPECT_EQ(captured->context(), std::string("sink boom"));
  }
}
