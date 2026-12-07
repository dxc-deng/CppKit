#include <cppkit/log/LogConfig.h>

#include <cppkit/log/AsyncSink.h>
#include <cppkit/log/ConsoleSink.h>
#include <cppkit/log/FileSink.h>
#include <cppkit/log/Logger.h>
#include <cppkit/log/RotatingFileSink.h>

#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

namespace cppkit::log {

void init(const LogConfig& config) {
  std::vector<std::shared_ptr<Sink>> sinks;
  if (config.console) {
    sinks.push_back(std::make_shared<ConsoleSink>(stderr, config.console_color));
  }

  if (!config.file.empty()) {
    if (config.max_file_size > 0) {
      sinks.push_back(std::make_shared<RotatingFileSink>(
          config.file, config.max_file_size, config.max_files, true, true,
          config.flush_each_line));
    } else {
      sinks.push_back(std::make_shared<FileSink>(config.file, false, true, true,
                                                 config.flush_each_line));
    }
  }

  if (config.async) {
    std::vector<std::shared_ptr<Sink>> async_sinks;
    async_sinks.reserve(sinks.size());
    for (const auto& sink : sinks) {
      async_sinks.push_back(
          std::make_shared<AsyncSink>(sink, config.async_queue_size, config.async_overflow));
    }
    sinks = std::move(async_sinks);
  }

  auto logger = std::make_shared<Logger>("default", std::move(sinks), config.level, config.pattern);
  set_default_logger(std::move(logger));
}

}  // namespace cppkit::log
