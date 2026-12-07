#include "LogTestHelpers.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

using namespace cppkit::log;
using namespace cppkit::test::logtest;

TEST(Log, AsyncSinkDrainsQueueOnFlush) {
  std::mutex mutex;
  std::vector<std::string> lines;
  auto target = std::make_shared<CallbackSink>(
      [&](const LogRecord&, std::string_view line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.emplace_back(line);
      });

  AsyncSink sink(target, 64, OverflowPolicy::k_block);
  sink.set_pattern("%v");

  constexpr int kMessages = 500;
  for (int i = 0; i < kMessages; ++i) {
    sink.log(make_record(LogLevel::k_info, "async-" + std::to_string(i)));
  }
  sink.flush();

  std::lock_guard<std::mutex> lock(mutex);
  EXPECT_EQ(lines.size(), std::size_t(kMessages));
  EXPECT_EQ(sink.dropped_count(), std::uint64_t(0));
}

TEST(Log, AsyncSinkDiscardsNewestWhenFull) {
  std::mutex gate_mutex;
  std::condition_variable gate;
  bool entered = false;
  bool release = false;
  std::atomic<int> received{0};

  auto target = std::make_shared<CallbackSink>([&](const LogRecord&, std::string_view) {
    std::unique_lock<std::mutex> lock(gate_mutex);
    entered = true;
    gate.notify_all();
    gate.wait(lock, [&] { return release; });
    received.fetch_add(1, std::memory_order_relaxed);
  });

  AsyncSink sink(target, 2, OverflowPolicy::k_discard_newest);
  sink.log(make_record(LogLevel::k_info, "first"));
  {
    std::unique_lock<std::mutex> lock(gate_mutex);
    const bool ready = gate.wait_for(lock, std::chrono::seconds(5), [&] { return entered; });
    EXPECT_TRUE(ready);
  }

  sink.log(make_record(LogLevel::k_info, "second"));
  sink.log(make_record(LogLevel::k_info, "third"));
  sink.log(make_record(LogLevel::k_info, "fourth"));

  {
    std::lock_guard<std::mutex> lock(gate_mutex);
    release = true;
  }
  gate.notify_all();
  sink.flush();

  EXPECT_EQ(received.load(), 3);
  EXPECT_EQ(sink.dropped_count(), std::uint64_t(1));
}
