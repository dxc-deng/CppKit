#pragma once

#include <cppkit/Error.h>
#include <cppkit/log/Sink.h>

#include <cstdio>
#include <optional>
#include <string>

namespace cppkit::log {

// Appends formatted records to a file. Parent directories are created when
// requested. If the file cannot be opened, a single warning is written to
// stderr and, unless disabled, subsequent records fall back to stderr so that
// logging keeps working instead of throwing or silently disappearing.
class FileSink : public TextSink {
 public:
  explicit FileSink(std::string path, bool truncate = false, bool create_directories = true,
                    bool fallback_to_stderr = true, bool flush_each_line = false);
  ~FileSink() override;

  FileSink(const FileSink&) = delete;
  FileSink& operator=(const FileSink&) = delete;

  bool is_open() const;
  const std::string& path() const noexcept { return path_; }
  std::optional<Error> last_error() const;

  // Retries opening the file after a failure. Returns true on success.
  bool reopen();

 protected:
  void write(const LogRecord& record, std::string_view line) override;
  void flush_impl() override;

  // The helpers below must be called while holding mutex_.
  bool open_file(bool truncate);
  void close_file() noexcept;
  void write_raw(std::string_view line);
  void report_open_error() noexcept;

  std::FILE* file_ = nullptr;
  std::string path_;

 private:
  bool create_directories_ = true;
  bool fallback_to_stderr_ = true;
  bool flush_each_line_ = false;
  bool failure_reported_ = false;

 protected:
  mutable std::optional<Error> last_error_;
};

}  // namespace cppkit::log
