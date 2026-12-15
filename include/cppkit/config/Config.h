#pragma once

#include <cppkit/Error.h>

#include <chrono>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace cppkit::config {

// INI-style configuration reader.
//
// Supported syntax:
//   [section]
//   key = value
//   key: value
//   ; comment       # comment
//
// Values may be quoted with single or double quotes and support \n, \r, \t,
// \\, \", \' and \0 escapes. Unquoted values may end with an inline comment
// introduced by whitespace followed by '#' or ';'.
class Config {
 public:
  Config() = default;

  // Reads and parses a file. The returned Config records the path as its
  // source for error messages.
  static Result<Config> load(std::string_view path);

  // Parses in-memory INI text. source is used only for diagnostics.
  static Result<Config> parse(std::string_view text,
                              std::string source = "<memory>");

  bool has(std::string_view key) const;
  bool has(std::string_view section, std::string_view key) const;

  Result<std::string> get_string(std::string_view key) const;
  Result<std::string> get_string(std::string_view section,
                                 std::string_view key) const;

  Result<bool> get_bool(std::string_view key) const;
  Result<bool> get_bool(std::string_view section, std::string_view key) const;

  Result<std::int64_t> get_int64(std::string_view key) const;
  Result<std::int64_t> get_int64(std::string_view section,
                                 std::string_view key) const;

  Result<std::uint64_t> get_uint64(std::string_view key) const;
  Result<std::uint64_t> get_uint64(std::string_view section,
                                   std::string_view key) const;

  Result<double> get_double(std::string_view key) const;
  Result<double> get_double(std::string_view section, std::string_view key) const;

  // Parses ns/us/ms/s/m/h/d suffixes. A value without a suffix is milliseconds.
  Result<std::chrono::milliseconds> get_duration(std::string_view key) const;
  Result<std::chrono::milliseconds> get_duration(std::string_view section,
                                                 std::string_view key) const;

  // Parses B/KB/KiB/MB/MiB/GB/GiB/TB/TiB suffixes. A value without a suffix is
  // bytes.
  Result<std::uint64_t> get_size(std::string_view key) const;
  Result<std::uint64_t> get_size(std::string_view section,
                                 std::string_view key) const;

  template <class T>
  Result<T> get(std::string_view key) const {
    if constexpr (std::is_same_v<T, std::string>) {
      return get_string(key);
    } else if constexpr (std::is_same_v<T, bool>) {
      return get_bool(key);
    } else if constexpr (std::is_same_v<T, std::chrono::milliseconds>) {
      return get_duration(key);
    } else if constexpr (std::is_integral_v<T>) {
      if constexpr (std::is_signed_v<T>) {
        auto value = get_int64(key);
        if (!value) {
          return std::unexpected(value.error());
        }
        return narrow_signed<T>(*value, key);
      } else {
        auto value = get_uint64(key);
        if (!value) {
          return std::unexpected(value.error());
        }
        return narrow_unsigned<T>(*value, key);
      }
    } else if constexpr (std::is_floating_point_v<T>) {
      auto value = get_double(key);
      if (!value) {
        return std::unexpected(value.error());
      }
      return static_cast<T>(*value);
    } else {
      static_assert(sizeof(T) == 0, "Config::get<T> does not support this type");
    }
  }

  template <class T>
  Result<T> get(std::string_view section, std::string_view key) const {
    if constexpr (std::is_same_v<T, std::string>) {
      return get_string(section, key);
    } else if constexpr (std::is_same_v<T, bool>) {
      return get_bool(section, key);
    } else if constexpr (std::is_same_v<T, std::chrono::milliseconds>) {
      return get_duration(section, key);
    } else if constexpr (std::is_integral_v<T>) {
      if constexpr (std::is_signed_v<T>) {
        auto value = get_int64(section, key);
        if (!value) {
          return std::unexpected(value.error());
        }
        return narrow_signed<T>(*value, key);
      } else {
        auto value = get_uint64(section, key);
        if (!value) {
          return std::unexpected(value.error());
        }
        return narrow_unsigned<T>(*value, key);
      }
    } else if constexpr (std::is_floating_point_v<T>) {
      auto value = get_double(section, key);
      if (!value) {
        return std::unexpected(value.error());
      }
      return static_cast<T>(*value);
    } else {
      static_assert(sizeof(T) == 0, "Config::get<T> does not support this type");
    }
  }

  template <class T>
  T get_or(std::string_view key, T fallback) const {
    auto value = get<T>(key);
    return value ? std::move(*value) : std::move(fallback);
  }

  template <class T>
  T get_or(std::string_view section, std::string_view key, T fallback) const {
    auto value = get<T>(section, key);
    return value ? std::move(*value) : std::move(fallback);
  }

  std::optional<std::string> find(std::string_view key) const;
  std::optional<std::string> find(std::string_view section,
                                  std::string_view key) const;

  void set(std::string_view key, std::string value);
  void set(std::string_view section, std::string_view key, std::string value);

  bool erase(std::string_view key);
  bool erase(std::string_view section, std::string_view key);

  // Copies entries from other. Existing values are replaced only when
  // override_existing is true.
  void merge(const Config& other, bool override_existing = true);

  void clear() noexcept;

  std::vector<std::string> sections() const;
  std::vector<std::string> keys(std::string_view section = {}) const;

  const std::string& source() const noexcept { return source_; }
  void set_source(std::string source) { source_ = std::move(source); }

  // Serializes back to INI. Ordering is deterministic (sorted sections/keys).
  std::string to_string() const;

 private:
  struct Entry {
    std::string value;
    std::size_t line = 0;
    std::string source;
  };

  using Section = std::map<std::string, Entry, std::less<>>;
  using Sections = std::map<std::string, Section, std::less<>>;

  static std::pair<std::string_view, std::string_view> split_key(
      std::string_view key) noexcept;

  Result<const Entry*> lookup(std::string_view section,
                              std::string_view key) const;
  std::string key_context(const Entry& entry, std::string_view key) const;
  std::string missing_context(std::string_view section,
                              std::string_view key) const;

  template <class T>
  Result<T> narrow_signed(std::int64_t value, std::string_view key) const {
    if (value < static_cast<std::int64_t>(std::numeric_limits<T>::min()) ||
        value > static_cast<std::int64_t>(std::numeric_limits<T>::max())) {
      return cppkit::fail(cppkit::errc::k_invalid_value,
                          source_ + ": key '" + std::string(key) +
                              "' is out of range");
    }
    return static_cast<T>(value);
  }

  template <class T>
  Result<T> narrow_unsigned(std::uint64_t value, std::string_view key) const {
    if (value > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) {
      return cppkit::fail(cppkit::errc::k_invalid_value,
                          source_ + ": key '" + std::string(key) +
                              "' is out of range");
    }
    return static_cast<T>(value);
  }

  Sections sections_;
  std::string source_ = "<memory>";
};

}  // namespace cppkit::config
