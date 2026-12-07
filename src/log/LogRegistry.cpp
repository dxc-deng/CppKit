#include <cppkit/log/Logger.h>

#include <cppkit/log/ConsoleSink.h>

#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cppkit::log {
namespace {

struct LoggerRegistry {
  std::mutex mutex;
  std::unordered_map<std::string, std::shared_ptr<Logger>> loggers;
  std::shared_ptr<Logger> default_logger;
};

LoggerRegistry& registry() {
  static LoggerRegistry instance;
  return instance;
}

}  // namespace

std::shared_ptr<Logger> create_logger(std::string name, std::vector<std::shared_ptr<Sink>> sinks,
                                      LogLevel level, std::string pattern) {
  if (name.empty()) {
    throw std::invalid_argument("create_logger requires a non-empty name");
  }

  std::lock_guard<std::mutex> lock(registry().mutex);
  if (registry().loggers.find(name) != registry().loggers.end()) {
    throw std::invalid_argument("logger already exists: " + name);
  }

  auto logger =
      std::make_shared<Logger>(std::move(name), std::move(sinks), level, std::move(pattern));
  registry().loggers.emplace(logger->name(), logger);
  return logger;
}

std::shared_ptr<Logger> get_logger(std::string_view name) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  const auto iterator = registry().loggers.find(std::string(name));
  return iterator == registry().loggers.end() ? nullptr : iterator->second;
}

std::shared_ptr<Logger> default_logger() {
  std::lock_guard<std::mutex> lock(registry().mutex);
  if (registry().default_logger) {
    return registry().default_logger;
  }

  const auto existing = registry().loggers.find("default");
  if (existing != registry().loggers.end()) {
    registry().default_logger = existing->second;
    return existing->second;
  }

  std::vector<std::shared_ptr<Sink>> sinks;
  sinks.push_back(std::make_shared<ConsoleSink>());
  auto logger = std::make_shared<Logger>("default", std::move(sinks), LogLevel::k_info,
                                         std::string(Formatter::k_default_pattern));
  registry().loggers.emplace("default", logger);
  registry().default_logger = logger;
  return logger;
}

void set_default_logger(std::shared_ptr<Logger> logger) {
  if (!logger) {
    throw std::invalid_argument("set_default_logger requires a non-null logger");
  }

  std::lock_guard<std::mutex> lock(registry().mutex);
  if (!logger->name().empty()) {
    registry().loggers[logger->name()] = logger;
  }
  registry().default_logger = std::move(logger);
}

void drop_logger(std::string_view name) {
  LoggerRegistry& state = registry();
  std::lock_guard<std::mutex> lock(state.mutex);
  const auto iterator = state.loggers.find(std::string(name));
  if (iterator == state.loggers.end()) {
    return;
  }
  if (state.default_logger == iterator->second) {
    state.default_logger.reset();
  }
  state.loggers.erase(iterator);
}

void drop_all_loggers() {
  LoggerRegistry& state = registry();
  std::lock_guard<std::mutex> lock(state.mutex);
  state.loggers.clear();
  state.default_logger.reset();
}

std::vector<std::string> logger_names() {
  LoggerRegistry& state = registry();
  std::lock_guard<std::mutex> lock(state.mutex);
  std::vector<std::string> names;
  names.reserve(state.loggers.size());
  for (const auto& entry : state.loggers) {
    names.push_back(entry.first);
  }
  return names;
}

void shutdown() {
  flush_all();
  drop_all_loggers();
}

void set_level(LogLevel level_value) noexcept {
  try {
    default_logger()->set_level(level_value);
  } catch (...) {
  }
}

LogLevel level() noexcept {
  try {
    return default_logger()->level();
  } catch (...) {
    return LogLevel::k_info;
  }
}

bool should_log(LogLevel record_level) noexcept {
  try {
    return default_logger()->should_log(record_level);
  } catch (...) {
    return false;
  }
}

void set_pattern(std::string pattern) { default_logger()->set_pattern(std::move(pattern)); }

void add_sink(std::shared_ptr<Sink> sink) { default_logger()->add_sink(std::move(sink)); }

void flush() { default_logger()->flush(); }

void flush_all() {
  std::vector<std::shared_ptr<Logger>> loggers;
  {
    LoggerRegistry& state = registry();
    std::lock_guard<std::mutex> lock(state.mutex);
    loggers.reserve(state.loggers.size() + 1);
    for (const auto& entry : state.loggers) {
      loggers.push_back(entry.second);
    }
    if (state.default_logger) {
      bool already_listed = false;
      for (const auto& logger : loggers) {
        if (logger == state.default_logger) {
          already_listed = true;
          break;
        }
      }
      if (!already_listed) {
        loggers.push_back(state.default_logger);
      }
    }
  }

  for (const auto& logger : loggers) {
    if (logger) {
      logger->flush();
    }
  }
}

}  // namespace cppkit::log
