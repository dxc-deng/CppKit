#include <cppkit/log/RotatingFileSink.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace cppkit::log {

RotatingFileSink::RotatingFileSink(std::string path, std::size_t max_size, int max_files,
                                   bool create_directories, bool fallback_to_stderr,
                                   bool flush_each_line)
    : FileSink(std::move(path), false, create_directories, fallback_to_stderr, flush_each_line),
      max_size_(max_size),
      max_files_(max_files) {
  std::error_code error;
  const std::uintmax_t size = std::filesystem::file_size(path_, error);
  if (!error) {
    file_size_ = static_cast<std::size_t>(size);
  }
}

std::size_t RotatingFileSink::file_size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return file_size_;
}

void RotatingFileSink::write(const LogRecord& record, std::string_view line) {
  (void)record;
  const std::size_t incoming = line.size() + 1;
  if (file_ != nullptr && !rotation_failed_ && max_size_ > 0 && file_size_ > 0 &&
      file_size_ + incoming > max_size_) {
    rotate();
  }

  write_raw(line);
  file_size_ += incoming;
}

void RotatingFileSink::rotate() {
  close_file();

  if (max_files_ > 1) {
    std::error_code error;
    (void)std::filesystem::remove(rotated_path(max_files_ - 1), error);
    for (int index = max_files_ - 2; index >= 1; --index) {
      error.clear();
      (void)std::filesystem::rename(rotated_path(index), rotated_path(index + 1), error);
    }

    error.clear();
    (void)std::filesystem::rename(path_, rotated_path(1), error);
    if (error) {
      rotation_failed_ = true;
      last_error_ = Error(error, rotated_path(1));
      std::fprintf(stderr,
                   "[CppKit][log] failed to rotate '%s': %s; continuing with the active file\n",
                   path_.c_str(), error.message().c_str());
      (void)std::fflush(stderr);
      (void)open_file(false);
      std::error_code size_error;
      const std::uintmax_t size = std::filesystem::file_size(path_, size_error);
      file_size_ = size_error ? 0 : static_cast<std::size_t>(size);
      return;
    }
  }

  (void)open_file(true);
  file_size_ = 0;
}

std::string RotatingFileSink::rotated_path(int index) const {
  const std::filesystem::path path(path_);
  const std::filesystem::path parent = path.parent_path();
  const std::string stem = path.stem().string();
  const std::string extension = path.extension().string();
  return (parent / (stem + "." + std::to_string(index) + extension)).string();
}

}  // namespace cppkit::log
