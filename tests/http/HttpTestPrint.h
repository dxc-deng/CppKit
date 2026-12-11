#pragma once

#include <cppkit/http/HttpParser.h>

#include <ostream>

namespace cppkit::http {

inline std::ostream& operator<<(std::ostream& stream, ParseState state) {
  switch (state) {
    case ParseState::k_need_more:
      return stream << "need_more";
    case ParseState::k_complete:
      return stream << "complete";
    case ParseState::k_error:
      return stream << "error";
  }
  return stream;
}

}  // namespace cppkit::http
