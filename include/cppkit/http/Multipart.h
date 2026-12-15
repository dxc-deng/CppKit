#pragma once

#include <cppkit/Error.h>

#include <string>
#include <string_view>
#include <vector>

namespace cppkit::http {

struct FormPart {
  std::string name;
  std::string filename;
  std::string content_type;
  std::string data;
};

// Parses a multipart/form-data body using the boundary from the Content-Type
// header. Returns k_protocol for malformed multipart input.
Result<std::vector<FormPart>> parse_multipart(std::string_view content_type,
                                              std::string_view body);

}  // namespace cppkit::http
