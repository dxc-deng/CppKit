#pragma once

#include <cppkit/Error.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppkit::http {

// Ordered key/value pairs parsed from a URL query or urlencoded form body.
class QueryParams {
 public:
  void add(std::string name, std::string value);

  const std::string* find(std::string_view name) const;
  std::string get(std::string_view name, std::string_view fallback = {}) const;
  bool has(std::string_view name) const;

  std::size_t size() const noexcept { return entries_.size(); }
  bool empty() const noexcept { return entries_.empty(); }
  std::span<const std::pair<std::string, std::string>> entries() const noexcept {
    return {entries_.data(), entries_.size()};
  }

 private:
  std::vector<std::pair<std::string, std::string>> entries_;
};

Result<std::string> url_decode(std::string_view text, bool plus_as_space = true);
std::string url_encode(std::string_view text);

Result<QueryParams> parse_query(std::string_view query);
Result<QueryParams> parse_urlencoded(std::string_view body);

struct Cookie {
  std::string name;
  std::string value;
};

Result<std::vector<Cookie>> parse_cookie_header(std::string_view header);
std::string serialize_cookies(const std::vector<Cookie>& cookies);

}  // namespace cppkit::http
