#pragma once

#include <exception>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace cppkit::test {

struct TestCase {
  std::string name;
  std::function<void()> function;
};

struct Failure : std::runtime_error {
  using std::runtime_error::runtime_error;
};

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> tests;
  return tests;
}

struct Registrar {
  Registrar(std::string name, std::function<void()> function) {
    registry().push_back(TestCase{std::move(name), std::move(function)});
  }
};

[[noreturn]] void fail(const char* file, int line, const std::string& message);

int run_all(int argc, char** argv);

}  // namespace cppkit::test

#define TEST(suite, name)                                                          \
  static void suite##_##name##_test();                                             \
  static const ::cppkit::test::Registrar suite##_##name##_registrar(               \
      #suite "." #name, suite##_##name##_test);                                    \
  static void suite##_##name##_test()

#define CPPKIT_EXPECT_TRUE(condition)                                              \
  do {                                                                             \
    if (!(condition)) {                                                            \
      ::cppkit::test::fail(__FILE__, __LINE__, "EXPECT_TRUE(" #condition ") failed"); \
    }                                                                              \
  } while (0)

#define CPPKIT_EXPECT_FALSE(condition) CPPKIT_EXPECT_TRUE(!(condition))

#define CPPKIT_EXPECT_EQ(expected, actual)                                         \
  do {                                                                             \
    const auto& cppkit_expected = (expected);                                      \
    const auto& cppkit_actual = (actual);                                          \
    if (!(cppkit_expected == cppkit_actual)) {                                     \
      std::ostringstream cppkit_stream;                                            \
      cppkit_stream << "EXPECT_EQ(" #expected ", " #actual ") failed: "            \
                    << cppkit_expected << " != " << cppkit_actual;                 \
      ::cppkit::test::fail(__FILE__, __LINE__, cppkit_stream.str());                \
    }                                                                              \
  } while (0)

#define CPPKIT_EXPECT_NE(left, right)                                              \
  do {                                                                             \
    const auto& cppkit_left = (left);                                              \
    const auto& cppkit_right = (right);                                            \
    if (cppkit_left == cppkit_right) {                                             \
      std::ostringstream cppkit_stream;                                            \
      cppkit_stream << "EXPECT_NE(" #left ", " #right ") failed: both are "        \
                    << cppkit_left;                                                \
      ::cppkit::test::fail(__FILE__, __LINE__, cppkit_stream.str());                \
    }                                                                              \
  } while (0)

#define CPPKIT_EXPECT_LE(left, right)                                              \
  do {                                                                             \
    const auto& cppkit_left = (left);                                              \
    const auto& cppkit_right = (right);                                            \
    if (!(cppkit_left <= cppkit_right)) {                                          \
      std::ostringstream cppkit_stream;                                            \
      cppkit_stream << "EXPECT_LE(" #left ", " #right ") failed: " << cppkit_left   \
                    << " > " << cppkit_right;                                      \
      ::cppkit::test::fail(__FILE__, __LINE__, cppkit_stream.str());               \
    }                                                                              \
  } while (0)

#define CPPKIT_EXPECT_THROW(expression, exception_type)                            \
  do {                                                                             \
    bool cppkit_caught = false;                                                    \
    try {                                                                          \
      (void)(expression);                                                          \
    } catch (const exception_type&) {                                              \
      cppkit_caught = true;                                                        \
    } catch (...) {                                                                \
    }                                                                              \
    if (!cppkit_caught) {                                                          \
      ::cppkit::test::fail(__FILE__, __LINE__,                                     \
                           "EXPECT_THROW(" #expression ", " #exception_type       \
                           ") did not throw the expected type");                   \
    }                                                                              \
  } while (0)

#define CPPKIT_EXPECT_NO_THROW(expression)                                         \
  do {                                                                             \
    try {                                                                          \
      (void)(expression);                                                          \
    } catch (const std::exception& cppkit_error) {                                 \
      ::cppkit::test::fail(__FILE__, __LINE__,                                     \
                           std::string("EXPECT_NO_THROW(" #expression              \
                                       ") threw: ") +                              \
                               cppkit_error.what());                               \
    } catch (...) {                                                                \
      ::cppkit::test::fail(__FILE__, __LINE__,                                     \
                           "EXPECT_NO_THROW(" #expression ") threw");              \
    }                                                                              \
  } while (0)

#define EXPECT_TRUE CPPKIT_EXPECT_TRUE
#define EXPECT_FALSE CPPKIT_EXPECT_FALSE
#define EXPECT_EQ CPPKIT_EXPECT_EQ
#define EXPECT_NE CPPKIT_EXPECT_NE
#define EXPECT_LE CPPKIT_EXPECT_LE
#define EXPECT_THROW CPPKIT_EXPECT_THROW
#define EXPECT_NO_THROW CPPKIT_EXPECT_NO_THROW