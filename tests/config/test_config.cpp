#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/config/Config.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace cppkit;
using namespace cppkit::config;
using namespace std::chrono_literals;

namespace {

std::filesystem::path temp_config_path(const char* suffix) {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() /
         (std::string("cppkit-config-") + std::to_string(stamp) + suffix);
}

}  // namespace

TEST(Config, ParsesSectionsValuesAndComments) {
  const std::string text = R"(
; global comment
# another comment
global = 42
enabled = yes
name = "cpp kit"

[server]
host: 127.0.0.1
port = 8080
ratio = 1.5
timeout = 250ms
max_body = 1MiB
escaped = "line\nnext"
)";

  auto result = Config::parse(text, "test.ini");
  EXPECT_TRUE(result.has_value());
  Config config = std::move(*result);

  EXPECT_TRUE(config.has("global"));
  EXPECT_EQ(config.get<int>("global").value_or(0), 42);
  EXPECT_EQ(config.get<bool>("enabled").value_or(false), true);
  EXPECT_EQ(config.get<std::string>("name").value_or(""), std::string("cpp kit"));
  EXPECT_EQ(config.get_string("server.host").value_or(""), std::string("127.0.0.1"));
  EXPECT_EQ(config.get<int>("server.port").value_or(0), 8080);
  EXPECT_EQ(config.get<double>("server.ratio").value_or(0.0), 1.5);
  EXPECT_EQ(config.get<std::chrono::milliseconds>("server.timeout").value_or(0ms).count(),
            250);
  EXPECT_EQ(config.get_size("server.max_body").value_or(0), std::uint64_t{1024 * 1024});
  EXPECT_EQ(config.get_string("server.escaped").value_or(""), std::string("line\nnext"));
  EXPECT_EQ(config.sections().size(), std::size_t{1});
  EXPECT_EQ(config.keys("server").size(), std::size_t{6});
}

TEST(Config, MissingAndInvalidValuesReportStructuredErrors) {
  auto config = Config::parse("port = 8080\nratio = nope\n", "values.ini");
  EXPECT_TRUE(config.has_value());

  auto missing = config->get<int>("missing");
  EXPECT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code(), make_error_code(errc::k_not_found));
  EXPECT_TRUE(missing.error().context().find("values.ini") != std::string_view::npos);

  auto invalid = config->get<int>("ratio");
  EXPECT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.error().code(), make_error_code(errc::k_invalid_value));
  EXPECT_TRUE(invalid.error().context().find(":2:") != std::string_view::npos);

  auto range = config->get<std::uint8_t>("port");
  EXPECT_FALSE(range.has_value());
  EXPECT_EQ(range.error().code(), make_error_code(errc::k_invalid_value));
}

TEST(Config, RejectsMalformedSyntax) {
  auto missing_separator = Config::parse("key value\n", "bad.ini");
  EXPECT_FALSE(missing_separator.has_value());
  EXPECT_EQ(missing_separator.error().code(), make_error_code(errc::k_protocol));

  auto bad_section = Config::parse("[server\n", "bad.ini");
  EXPECT_FALSE(bad_section.has_value());
  EXPECT_EQ(bad_section.error().code(), make_error_code(errc::k_protocol));

  auto bad_quote = Config::parse("key = \"unterminated\n", "bad.ini");
  EXPECT_FALSE(bad_quote.has_value());
  EXPECT_EQ(bad_quote.error().code(), make_error_code(errc::k_protocol));
}

TEST(Config, QuotedValuesInlineCommentsAndBom) {
  const std::string text =
      "\xEF\xBB\xBF"
      "a = \"x # y\"\r\n"
      "b = value # comment\r\n"
      "c = value#keep\r\n"
      "[section]\r\n"
      "d = 'single quoted'\r\n";

  auto config = Config::parse(text, "quoted.ini");
  EXPECT_TRUE(config.has_value());
  EXPECT_EQ(config->get_string("a").value_or(""), std::string("x # y"));
  EXPECT_EQ(config->get_string("b").value_or(""), std::string("value"));
  EXPECT_EQ(config->get_string("c").value_or(""), std::string("value#keep"));
  EXPECT_EQ(config->get_string("section.d").value_or(""), std::string("single quoted"));
}

TEST(Config, SetMergeAndSerializeRoundTrip) {
  Config original;
  original.set("server.port", "8080");
  original.set("server.host", "localhost");
  original.set("message", "hello world");

  const std::string serialized = original.to_string();
  auto parsed = Config::parse(serialized, "serialized.ini");
  EXPECT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->get<int>("server.port").value_or(0), 8080);
  EXPECT_EQ(parsed->get_string("message").value_or(""), std::string("hello world"));

  Config overlay;
  overlay.set("server.port", "9090");
  overlay.set("server.timeout", "1s");
  parsed->merge(overlay, false);
  EXPECT_EQ(parsed->get<int>("server.port").value_or(0), 8080);
  EXPECT_EQ(parsed->get<std::chrono::milliseconds>("server.timeout").value_or(0ms).count(),
            1000);

  parsed->merge(overlay, true);
  EXPECT_EQ(parsed->get<int>("server.port").value_or(0), 9090);
  EXPECT_TRUE(parsed->erase("server.timeout"));
  EXPECT_FALSE(parsed->has("server.timeout"));
}

TEST(Config, DurationAndSizeSuffixes) {
  auto config = Config::parse(
      "a = 2s\n"
      "b = 1.5s\n"
      "c = 2KB\n"
      "d = 2KiB\n"
      "e = 1GiB\n",
      "units.ini");
  EXPECT_TRUE(config.has_value());
  EXPECT_EQ(config->get_duration("a").value_or(0ms).count(), 2000);
  EXPECT_EQ(config->get_duration("b").value_or(0ms).count(), 1500);
  EXPECT_EQ(config->get_size("c").value_or(0), std::uint64_t{2000});
  EXPECT_EQ(config->get_size("d").value_or(0), std::uint64_t{2048});
  EXPECT_EQ(config->get_size("e").value_or(0), std::uint64_t{1024ULL * 1024ULL * 1024ULL});
}

TEST(Config, LoadsFileAndReportsOpenFailures) {
  const auto path = temp_config_path(".ini");
  {
    std::ofstream output(path, std::ios::binary);
    output << "[app]\nname = file-config\n";
  }

  auto loaded = Config::load(path.string());
  EXPECT_TRUE(loaded.has_value());
  EXPECT_EQ(loaded->get_string("app.name").value_or(""), std::string("file-config"));
  EXPECT_EQ(loaded->source(), path.string());
  std::filesystem::remove(path);

  auto missing = Config::load((path.string() + ".missing").c_str());
  EXPECT_FALSE(missing.has_value());
}
