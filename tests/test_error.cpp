#include "TestHarness.h"

#include <cppkit/Error.h>

#include <stdexcept>
#include <string>
#include <system_error>

using namespace cppkit;

TEST(Error, CategoryAndMessage) {
  const std::error_code timeout = errc::k_timeout;
  EXPECT_EQ(std::string(timeout.category().name()), std::string("cppkit"));
  EXPECT_EQ(timeout, make_error_code(errc::k_timeout));
  EXPECT_EQ(std::string(timeout.message()), std::string("operation timed out"));

  const Error error(timeout, "connect 127.0.0.1:80");
  EXPECT_FALSE(error.ok());
  EXPECT_TRUE(static_cast<bool>(error));
  EXPECT_EQ(error.message(), std::string("operation timed out: connect 127.0.0.1:80"));
}

TEST(Error, ResultSuccessAndFailure) {
  Result<int> value = ok(42);
  EXPECT_TRUE(value.has_value());
  EXPECT_EQ(*value, 42);

  Result<int> failure = fail(errc::k_closed, "channel");
  EXPECT_FALSE(failure.has_value());
  EXPECT_EQ(failure.error().code(), make_error_code(errc::k_closed));
  EXPECT_EQ(failure.error().context(), std::string("channel"));
}

TEST(Error, FromException) {
  const Error system = from_exception(
      std::make_exception_ptr(std::system_error(std::make_error_code(std::errc::timed_out))));
  EXPECT_EQ(system.code(), std::make_error_code(std::errc::timed_out));

  const Error runtime = from_exception(
      std::make_exception_ptr(std::runtime_error("boom")));
  EXPECT_EQ(runtime.code(), make_error_code(errc::k_unknown));
  EXPECT_EQ(runtime.context(), std::string("boom"));
}

TEST(Error, StatusVoid) {
  Status success = ok();
  EXPECT_TRUE(success.has_value());

  Status failure = fail(errc::k_shutdown);
  EXPECT_FALSE(failure.has_value());
  EXPECT_EQ(failure.error().code(), make_error_code(errc::k_shutdown));
}
