#include <cppkit/config/Config.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace cppkit::config {
namespace {

std::string_view trim_view(std::string_view text) {
  while (!text.empty() &&
         std::isspace(static_cast<unsigned char>(text.front())) != 0) {
    text.remove_prefix(1);
  }
  while (!text.empty() &&
         std::isspace(static_cast<unsigned char>(text.back())) != 0) {
    text.remove_suffix(1);
  }
  return text;
}

std::string trim_copy(std::string_view text) {
  const auto value = trim_view(text);
  return std::string(value);
}

std::string ascii_lower(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (char value : text) {
    if (value >= 'A' && value <= 'Z') {
      result.push_back(static_cast<char>(value - 'A' + 'a'));
    } else {
      result.push_back(value);
    }
  }
  return result;
}

std::unexpected<Error> syntax_failure(std::string_view source, std::size_t line,
                                      std::string message) {
  return cppkit::fail(cppkit::errc::k_protocol,
                      std::string(source) + ":" + std::to_string(line) + ": " +
                          std::move(message));
}

Result<std::string> parse_value(std::string_view raw, std::string_view source,
                                std::size_t line) {
  std::string_view value = trim_view(raw);
  if (value.empty()) {
    return std::string{};
  }

  const char quote = value.front();
  if (quote == '"' || quote == '\'') {
    std::string result;
    std::size_t index = 1;
    bool closed = false;
    while (index < value.size()) {
      const char current = value[index++];
      if (current == '\\') {
        if (index == value.size()) {
          return syntax_failure(source, line, "unterminated escape in value");
        }
        const char escaped = value[index++];
        switch (escaped) {
          case 'n':
            result.push_back('\n');
            break;
          case 'r':
            result.push_back('\r');
            break;
          case 't':
            result.push_back('\t');
            break;
          case '0':
            result.push_back('\0');
            break;
          case '\\':
          case '"':
          case '\'':
            result.push_back(escaped);
            break;
          default:
            result.push_back(escaped);
            break;
        }
        continue;
      }
      if (current == quote) {
        closed = true;
        break;
      }
      result.push_back(current);
    }

    if (!closed) {
      return syntax_failure(source, line, "unterminated quoted value");
    }

    std::string_view rest = trim_view(value.substr(index));
    if (!rest.empty() && rest.front() != '#' && rest.front() != ';') {
      return syntax_failure(source, line, "unexpected characters after quoted value");
    }
    return result;
  }

  std::size_t comment = std::string_view::npos;
  for (std::size_t i = 0; i < value.size(); ++i) {
    if ((value[i] == '#' || value[i] == ';') &&
        (i == 0 ||
         std::isspace(static_cast<unsigned char>(value[i - 1])) != 0)) {
      comment = i;
      break;
    }
  }
  if (comment != std::string_view::npos) {
    value = trim_view(value.substr(0, comment));
  }
  return std::string(value);
}

std::string normalize_number(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (char value : text) {
    if (value != '_' && value != '\'') {
      result.push_back(value);
    }
  }
  return result;
}

std::string quote_value(std::string_view value) {
  bool needs_quote = value.empty();
  for (char character : value) {
    if (std::isspace(static_cast<unsigned char>(character)) != 0 ||
        character == '#' || character == ';' || character == '=' ||
        character == ':' || character == '"' || character == '\\') {
      needs_quote = true;
      break;
    }
  }
  if (!needs_quote) {
    return std::string(value);
  }

  std::string result;
  result.reserve(value.size() + 2);
  result.push_back('"');
  for (char character : value) {
    switch (character) {
      case '"':
      case '\\':
        result.push_back('\\');
        result.push_back(character);
        break;
      case '\n':
        result += "\\n";
        break;
      case '\r':
        result += "\\r";
        break;
      case '\t':
        result += "\\t";
        break;
      case '\0':
        result += "\\0";
        break;
      default:
        result.push_back(character);
        break;
    }
  }
  result.push_back('"');
  return result;
}

template <class T>
Result<T> parse_integer(std::string_view value, const std::string& context) {
  const std::string normalized = normalize_number(trim_view(value));
  if (normalized.empty()) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        context + ": expected an integer");
  }

  T result{};
  std::string_view text = normalized;
  if (!text.empty() && text.front() == '+') {
    text.remove_prefix(1);
  }
  if (text.empty()) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        context + ": expected an integer");
  }

  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        context + ": invalid integer '" + normalized + "'");
  }
  return result;
}

