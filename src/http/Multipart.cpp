#include <cppkit/http/Multipart.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace cppkit::http {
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

std::string lower_copy(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (char value : text) {
    result.push_back(static_cast<char>(
        std::tolower(static_cast<unsigned char>(value))));
  }
  return result;
}

Result<std::string> boundary_from_content_type(std::string_view content_type) {
  const std::string lower = lower_copy(content_type);
  const std::size_t position = lower.find("boundary=");
  if (position == std::string::npos) {
    return cppkit::fail(cppkit::errc::k_protocol,
                        "multipart: missing boundary in Content-Type");
  }
  std::string_view value = trim_view(content_type.substr(position + 9));
  if (!value.empty() && value.front() == '"') {
    value.remove_prefix(1);
    const std::size_t quote = value.find('"');
    if (quote == std::string_view::npos) {
      return cppkit::fail(cppkit::errc::k_protocol,
                          "multipart: unterminated boundary quote");
    }
    value = value.substr(0, quote);
  } else {
    const std::size_t separator = value.find(';');
    if (separator != std::string_view::npos) {
      value = value.substr(0, separator);
    }
    value = trim_view(value);
  }
  if (value.empty()) {
    return cppkit::fail(cppkit::errc::k_protocol, "multipart: empty boundary");
  }
  return std::string(value);
}

std::string_view header_value(std::string_view headers, std::string_view name) {
  std::size_t offset = 0;
  while (offset < headers.size()) {
    std::size_t end = headers.find('\n', offset);
    if (end == std::string_view::npos) {
      end = headers.size();
    }
    std::string_view line = headers.substr(offset, end - offset);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    const std::size_t separator = line.find(':');
    if (separator != std::string_view::npos) {
      const std::string_view key = trim_view(line.substr(0, separator));
      if (lower_copy(key) == lower_copy(name)) {
        return trim_view(line.substr(separator + 1));
      }
    }
    if (end == headers.size()) {
      break;
    }
    offset = end + 1;
  }
  return {};
}

std::string extract_disposition_param(std::string_view header,
                                      std::string_view param) {
  const std::string lower = lower_copy(header);
  const std::string needle = lower_copy(param);
  std::size_t search = 0;
  while (search < lower.size()) {
    const std::size_t position = lower.find(needle, search);
    if (position == std::string::npos) {
      return {};
    }
    const bool boundary_ok =
        position == 0 || lower[position - 1] == ';' ||
        std::isspace(static_cast<unsigned char>(lower[position - 1])) != 0;
    search = position + needle.size();
    if (!boundary_ok) {
      continue;
    }

    std::string_view rest = trim_view(header.substr(search));
    if (rest.empty() || rest.front() != '=') {
      continue;
    }
    rest.remove_prefix(1);
    rest = trim_view(rest);
    if (rest.empty()) {
      return {};
    }
    if (rest.front() == '"') {
      rest.remove_prefix(1);
      const std::size_t quote = rest.find('"');
      if (quote == std::string_view::npos) {
        return {};
      }
      return std::string(rest.substr(0, quote));
    }
    const std::size_t separator = rest.find(';');
    if (separator != std::string_view::npos) {
      rest = rest.substr(0, separator);
    }
    return std::string(trim_view(rest));
  }
  return {};
}

Result<FormPart> parse_part(std::string_view headers, std::string_view data) {
  const std::string_view disposition = header_value(headers, "content-disposition");
  if (disposition.empty()) {
    return cppkit::fail(cppkit::errc::k_protocol,
                        "multipart: part missing Content-Disposition");
  }

  FormPart part;
  part.name = extract_disposition_param(disposition, "name");
  part.filename = extract_disposition_param(disposition, "filename");
  part.content_type = std::string(header_value(headers, "content-type"));
  part.data = std::string(data);
  if (part.name.empty()) {
    return cppkit::fail(cppkit::errc::k_protocol,
                        "multipart: part missing name");
  }
  return part;
}

}  // namespace

Result<std::vector<FormPart>> parse_multipart(std::string_view content_type,
                                              std::string_view body) {
  auto boundary = boundary_from_content_type(content_type);
  if (!boundary) {
    return std::unexpected(boundary.error());
  }

  const std::string delimiter = "--" + *boundary;
  std::size_t position = body.find(delimiter);
  if (position == std::string_view::npos) {
    return cppkit::fail(cppkit::errc::k_protocol,
                        "multipart: boundary not found in body");
  }

  std::vector<FormPart> parts;
  while (true) {
    position += delimiter.size();
    if (position + 2 <= body.size() &&
        body.substr(position, 2) == "--") {
      break;
    }
    if (position + 2 <= body.size() &&
        body.substr(position, 2) == "\r\n") {
      position += 2;
    } else if (position < body.size() && body[position] == '\n') {
      ++position;
    } else {
      return cppkit::fail(cppkit::errc::k_protocol,
                          "multipart: malformed part delimiter");
    }

    std::size_t header_end = body.find("\r\n\r\n", position);
    std::size_t header_separator = 4;
    if (header_end == std::string_view::npos) {
      header_end = body.find("\n\n", position);
      header_separator = 2;
    }
    if (header_end == std::string_view::npos) {
      return cppkit::fail(cppkit::errc::k_protocol,
                          "multipart: malformed part headers");
    }

    const std::string_view headers = body.substr(position, header_end - position);
    const std::size_t content_start = header_end + header_separator;
    const std::size_t next = body.find(delimiter, content_start);
    if (next == std::string_view::npos) {
      return cppkit::fail(cppkit::errc::k_protocol,
                          "multipart: missing closing boundary");
    }

    std::size_t content_end = next;
    if (content_end >= content_start + 2 &&
        body.substr(content_end - 2, 2) == "\r\n") {
      content_end -= 2;
    } else if (content_end > content_start && body[content_end - 1] == '\n') {
      --content_end;
    }

    auto part = parse_part(headers,
                           body.substr(content_start, content_end - content_start));
    if (!part) {
      return std::unexpected(part.error());
    }
    parts.push_back(std::move(*part));
    position = next;
  }

  return parts;
}

}  // namespace cppkit::http
