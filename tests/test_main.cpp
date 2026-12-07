#include "TestHarness.h"

#include <cstring>
#include <iostream>
#include <string>

namespace cppkit::test {

void fail(const char* file, int line, const std::string& message) {
  throw Failure(std::string(file) + ":" + std::to_string(line) + ": " + message);
}

int run_all(int argc, char** argv) {
  std::string filter;
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--filter=", 9) == 0) {
      filter = argv[i] + 9;
    }
  }

  int passed = 0;
  int failed = 0;
  for (const auto& test : registry()) {
    if (!filter.empty() && test.name.find(filter) == std::string::npos) {
      continue;
    }
    std::cout << "[ RUN      ] " << test.name << std::endl;
    try {
      test.function();
      ++passed;
      std::cout << "[       OK ] " << test.name << std::endl;
    } catch (const std::exception& ex) {
      ++failed;
      std::cout << "[  FAILED  ] " << test.name << ": " << ex.what() << std::endl;
    } catch (...) {
      ++failed;
      std::cout << "[  FAILED  ] " << test.name << ": unknown exception" << std::endl;
    }
  }

  std::cout << "\n" << passed << " passed, " << failed << " failed" << std::endl;
  return failed == 0 ? 0 : 1;
}

}  // namespace cppkit::test

int main(int argc, char** argv) {
  return cppkit::test::run_all(argc, argv);
}