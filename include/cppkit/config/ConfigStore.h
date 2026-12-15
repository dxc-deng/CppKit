#pragma once

#include <cppkit/config/Config.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppkit::config {

class ConfigStoreBuilder;

// Layered configuration: sources are merged in insertion order (later wins).
class ConfigStore {
 public:
  ConfigStore() = default;

  bool has(std::string_view key) const { return config_.has(key); }
  bool has(std::string_view section, std::string_view key) const {
    return config_.has(section, key);
  }

  Result<std::string> get_string(std::string_view key) const {
    return config_.get_string(key);
  }
  Result<bool> get_bool(std::string_view key) const {
    return config_.get_bool(key);
  }
  Result<std::int64_t> get_int64(std::string_view key) const {
    return config_.get_int64(key);
  }
  Result<std::uint64_t> get_uint64(std::string_view key) const {
    return config_.get_uint64(key);
  }
  Result<double> get_double(std::string_view key) const {
    return config_.get_double(key);
  }
  Result<std::chrono::milliseconds> get_duration(std::string_view key) const {
    return config_.get_duration(key);
  }
  Result<std::uint64_t> get_size(std::string_view key) const {
    return config_.get_size(key);
  }

  template <class T>
  Result<T> get(std::string_view key) const {
    return config_.get<T>(key);
  }

  template <class T>
  T get_or(std::string_view key, T fallback) const {
    return config_.get_or<T>(key, std::move(fallback));
  }

  std::optional<std::string> find(std::string_view key) const {
    return config_.find(key);
  }

  std::vector<std::string> sections() const { return config_.sections(); }
  std::vector<std::string> keys(std::string_view section = {}) const {
    return config_.keys(section);
  }

  const Config& merged() const noexcept { return config_; }

 private:
  friend class ConfigStoreBuilder;
  explicit ConfigStore(Config config) : config_(std::move(config)) {}
  Config config_;
};

class ConfigStoreBuilder {
 public:
  ConfigStoreBuilder& add_file(std::string path) {
    Source source;
    source.kind = Kind::k_file;
    source.path = std::move(path);
    sources_.push_back(std::move(source));
    return *this;
  }

  ConfigStoreBuilder& add_file_if_exists(std::string path) {
    Source source;
    source.kind = Kind::k_file;
    source.path = std::move(path);
    source.optional = true;
    sources_.push_back(std::move(source));
    return *this;
  }

  ConfigStoreBuilder& add_config(Config config) {
    Source source;
    source.kind = Kind::k_config;
    source.config = std::move(config);
    sources_.push_back(std::move(source));
    return *this;
  }

  ConfigStoreBuilder& add_env(std::string prefix = "CPPKIT_") {
    Source source;
    source.kind = Kind::k_env;
    source.prefix = std::move(prefix);
    sources_.push_back(std::move(source));
    return *this;
  }

  ConfigStoreBuilder& add_cli(int argc, const char* const* argv);

  Result<ConfigStore> build() const;

 private:
  enum class Kind {
    k_file,
    k_config,
    k_env,
    k_cli,
  };

  struct Source {
    Kind kind = Kind::k_config;
    std::string path;
    bool optional = false;
    Config config;
    std::string prefix;
    std::vector<std::string> args;
  };

  std::vector<Source> sources_;
};

}  // namespace cppkit::config
