#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/config/ConfigSchema.h>
#include <cppkit/config/ConfigStore.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace cppkit;
using namespace cppkit::config;
using namespace std::chrono_literals;

namespace {

std::filesystem::path temp_path(const char* name) {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() /
         (std::string("cppkit-") + name + "-" + std::to_string(stamp) + ".ini");
}

void set_env(const char* name, const char* value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

void clear_env(const char* name) {
#ifdef _WIN32
  _putenv_s(name, "");
#else
  unsetenv(name);
#endif
}

}  // namespace

TEST(ConfigStore, LayeredFileEnvAndCliPrecedence) {
  const auto defaults_path = temp_path("defaults");
  {
    std::ofstream output(defaults_path, std::ios::binary);
    output << "[server]\nhost = default-host\nport = 80\n";
  }

  set_env("CPPKIT_CFGTEST_SERVER__TIMEOUT", "2s");
  set_env("CPPKIT_CFGTEST_DEBUG", "true");

  Config overlay;
  overlay.set("server.port", "8080");

  const char* argv[] = {"app", "--server.port=9000", "--debug=false"};
  auto store = ConfigStoreBuilder()
                   .add_file(defaults_path.string())
                   .add_config(overlay)
                   .add_env("CPPKIT_CFGTEST_")
                   .add_cli(3, argv)
                   .add_file_if_exists((defaults_path.string() + ".missing"))
                   .build();

  clear_env("CPPKIT_CFGTEST_SERVER__TIMEOUT");
  clear_env("CPPKIT_CFGTEST_DEBUG");
  std::filesystem::remove(defaults_path);

  EXPECT_TRUE(store.has_value());
  EXPECT_EQ(store->get_string("server.host").value_or(""),
            std::string("default-host"));
  EXPECT_EQ(store->get<int>("server.port").value_or(0), 9000);
  EXPECT_EQ(store->get<std::chrono::milliseconds>("server.timeout")
                .value_or(0ms)
                .count(),
            2000);
  EXPECT_EQ(store->get<bool>("debug").value_or(true), false);
  EXPECT_EQ(store->get<std::string>("server.port").value_or(""),
            std::string("9000"));
}

TEST(ConfigStore, MissingRequiredFileAndCliValueErrors) {
  const auto missing = temp_path("missing");
  auto required = ConfigStoreBuilder().add_file(missing.string()).build();
  EXPECT_FALSE(required.has_value());
  EXPECT_EQ(required.error().code(), make_error_code(errc::k_not_found));

  auto optional = ConfigStoreBuilder()
                      .add_file_if_exists(missing.string())
                      .build();
  EXPECT_TRUE(optional.has_value());

  const char* argv[] = {"app", "--server.port"};
  auto bad_cli =
      ConfigStoreBuilder().add_cli(2, argv).build();
  EXPECT_FALSE(bad_cli.has_value());
  EXPECT_EQ(bad_cli.error().code(), make_error_code(errc::k_invalid_value));
}

TEST(ConfigStore, MergedEntriesKeepTheirSourceForDiagnostics) {
  const auto path = temp_path("bad-value");
  {
    std::ofstream output(path, std::ios::binary);
    output << "[server]\nport = not-a-number\n";
  }

  auto store = ConfigStoreBuilder()
                   .add_file(path.string())
                   .add_cli(0, nullptr)
                   .build();
  EXPECT_TRUE(store.has_value());

  auto port = store->get<int>("server.port");
  EXPECT_FALSE(port.has_value());
  EXPECT_EQ(port.error().code(), make_error_code(errc::k_invalid_value));
  EXPECT_TRUE(port.error().context().find(path.string()) != std::string_view::npos);

  std::filesystem::remove(path);
}

TEST(ConfigSchema, RequiredOptionalAndRangeValidation) {
  auto config = Config::parse("[server]\nport = 70000\n", "schema.ini");
  EXPECT_TRUE(config.has_value());

  ConfigSchema schema;
  schema.required<int>("server.port")
      .range<int>("server.port", 1, 65535)
      .required<std::string>("server.host")
      .optional<bool>("server.tls");

  std::vector<ConfigIssue> issues;
  Status result = schema.validate(*config, &issues);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(issues.size(), std::size_t{2});
  EXPECT_EQ(issues[0].key, std::string("server.port"));
  EXPECT_EQ(issues[1].key, std::string("server.host"));

  auto valid = Config::parse(
      "[server]\nport = 8080\nhost = localhost\n", "valid.ini");
  EXPECT_TRUE(valid.has_value());
  std::vector<ConfigIssue> valid_issues;
  EXPECT_TRUE(schema.validate(*valid, &valid_issues).has_value());
  EXPECT_TRUE(valid_issues.empty());
}
