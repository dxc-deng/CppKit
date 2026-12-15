#pragma once

#include <cppkit/Error.h>
#include <cppkit/config/Config.h>

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppkit::config {

struct ConfigIssue {
  std::string key;
  Error error;
};

// Fluent validation rules. Defaults are intentionally left to Config::get_or;
// the schema only validates required/optional presence and values.
class ConfigSchema {
 public:
  template <class T>
  ConfigSchema& required(std::string key) {
    const std::string name = key;
    validators_.push_back(Validator{
        std::move(key),
        [name](const Config& config) -> Status {
          auto value = config.get<T>(name);
          if (!value) {
            return std::unexpected(value.error());
          }
          return cppkit::ok();
        }});
    return *this;
  }

  template <class T>
  ConfigSchema& optional(std::string key) {
    const std::string name = key;
    validators_.push_back(Validator{
        std::move(key),
        [name](const Config& config) -> Status {
          if (!config.has(name)) {
            return cppkit::ok();
          }
          auto value = config.get<T>(name);
          if (!value) {
            return std::unexpected(value.error());
          }
          return cppkit::ok();
        }});
    return *this;
  }

  template <class T>
  ConfigSchema& range(std::string key, T minimum, T maximum) {
    const std::string name = key;
    validators_.push_back(Validator{
        std::move(key),
        [name, minimum, maximum](const Config& config) -> Status {
          if (!config.has(name)) {
            return cppkit::ok();
          }
          auto value = config.get<T>(name);
          if (!value) {
            return std::unexpected(value.error());
          }
          if (*value < minimum || *value > maximum) {
            return cppkit::fail(
                cppkit::errc::k_invalid_value,
                config.source() + ": key '" + name + "' is out of range");
          }
          return cppkit::ok();
        }});
    return *this;
  }

  Status validate(const Config& config,
                  std::vector<ConfigIssue>* issues = nullptr) const {
    if (issues != nullptr) {
      issues->clear();
    }
    Status first = cppkit::ok();
    for (const Validator& validator : validators_) {
      Status result = validator.check(config);
      if (!result) {
        if (issues != nullptr) {
          issues->push_back(ConfigIssue{validator.key, result.error()});
        }
        if (first) {
          first = std::unexpected(result.error());
        }
      }
    }
    return first;
  }

 private:
  struct Validator {
    std::string key;
    std::function<Status(const Config&)> check;
  };

  std::vector<Validator> validators_;
};

}  // namespace cppkit::config