std::string suffix_of(std::string_view value, std::string_view& number) {
  std::size_t split = value.size();
  while (split > 0 &&
         std::isalpha(static_cast<unsigned char>(value[split - 1])) != 0) {
    --split;
  }
  number = value.substr(0, split);
  return ascii_lower(value.substr(split));
}

}  // namespace

std::pair<std::string_view, std::string_view> Config::split_key(
    std::string_view key) noexcept {
  const std::size_t separator = key.rfind('.');
  if (separator == std::string_view::npos) {
    return {"", key};
  }
  return {key.substr(0, separator), key.substr(separator + 1)};
}

Result<Config> Config::load(std::string_view path) {
  std::ifstream input{std::string(path), std::ios::binary};
  if (!input) {
    const int error = errno;
    const std::error_code code =
        error != 0 ? std::error_code(error, std::generic_category())
                   : std::make_error_code(std::errc::io_error);
    return cppkit::fail(code, "open config file: " + std::string(path));
  }

  std::string text{std::istreambuf_iterator<char>(input),
                   std::istreambuf_iterator<char>()};
  if (input.bad()) {
    return cppkit::fail(cppkit::errc::k_io,
                        "read config file: " + std::string(path));
  }
  return parse(text, std::string(path));
}

Result<Config> Config::parse(std::string_view text, std::string source) {
  Config config;
  config.source_ = std::move(source);

  if (text.starts_with("\xEF\xBB\xBF")) {
    text.remove_prefix(3);
  }

  std::string section;
  std::size_t line_number = 0;
  std::size_t offset = 0;
  while (offset <= text.size()) {
    std::size_t end = text.find('\n', offset);
    if (end == std::string_view::npos) {
      end = text.size();
    }

    std::string_view line = text.substr(offset, end - offset);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    ++line_number;

    const std::string_view trimmed = trim_view(line);
    if (!trimmed.empty() && trimmed.front() != '#' && trimmed.front() != ';') {
      if (trimmed.front() == '[') {
        const std::size_t close = trimmed.find(']');
        if (close == std::string_view::npos) {
          return syntax_failure(config.source_, line_number,
                              "unterminated section header");
        }
        const std::string_view name = trim_view(trimmed.substr(1, close - 1));
        if (name.empty()) {
          return syntax_failure(config.source_, line_number,
                              "empty section name");
        }
        const std::string_view rest = trim_view(trimmed.substr(close + 1));
        if (!rest.empty() && rest.front() != '#' && rest.front() != ';') {
          return syntax_failure(config.source_, line_number,
                              "unexpected characters after section header");
        }
        section = std::string(name);
        config.sections_.try_emplace(section);
      } else {
        const std::size_t separator = trimmed.find_first_of("=:");
        if (separator == std::string_view::npos) {
          return syntax_failure(config.source_, line_number,
                              "expected '=' or ':' after key");
        }
        const std::string_view key = trim_view(trimmed.substr(0, separator));
        if (key.empty()) {
          return syntax_failure(config.source_, line_number, "empty key");
        }
        auto value = parse_value(trimmed.substr(separator + 1), config.source_,
                                 line_number);
        if (!value) {
          return std::unexpected(value.error());
        }
        config.sections_[section][std::string(key)] =
            Entry{std::move(*value), line_number, config.source_};
      }
    }

    if (end == text.size()) {
      break;
    }
    offset = end + 1;
  }

  return config;
}

bool Config::has(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return has(section, name);
}

bool Config::has(std::string_view section, std::string_view key) const {
  const auto section_it = sections_.find(section);
  return section_it != sections_.end() &&
         section_it->second.find(key) != section_it->second.end();
}

Result<const Config::Entry*> Config::lookup(std::string_view section,
                                            std::string_view key) const {
  const auto section_it = sections_.find(section);
  if (section_it == sections_.end()) {
    return cppkit::fail(cppkit::errc::k_not_found, missing_context(section, key));
  }
  const auto entry_it = section_it->second.find(key);
  if (entry_it == section_it->second.end()) {
    return cppkit::fail(cppkit::errc::k_not_found, missing_context(section, key));
  }
  return &entry_it->second;
}

