#include <cppkit/log/FileSink.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <utility>

namespace cppkit::log {

FileSink::FileSink(std::string path, bool truncate, bool create_directories,
                   bool fallback_to_stderr, bool flush_each_line)
    : path_(std::move(path)),
      create_directories_(create_directories),
      fallback_to_stderr_(fallback_to_stderr),
      flush_each_line_(flush_each_line) {
  (void)open_file(truncate);
}

FileSink::~FileSink() {
  if (file_ != nullptr) {
    (void)std::fflush(file_);
    (void)std::fclose(file_);
  }
}

bool FileSink::is_open() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return file_ != nullptr;
}

bool FileSink::reopen() {
  std::lock_guard<std::mutex> lock(mutex_);
  return open_file(false);
}

bool FileSink::open_file(bool truncate) {
  close_file();

  std::error_code error;
  if (create_directories_) {
    const std::filesystem::path parent = std::filesystem::path(path_).parent_path();
    if (!parent.empty()) {
      (void)std::filesystem::create_directories(parent, error);
    }
  }

  file_ = std::fopen(path_.c_str(), truncate ? "wb" : "ab");
  if (file_ == nullptr) {
    last_error_ = Error(std::error_code(errno, std::generic_category()), path_);
    report_open_error();
    return false;
  }
  last_error_.reset();
  return true;
}

std::optional<Error> FileSink::last_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return last_error_;
}

void FileSink::close_file() noexcept {
  if (file_ != nullptr) {
    (void)std::fflush(file_);
    (void)std::fclose(file_);
    file_ = nullptr;
  }
}

void FileSink::write(const LogRecord& record, std::string_view line) {
  (void)record;
  write_raw(line);
}

void FileSink::write_raw(std::string_view line) {
  std::FILE* output = file_;
  if (output == nullptr) {
    if (!fallback_to_stderr_) {
      return;
    }
    output = stderr;
  }

  const std::size_t written = std::fwrite(line.data(), 1, line.size(), output);
  (void)written;
  (void)std::fputc('\n', output);
  if (flush_each_line_) {
    (void)std::fflush(output);
  }
}

void FileSink::flush_impl() {
  if (file_ != nullptr) {
    (void)std::fflush(file_);
  } else if (fallback_to_stderr_) {
    (void)std::fflush(stderr);
  }
}

void FileSink::report_open_error() noexcept {
  if (failure_reported_) {
    return;
  }
  failure_reported_ = true;
  std::fprintf(stderr, "[CppKit][log] cannot open '%s': %s; %s\n", path_.c_str(),
               std::strerror(errno),
               fallback_to_stderr_ ? "falling back to stderr" : "records will be dropped");
  (void)std::fflush(stderr);
}

}  // namespace cppkit::log
