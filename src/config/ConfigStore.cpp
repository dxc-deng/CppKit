#include <cppkit/config/ConfigStore.h>

#include <cctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
extern char** environ;
#endif

namespace cppkit::config {
namespace {

std::string lowercase(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (char value : text) {
    result.push_back(static_cast<char>(
        std::tolower(static_cast<unsigned char>(value))));
  }
  return result;
}

std::string env_key(std::string_view name) {
  std::string result;
  result.reserve(name.size());
  for (std::size_t i = 0; i < name.size(); ++i) {
    const char value = name[i];
    if (value == '_' && i + 1 < name.size() && name[i + 1] == '_') {
      result.push_back('.');
      ++i;
    } else {
      result.push_back(static_cast<char>(
          std::tolower(static_cast<unsigned char>(value))));
    }
  }
  return result;
}

std::vector<std::pair<std::string, std::string>> environment_entries() {
  std::vector<std::pair<std::string, std::string>> result;
#ifdef _WIN32
  LPCH block = ::GetEnvironmentStringsA();
  if (block == nullptr) {
    return result;
  }
  for (LPCH current = block; *current != '\0';) {
    std::string entry(current);
    const std::size_t separator = entry.find('=');
    if (separator != std::string::npos) {
      result.emplace_back(entry.substr(0, separator),
                          entry.substr(separator + 1));
    }
    current += entry.size() + 1;
  }
  ::FreeEnvironmentStringsA(block);
#else
  if (environ != nullptr) {
    for (char** current = environ; *current != nullptr; ++current) {
      std::string entry(*current);
      const std::size_t separator = entry.find('=');
      if (separator != std::string::npos) {
        result.emplace_back(entry.substr(0, separator),
                            entry.substr(separator + 1));
      }
    }
  }
#endif
  return result;
}

Config make_env_config(const std::string& prefix) {
  Config config;
  config.set_source("<env:" + prefix + ">");
  for (const auto& [name, value] : environment_entries()) {
    if (!name.starts_with(prefix)) {
      continue;
    }
    const std::string mapped = env_key(std::string_view(name).substr(prefix.size()));
    if (!mapped.empty()) {
      config.set(mapped, value);
    }
  }
  return config;
}

Result<Config> make_cli_config(const std::vector<std::string>& args) {
  Config config;
  config.set_source("<cli>");
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& argument = args[i];
    if (argument == "--") {
      break;
    }
    if (argument.empty() || argument.front() != '-') {
      continue;
    }

    const std::size_t prefix =
        argument.starts_with("--") ? 2 : 1;
    const std::string_view body =
        std::string_view(argument).substr(prefix);
    if (body.empty()) {
      continue;
    }

    const std::size_t separator = body.find('=');
    if (separator == std::string_view::npos) {
      if (i + 1 >= args.size() || args[i + 1].starts_with("-")) {
        return cppkit::fail(cppkit::errc::k_invalid_value,
                            "<cli>: option '--" + std::string(body) +
                                "' requires a value");
      }
      const std::string key(body);
      if (key.empty()) {
        return cppkit::fail(cppkit::errc::k_invalid_value,
                            "<cli>: empty option name");
      }
      config.set(key, args[++i]);
      continue;
    }

    const std::string key(body.substr(0, separator));
    if (key.empty()) {
      return cppkit::fail(cppkit::errc::k_invalid_value,
                          "<cli>: empty option name");
    }
    config.set(key, std::string(body.substr(separator + 1)));
  }
  return config;
}

}  // namespace

ConfigStoreBuilder& ConfigStoreBuilder::add_cli(int argc, const char* const* argv) {
  Source source;
  source.kind = Kind::k_cli;
  for (int i = 1; i < argc; ++i) {
    if (argv != nullptr && argv[i] != nullptr) {
      source.args.emplace_back(argv[i]);
    }
  }
  sources_.push_back(std::move(source));
  return *this;
}

Result<ConfigStore> ConfigStoreBuilder::build() const {
  Config merged;
  merged.set_source("<config-store>");

  for (const Source& source : sources_) {
    switch (source.kind) {
      case Kind::k_file: {
        std::error_code error;
        const bool exists = std::filesystem::exists(source.path, error);
        if (error) {
          return cppkit::fail(error,
                              "check config file: " + source.path);
        }
        if (!exists) {
          if (source.optional) {
            continue;
          }
          return cppkit::fail(cppkit::errc::k_not_found,
                              "config file not found: " + source.path);
        }
        auto loaded = Config::load(source.path);
        if (!loaded) {
          return std::unexpected(loaded.error());
        }
        merged.merge(*loaded, true);
        break;
      }
      case Kind::k_config:
        merged.merge(source.config, true);
        break;
      case Kind::k_env:
        merged.merge(make_env_config(source.prefix), true);
        break;
      case Kind::k_cli: {
        auto cli = make_cli_config(source.args);
        if (!cli) {
          return std::unexpected(cli.error());
        }
        merged.merge(*cli, true);
        break;
      }
    }
  }

  return ConfigStore(std::move(merged));
}

}  // namespace cppkit::config