std::string Config::missing_context(std::string_view section,
                                    std::string_view key) const {
  std::string name;
  if (!section.empty()) {
    name += section;
    name += '.';
  }
  name += key;
  return source_ + ": config key not found: " + name;
}

std::string Config::key_context(const Entry& entry, std::string_view key) const {
  const std::string& origin = entry.source.empty() ? source_ : entry.source;
  return origin + ":" + std::to_string(entry.line) + ": key '" +
         std::string(key) + "'";
}

Result<std::string> Config::get_string(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_string(section, name);
}

Result<std::string> Config::get_string(std::string_view section,
                                       std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }
  return (*entry)->value;
}

std::optional<std::string> Config::find(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return find(section, name);
}

std::optional<std::string> Config::find(std::string_view section,
                                        std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::nullopt;
  }
  return (*entry)->value;
}

Result<bool> Config::get_bool(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_bool(section, name);
}

Result<bool> Config::get_bool(std::string_view section, std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }

  const std::string value = ascii_lower(trim_view((*entry)->value));
  if (value == "true" || value == "yes" || value == "on" || value == "1") {
    return true;
  }
  if (value == "false" || value == "no" || value == "off" || value == "0") {
    return false;
  }
  return cppkit::fail(cppkit::errc::k_invalid_value,
                      key_context(**entry, key) + ": expected a boolean");
}

Result<std::int64_t> Config::get_int64(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_int64(section, name);
}

Result<std::int64_t> Config::get_int64(std::string_view section,
                                       std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }
  return parse_integer<std::int64_t>((*entry)->value, key_context(**entry, key));
}

Result<std::uint64_t> Config::get_uint64(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_uint64(section, name);
}

Result<std::uint64_t> Config::get_uint64(std::string_view section,
                                         std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }
  const std::string normalized = normalize_number(trim_view((*entry)->value));
  if (!normalized.empty() && normalized.front() == '-') {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": expected an unsigned integer");
  }
  return parse_integer<std::uint64_t>((*entry)->value, key_context(**entry, key));
}

Result<double> Config::get_double(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_double(section, name);
}

Result<double> Config::get_double(std::string_view section,
                                  std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }
  const std::string normalized = normalize_number(trim_view((*entry)->value));
  if (normalized.empty()) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": expected a number");
  }

  double value = 0.0;
  std::string_view text = normalized;
  if (!text.empty() && text.front() == '+') {
    text.remove_prefix(1);
  }
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": invalid number '" +
                            normalized + "'");
  }
  return value;
}

Result<std::chrono::milliseconds> Config::get_duration(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_duration(section, name);
}

Result<std::chrono::milliseconds> Config::get_duration(
    std::string_view section, std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }

  const std::string normalized = normalize_number(trim_view((*entry)->value));
  std::string_view number;
  const std::string suffix = suffix_of(normalized, number);
  number = trim_view(number);

  double multiplier = 1.0;
  if (suffix.empty() || suffix == "ms") {
    multiplier = 1.0;
  } else if (suffix == "ns") {
    multiplier = 0.000001;
  } else if (suffix == "us") {
    multiplier = 0.001;
  } else if (suffix == "s") {
    multiplier = 1000.0;
  } else if (suffix == "m") {
    multiplier = 60'000.0;
  } else if (suffix == "h") {
    multiplier = 3'600'000.0;
  } else if (suffix == "d") {
    multiplier = 86'400'000.0;
  } else {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": unknown duration suffix '" +
                            suffix + "'");
  }

  std::string_view number_text = number;
  if (!number_text.empty() && number_text.front() == '+') {
    number_text.remove_prefix(1);
  }

  double value = 0.0;
  const auto parsed =
      std::from_chars(number_text.data(), number_text.data() + number_text.size(), value);
  if (number_text.empty() || parsed.ec != std::errc{} ||
      parsed.ptr != number_text.data() + number_text.size() ||
      !std::isfinite(value)) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": invalid duration");
  }

  const double milliseconds = value * multiplier;
  if (milliseconds < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
      milliseconds > static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": duration out of range");
  }
  return std::chrono::milliseconds(
      static_cast<std::int64_t>(std::llround(milliseconds)));
}

