#include "TestHarness.h"

#include <cppkit/http/HttpTypes.h>

#include <cstddef>
#include <string>

using cppkit::http::HttpHeaders;

TEST(HttpHeaders, InlineAndHeapEntries) {
  HttpHeaders headers;
  for (int i = 0; i < 8; ++i) {
    headers.set("X-Test-" + std::to_string(i), std::to_string(i));
  }
  EXPECT_EQ(headers.entries().size(), std::size_t{8});
  EXPECT_EQ(headers.get("X-Test-0"), std::string("0"));
  EXPECT_EQ(headers.get("X-Test-7"), std::string("7"));

  headers.set("X-Test-0", "updated");
  EXPECT_EQ(headers.get("X-Test-0"), std::string("updated"));
  EXPECT_EQ(headers.entries().size(), std::size_t{8});

  headers.erase("X-Test-3");
  EXPECT_FALSE(headers.contains("X-Test-3"));
  EXPECT_EQ(headers.entries().size(), std::size_t{7});
  EXPECT_FALSE(headers.empty());

  headers.add("X-Test-7", "duplicate");
  EXPECT_EQ(headers.entries().size(), std::size_t{8});
}
