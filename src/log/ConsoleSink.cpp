#include <cppkit/log/ConsoleSink.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <cstdint>
#include <cstdio>
#include <string_view>

namespace cppkit::log {
namespace {

#ifdef _WIN32
// Classic conhost needs virtual terminal processing enabled before ANSI color
// sequences are interpreted instead of printed literally.
bool enable_virtual_terminal(std::FILE* stream) noexcept {
  const int descriptor = ::_fileno(stream);
  if (descriptor < 0) {
    return false;
  }
  const intptr_t raw_handle = ::_get_osfhandle(descriptor);
  if (raw_handle == -1) {
    return false;
  }

  const HANDLE handle = reinterpret_cast<HANDLE>(raw_handle);
  DWORD mode = 0;
  if (::GetConsoleMode(handle, &mode) == 0) {
    return false;
  }
  if ((mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0) {
    return true;
  }
  return ::SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}
#endif

bool is_terminal(std::FILE* stream) {
#ifdef _WIN32
  const int descriptor = ::_fileno(stream);
  return descriptor >= 0 && ::_isatty(descriptor) != 0 && enable_virtual_terminal(stream);
#else
  const int descriptor = ::fileno(stream);
  return descriptor >= 0 && ::isatty(descriptor) != 0;
#endif
}

}  // namespace

ConsoleSink::ConsoleSink(std::FILE* stream, ColorMode color, bool flush_each_line)
    : stream_(stream != nullptr ? stream : stderr),
      color_(color),
      flush_each_line_(flush_each_line) {}

ConsoleSink::~ConsoleSink() { (void)std::fflush(stream_); }

void ConsoleSink::write(const LogRecord& record, std::string_view line) {
  (void)record;
  const std::size_t written = std::fwrite(line.data(), 1, line.size(), stream_);
  (void)written;
  (void)std::fputc('\n', stream_);
  if (flush_each_line_) {
    (void)std::fflush(stream_);
  }
}

void ConsoleSink::flush_impl() { (void)std::fflush(stream_); }

bool ConsoleSink::color_enabled() const noexcept {
  switch (color_) {
    case ColorMode::k_never:
      return false;
    case ColorMode::k_always:
#ifdef _WIN32
      (void)enable_virtual_terminal(stream_);
#endif
      return true;
    case ColorMode::k_auto:
      return is_terminal(stream_);
  }
  return false;
}

}  // namespace cppkit::log