Result<std::uint64_t> Config::get_size(std::string_view key) const {
  const auto [section, name] = split_key(key);
  return get_size(section, name);
}

Result<std::uint64_t> Config::get_size(std::string_view section,
                                       std::string_view key) const {
  auto entry = lookup(section, key);
  if (!entry) {
    return std::unexpected(entry.error());
  }

  const std::string normalized = normalize_number(trim_view((*entry)->value));
  std::string_view number;
  const std::string suffix = suffix_of(normalized, number);
  number = trim_view(number);

  std::uint64_t multiplier = 1;
  if (suffix.empty() || suffix == "b") {
    multiplier = 1;
  } else if (suffix == "kb") {
    multiplier = 1000;
  } else if (suffix == "kib") {
    multiplier = 1024;
  } else if (suffix == "mb") {
    multiplier = 1000ULL * 1000ULL;
  } else if (suffix == "mib") {
    multiplier = 1024ULL * 1024ULL;
  } else if (suffix == "gb") {
    multiplier = 1000ULL * 1000ULL * 1000ULL;
  } else if (suffix == "gib") {
    multiplier = 1024ULL * 1024ULL * 1024ULL;
  } else if (suffix == "tb") {
    multiplier = 1000ULL * 1000ULL * 1000ULL * 1000ULL;
  } else if (suffix == "tib") {
    multiplier = 1024ULL * 1024ULL * 1024ULL * 1024ULL;
  } else {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": unknown size suffix '" +
                            suffix + "'");
  }

  auto value = parse_integer<std::uint64_t>(number, key_context(**entry, key));
  if (!value) {
    return std::unexpected(value.error());
  }
  if (*value > std::numeric_limits<std::uint64_t>::max() / multiplier) {
    return cppkit::fail(cppkit::errc::k_invalid_value,
                        key_context(**entry, key) + ": size out of range");
  }
  return *value * multiplier;
}

void Config::set(std::string_view key, std::string value) {
  const auto [section, name] = split_key(key);
  set(section, name, std::move(value));
}

void Config::set(std::string_view section, std::string_view key,
                 std::string value) {
  sections_[std::string(section)][std::string(key)] =
      Entry{std::move(value), 0, source_};
}

bool Config::erase(std::string_view key) {
  const auto [section, name] = split_key(key);
  return erase(section, name);
}

bool Config::erase(std::string_view section, std::string_view key) {
  const auto section_it = sections_.find(section);
  if (section_it == sections_.end()) {
    return false;
  }
  const bool erased = section_it->second.erase(std::string(key)) != 0;
  if (erased && section_it->second.empty()) {
    sections_.erase(section_it);
  }
  return erased;
}

void Config::merge(const Config& other, bool override_existing) {
  for (const auto& [section, entries] : other.sections_) {
    for (const auto& [key, entry] : entries) {
      if (override_existing || !has(section, key)) {
        sections_[section][key] = entry;
      }
    }
  }
}

void Config::clear() noexcept { sections_.clear(); }

std::vector<std::string> Config::sections() const {
  std::vector<std::string> result;
  result.reserve(sections_.size());
  for (const auto& [name, entries] : sections_) {
    (void)entries;
    if (!name.empty()) {
      result.push_back(name);
    }
  }
  return result;
}

std::vector<std::string> Config::keys(std::string_view section) const {
  std::vector<std::string> result;
  const auto section_it = sections_.find(section);
  if (section_it == sections_.end()) {
    return result;
  }
  result.reserve(section_it->second.size());
  for (const auto& [key, entry] : section_it->second) {
    (void)entry;
    result.push_back(key);
  }
  return result;
}

std::string Config::to_string() const {
  std::string output;
  const auto write_section = [&output](std::string_view section,
                                       const Section& entries) {
    if (!section.empty()) {
      output += '[';
      output += section;
      output += "]\n";
    }
    for (const auto& [key, entry] : entries) {
      output += key;
      output += " = ";
      output += quote_value(entry.value);
      output += '\n';
    }
  };

  const auto default_it = sections_.find("");
  if (default_it != sections_.end()) {
    write_section("", default_it->second);
  }
  for (const auto& [section, entries] : sections_) {
    if (!section.empty()) {
      if (!output.empty()) {
        output += '\n';
      }
      write_section(section, entries);
    }
  }
  return output;
}

}  // namespace cppkit::config
