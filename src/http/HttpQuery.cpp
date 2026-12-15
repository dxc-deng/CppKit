#include <cppkit/http/HttpQuery.h>

#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace cppkit::http {
namespace {

int hex_value(char value) {
  if (value >= '0' && value <= '9') {
    return value - '0';
  }
  if (value >= 'a' && value <= 'f') {
    return value - 'a' + 10;
  }
  if (value >= 'A' && value <= 'F') {
    return value - 'A' + 10;
  }
  return -1;
}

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

Result<void> parse_pairs(std::string_view input, bool plus_as_space,
                         QueryParams& output) {
  std::size_t offset = 0;
  while (offset <= input.size()) {
    std::size_t end = input.find('&', offset);
    if (end == std::string_view::npos) {
      end = input.size();
    }
    const std::string_view pair = input.substr(offset, end - offset);
    if (!pair.empty()) {
      const std::size_t separator = pair.find('=');
      const std::string_view raw_name =
          separator == std::string_view::npos ? pair : pair.substr(0, separator);
      const std::string_view raw_value =
          separator == std::string_view::npos ? std::string_view{}
                                              : pair.substr(separator + 1);
      auto name = url_decode(raw_name, plus_as_space);
      if (!name) {
        return std::unexpected(name.error());
      }
      auto value = url_decode(raw_value, plus_as_space);
      if (!value) {
        return std::unexpected(value.error());
      }
      output.add(std::move(*name), std::move(*value));
    }
    if (end == input.size()) {
      break;
    }
    offset = end + 1;
  }
  return cppkit::ok();
}

}  // namespace

void QueryParams::add(std::string name, std::string value) {
  entries_.emplace_back(std::move(name), std::move(value));
}

const std::string* QueryParams::find(std::string_view name) const {
  for (const auto& [key, value] : entries_) {
    if (key == name) {
      return &value;
    }
  }
  return nullptr;
}

std::string QueryParams::get(std::string_view name,
                             std::string_view fallback) const {
  const std::string* value = find(name);
  return value != nullptr ? *value : std::string(fallback);
}

bool QueryParams::has(std::string_view name) const {
  return find(name) != nullptr;
}

Result<std::string> url_decode(std::string_view text, bool plus_as_space) {
  std::string output;
  output.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char current = text[i];
    if (current == '%' ) {
      if (i + 2 >= text.size()) {
        return cppkit::fail(cppkit::errc::k_invalid_value,
                            "invalid percent encoding in URL component");
      }
      const int high = hex_value(text[i + 1]);
      const int low = hex_value(text[i + 2]);
      if (high < 0 || low < 0) {
        return cppkit::fail(cppkit::errc::k_invalid_value,
                            "invalid percent encoding in URL component");
      }
      output.push_back(static_cast<char>((high << 4) | low));
      i += 2;
      continue;
    }
    if (plus_as_space && current == '+') {
      output.push_back(' ');
    } else {
      output.push_back(current);
    }
  }
  return output;
}

std::string url_encode(std::string_view text) {
  static constexpr char k_hex[] = "0123456789ABCDEF";
  std::string output;
  output.reserve(text.size());
  for (char value : text) {
    const unsigned char byte = static_cast<unsigned char>(value);
    const bool unreserved =
        (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
        (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
        byte == '.' || byte == '~';
    if (unreserved) {
      output.push_back(value);
    } else {
      output.push_back('%');
      output.push_back(k_hex[(byte >> 4) & 0x0F]);
      output.push_back(k_hex[byte & 0x0F]);
    }
  }
  return output;
}

Result<QueryParams> parse_query(std::string_view query) {
  QueryParams params;
  if (query.starts_with('?')) {
    query.remove_prefix(1);
  }
  auto status = parse_pairs(query, true, params);
  if (!status) {
    return std::unexpected(status.error());
  }
  return params;
}

Result<QueryParams> parse_urlencoded(std::string_view body) {
  QueryParams params;
  auto status = parse_pairs(body, true, params);
  if (!status) {
    return std::unexpected(status.error());
  }
  return params;
}

Result<std::vector<Cookie>> parse_cookie_header(std::string_view header) {
  std::vector<Cookie> cookies;
  std::size_t offset = 0;
  while (offset <= header.size()) {
    std::size_t end = header.find(';', offset);
    if (end == std::string_view::npos) {
      end = header.size();
    }
    const std::string_view part = trim_view(header.substr(offset, end - offset));
    if (!part.empty()) {
      const std::size_t separator = part.find('=');
      if (separator == std::string_view::npos) {
        return cppkit::fail(cppkit::errc::k_invalid_value,
                            "invalid cookie pair");
      }
      Cookie cookie;
      cookie.name = std::string(trim_view(part.substr(0, separator)));
      cookie.value = std::string(trim_view(part.substr(separator + 1)));
      if (cookie.name.empty()) {
        return cppkit::fail(cppkit::errc::k_invalid_value,
                            "cookie name is empty");
      }
      cookies.push_back(std::move(cookie));
    }
    if (end == header.size()) {
      break;
    }
    offset = end + 1;
  }
  return cookies;
}

std::string serialize_cookies(const std::vector<Cookie>& cookies) {
  std::string output;
  for (const Cookie& cookie : cookies) {
    if (!output.empty()) {
      output += "; ";
    }
    output += cookie.name;
    output += '=';
    output += cookie.value;
  }
  return output;
}

}  // namespace cppkit::http
