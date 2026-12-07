#pragma once

#include <cppkit/log/FileSink.h>

#include <cstddef>
#include <string>

namespace cppkit::log {

// A file sink that rotates when the active file would exceed max_size.
// Rotated files are named <stem>.1<extension>, <stem>.2<extension>, ...; the
// active file is <stem><extension>.
//
// max_size == 0 disables rotation. max_files is the total number of files kept,
// including the active one; values <= 1 keep no backups (the active file is
// truncated when it reaches the limit). If rotation fails, records continue to
// be appended to the active file instead of being lost.
class RotatingFileSink : public FileSink {
 public:
  explicit RotatingFileSink(std::string path, std::size_t max_size, int max_files = 5,
                            bool create_directories = true, bool fallback_to_stderr = true,
                            bool flush_each_line = false);
  ~RotatingFileSink() override = default;

  RotatingFileSink(const RotatingFileSink&) = delete;
  RotatingFileSink& operator=(const RotatingFileSink&) = delete;

  std::size_t file_size() const;
  std::size_t max_size() const noexcept { return max_size_; }
  int max_files() const noexcept { return max_files_; }

 protected:
  void write(const LogRecord& record, std::string_view line) override;

 private:
  void rotate();
  std::string rotated_path(int index) const;

  std::size_t max_size_;
  int max_files_;
  std::size_t file_size_ = 0;
  bool rotation_failed_ = false;
};

}  // namespace cppkit::log
