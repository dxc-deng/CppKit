#pragma once

#include <cppkit/log/ColorMode.h>
#include <cppkit/log/Sink.h>

#include <cstdio>

namespace cppkit::log {

class ConsoleSink : public TextSink {
 public:
  explicit ConsoleSink(std::FILE* stream = stderr, ColorMode color = ColorMode::k_auto,
                       bool flush_each_line = true);
  ~ConsoleSink() override;

  ConsoleSink(const ConsoleSink&) = delete;
  ConsoleSink& operator=(const ConsoleSink&) = delete;

  std::FILE* stream() const noexcept { return stream_; }

 protected:
  void write(const LogRecord& record, std::string_view line) override;
  void flush_impl() override;
  bool color_enabled() const noexcept override;

 private:
  std::FILE* stream_;
  ColorMode color_;
  bool flush_each_line_;
};

}  // namespace cppkit::log
