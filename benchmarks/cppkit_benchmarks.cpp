#include <cppkit/ThreadPool.h>
#include <cppkit/container/DynamicBitset.h>
#include <cppkit/container/LruCache.h>
#include <cppkit/container/RingBuffer.h>
#include <cppkit/container/SegmentedVector.h>
#include <cppkit/container/SlotMap.h>
#include <cppkit/container/SmallFlatMap.h>
#include <cppkit/container/SmallVector.h>
#include <cppkit/container/SpscQueue.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>
#include <cppkit/http/HttpParser.h>
#include <cppkit/http/WebSocketFrame.h>
#include <cppkit/log/CallbackSink.h>
#include <cppkit/log/Logger.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/TcpClient.h>
#include <cppkit/net/TcpConnection.h>
#include <cppkit/net/TcpServer.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

// Prevents the compiler from discarding results whose only purpose is to keep
// the measured work observable.
void keep(const void* value) noexcept {
#if defined(_MSC_VER)
  volatile const void* sink = value;
  (void)sink;
#else
  asm volatile("" : : "g"(value) : "memory");
#endif
}

class Suite {
 public:
  explicit Suite(std::string filter) : filter_(std::move(filter)) {}

  bool selected(std::string_view name) const {
    return filter_.empty() || name.find(filter_) != std::string_view::npos;
  }

  void throughput(std::string_view name, std::uint64_t iterations,
                  std::uint64_t units_per_iteration,
                  const std::function<void()>& body) {
    if (!selected(name)) {
      return;
    }

    const std::uint64_t warmup = std::max<std::uint64_t>(1, iterations / 10);
    for (std::uint64_t i = 0; i < warmup; ++i) {
      body();
    }

    double seconds = std::numeric_limits<double>::max();
    for (int repetition = 0; repetition < 3; ++repetition) {
      const auto start = Clock::now();
      for (std::uint64_t i = 0; i < iterations; ++i) {
        body();
      }
      const auto elapsed = Clock::now() - start;
      seconds = std::min(seconds, std::chrono::duration<double>(elapsed).count());
    }
    const double operations =
        static_cast<double>(iterations) * static_cast<double>(units_per_iteration);

    std::printf("%-40s %12llu ops  %10.2f ms  %10.2f ns/op  %10.2f Mops/s\n",
                std::string(name).c_str(),
                static_cast<unsigned long long>(iterations * units_per_iteration),
                seconds * 1000.0, seconds * 1e9 / operations,
                operations / seconds / 1e6);
    std::fflush(stdout);
  }

  void latency(std::string_view name, std::size_t samples,
               const std::function<void()>& body) {
    if (!selected(name)) {
      return;
    }

    const std::size_t warmup = std::max<std::size_t>(1, samples / 10);
    for (std::size_t i = 0; i < warmup; ++i) {
      body();
    }

    std::vector<double> values;
    values.reserve(samples);
    for (std::size_t i = 0; i < samples; ++i) {
      const auto start = Clock::now();
      body();
      const auto elapsed = Clock::now() - start;
      values.push_back(std::chrono::duration<double, std::nano>(elapsed).count());
    }
    std::sort(values.begin(), values.end());

    const auto percentile = [&values](double p) {
      const double index = p * static_cast<double>(values.size() - 1);
      const auto lower = static_cast<std::size_t>(index);
      const auto upper = std::min(lower + 1, values.size() - 1);
      const double fraction = index - static_cast<double>(lower);
      return values[lower] * (1.0 - fraction) + values[upper] * fraction;
    };

    std::printf("%-40s %12llu samples  p50=%9.2f ns  p95=%9.2f ns  p99=%9.2f ns\n",
                std::string(name).c_str(),
                static_cast<unsigned long long>(samples), percentile(0.50),
                percentile(0.95), percentile(0.99));
    std::fflush(stdout);
  }

 private:
  std::string filter_;
};

class NullSink final : public cppkit::log::Sink {
 public:
  void log(const cppkit::log::LogRecord&) override {}
  void flush() override {}
};

void bench_thread_pool(Suite& suite) {
  constexpr std::uint64_t kBatches = 12;
  constexpr std::uint64_t kTasksPerBatch = 20000;

  for (const std::size_t threads : {std::size_t{1}, std::size_t{4}, std::size_t{8}}) {
    const std::string suffix = "/" + std::to_string(threads);
    cppkit::ThreadPool pool(threads, 0, "bench");
    std::atomic<std::uint64_t> counter{0};

    suite.throughput("thread_pool.post_empty" + suffix, kBatches, kTasksPerBatch,
                     [&] {
                       for (std::uint64_t i = 0; i < kTasksPerBatch; ++i) {
                         pool.post([&counter] {
                           counter.fetch_add(1, std::memory_order_relaxed);
                         });
                       }
                       pool.wait_idle();
                     });
    keep(&counter);
    pool.shutdown();
  }

  for (const std::size_t threads : {std::size_t{1}, std::size_t{4}, std::size_t{8}}) {
    cppkit::ThreadPool pool(threads, 0, "bench-cpu");
    std::atomic<std::uint64_t> state{0x9E3779B97F4A7C15ULL};
    constexpr std::uint64_t kCpuTasks = 2000;
    const std::string name = "thread_pool.cpu_task/" + std::to_string(threads);

    suite.throughput(name, 20, kCpuTasks, [&] {
      for (std::uint64_t i = 0; i < kCpuTasks; ++i) {
        pool.post([&state] {
          std::uint64_t value = state.load(std::memory_order_relaxed);
          for (int round = 0; round < 512; ++round) {
            value ^= value >> 30;
            value *= 0xBF58476D1CE4E5B9ULL;
            value ^= value >> 27;
            value *= 0x94D049BB133111EBULL;
          }
          state.store(value, std::memory_order_relaxed);
        });
      }
      pool.wait_idle();
    });
    keep(&state);
    pool.shutdown();
  }

  {
    cppkit::ThreadPool pool(4, 0, "bench-mixed");
    std::atomic<std::uint64_t> state{0x243F6A8885A308D3ULL};
    constexpr std::uint64_t kMixedTasks = 4000;

    suite.throughput("thread_pool.mixed/4", 20, kMixedTasks, [&] {
      for (std::uint64_t i = 0; i < kMixedTasks; ++i) {
        // Every 16th task is long, so workers must steal to stay balanced.
        const int rounds = (i % 16 == 0) ? 4096 : 64;
        pool.post([&state, rounds] {
          std::uint64_t value = state.load(std::memory_order_relaxed);
          for (int round = 0; round < rounds; ++round) {
            value ^= value >> 30;
            value *= 0xBF58476D1CE4E5B9ULL;
            value ^= value >> 27;
            value *= 0x94D049BB133111EBULL;
          }
          state.store(value, std::memory_order_relaxed);
        });
      }
      pool.wait_idle();
    });
    keep(&state);
    pool.shutdown();
  }

  {
    cppkit::ThreadPool pool(4, 0, "bench-latency");
    suite.latency("thread_pool.submit_latency/4", 2000, [&] {
      auto future = pool.submit([] { return 1; });
      if (!future) {
        std::abort();
      }
      const int value = future->get();
      keep(&value);
    });
    pool.shutdown();
  }
}

void bench_log(Suite& suite) {
  constexpr std::uint64_t kBatches = 20;
  constexpr std::uint64_t kRecords = 20000;

  auto null_sink = std::make_shared<NullSink>();
  cppkit::log::Logger null_logger("bench-null", {null_sink}, cppkit::log::LogLevel::k_info,
                                  "%v");

  suite.throughput("log.null_sink/1", kBatches, kRecords, [&] {
    for (std::uint64_t i = 0; i < kRecords; ++i) {
      null_logger.info("request id={} status={} bytes={}", i, 200, 1234);
    }
  });

  auto callback_sink =
      std::make_shared<cppkit::log::CallbackSink>([](const auto&, std::string_view) {});
  cppkit::log::Logger formatted_logger("bench-format", {callback_sink},
                                       cppkit::log::LogLevel::k_info, "%v");

  suite.throughput("log.formatted_sink/1", kBatches, kRecords, [&] {
    for (std::uint64_t i = 0; i < kRecords; ++i) {
      formatted_logger.info("request id={} status={} bytes={}", i, 200, 1234);
    }
  });
}

void bench_http_parser(Suite& suite) {
  const std::string body = R"({"name":"cppkit","n":42})";
  const std::string request =
      "POST /api/items?x=1 HTTP/1.1\r\n"
      "Host: example.com\r\n"
      "Content-Type: application/json\r\n"
      "Content-Length: " +
      std::to_string(body.size()) +
      "\r\n"
      "Connection: keep-alive\r\n"
      "\r\n" +
      body;

  cppkit::http::HttpParser parser(cppkit::http::HttpParser::Mode::k_request);
  constexpr std::uint64_t kMessages = 20000;

  suite.throughput("http.parser.post/1", 20, kMessages, [&] {
    for (std::uint64_t i = 0; i < kMessages; ++i) {
      const auto state = parser.feed(request);
      if (state != cppkit::http::ParseState::k_complete) {
        std::abort();
      }
      auto parsed = parser.take_request();
      keep(&parsed);
      parser.reset();
    }
  });
}

void bench_websocket(Suite& suite) {
  const std::string payload(64, 'x');
  const std::string frame = cppkit::http::websocket_encode_frame(
      cppkit::http::WebSocketOpcode::k_text, payload, true, true);
  constexpr std::uint64_t kFrames = 50000;

  suite.throughput("websocket.encode_64/1", 20, kFrames, [&] {
    for (std::uint64_t i = 0; i < kFrames; ++i) {
      const std::string encoded = cppkit::http::websocket_encode_frame(
          cppkit::http::WebSocketOpcode::k_text, payload, true, true);
      keep(encoded.data());
    }
  });

  cppkit::http::WebSocketFrameParser parser(true);
  suite.throughput("websocket.decode_64/1", 20, kFrames, [&] {
    for (std::uint64_t i = 0; i < kFrames; ++i) {
      if (parser.feed(frame) != cppkit::http::WebSocketFrameParser::Result::k_ok ||
          !parser.has_message()) {
        std::abort();
      }
      auto message = parser.take_message();
      keep(message.data.data());
      parser.reset();
    }
  });
}

void bench_network(Suite& suite) {
  using namespace cppkit::net;

  if (!suite.selected("net.tcp_echo_64/1") &&
      !suite.selected("net.tcp_echo_batch_64/1")) {
    return;
  }

  EventLoopThread server_thread({}, "bench-echo-server");
  auto server_loop_result = server_thread.start_loop();
  if (!server_loop_result) {
    throw std::runtime_error(server_loop_result.error().message());
  }
  EventLoop* server_loop = *server_loop_result;
  TcpServer server(server_loop, InetAddress("127.0.0.1", 0), "BenchEchoServer");
  server.set_message_callback(
      [](const TcpConnectionPtr& connection, Buffer* buffer, ReceiveTime) {
        connection->send(buffer);
      });
  if (!server.start()) {
    throw std::runtime_error("failed to start echo benchmark server");
  }

  EventLoopThread client_thread({}, "bench-echo-client");
  auto client_loop_result = client_thread.start_loop();
  if (!client_loop_result) {
    throw std::runtime_error(client_loop_result.error().message());
  }
  EventLoop* client_loop = *client_loop_result;
  TcpClient client(client_loop, server.listen_address(), "BenchEchoClient");
  std::promise<void> connected;
  auto connected_future = connected.get_future();
  client.set_connection_callback([&](const TcpConnectionPtr& connection) {
    if (connection->connected()) {
      try {
        connected.set_value();
      } catch (...) {
      }
    }
  });

  const std::string payload(64, 'x');
  std::mutex mutex;
  std::condition_variable received_cv;
  std::uint64_t received_bytes = 0;

  client.set_message_callback(
      [&](const TcpConnectionPtr&, Buffer* buffer, ReceiveTime) {
        {
          std::lock_guard<std::mutex> lock(mutex);
          received_bytes += buffer->readable_bytes();
          buffer->retrieve_all();
        }
        received_cv.notify_all();
      });

  client.connect();
  if (connected_future.wait_for(5s) != std::future_status::ready) {
    throw std::runtime_error("timeout connecting echo benchmark client");
  }
  connected_future.get();

  auto connection = client.connection();
  if (!connection) {
    throw std::runtime_error("echo benchmark client has no connection");
  }

  suite.latency("net.tcp_echo_64/1", 2000, [&] {
    std::uint64_t target = 0;
    {
      std::lock_guard<std::mutex> lock(mutex);
      target = received_bytes + payload.size();
    }
    connection->send(payload);

    std::unique_lock<std::mutex> lock(mutex);
    if (!received_cv.wait_for(lock, 5s, [&] { return received_bytes >= target; })) {
      throw std::runtime_error("timeout waiting for TCP echo");
    }
  });

  constexpr std::uint64_t kBatch = 64;
  suite.throughput("net.tcp_echo_batch_64/1", 200, kBatch, [&] {
    std::uint64_t target = 0;
    {
      std::lock_guard<std::mutex> lock(mutex);
      target = received_bytes + kBatch * payload.size();
    }
    for (std::uint64_t i = 0; i < kBatch; ++i) {
      connection->send(payload);
    }

    std::unique_lock<std::mutex> lock(mutex);
    if (!received_cv.wait_for(lock, 5s, [&] { return received_bytes >= target; })) {
      throw std::runtime_error("timeout waiting for TCP echo batch");
    }
  });

  client.disconnect();
  server.stop();
  // Let the client/server destruct before their EventLoopThread objects stop.
}

cppkit::coro::Task<int> one_task() { co_return 1; }

void bench_coro(Suite& suite) {
  cppkit::coro::ThreadPoolRuntime runtime(4);
  constexpr std::uint64_t kTasks = 5000;

  suite.throughput("coro.spawn_join/4", 20, kTasks, [&] {
    std::vector<cppkit::coro::TaskHandle<int>> handles;
    handles.reserve(kTasks);
    for (std::uint64_t i = 0; i < kTasks; ++i) {
      handles.push_back(cppkit::coro::spawn(runtime, one_task()));
    }
    int sum = 0;
    for (auto& handle : handles) {
      sum += handle.join();
    }
    keep(&sum);
  });
}

}  // namespace

void bench_containers(Suite& suite) {
  using namespace cppkit::container;

  suite.throughput("container.small_vector_push8", 200000, 8, [] {
    SmallVector<int, 8> values;
    int sum = 0;
    for (int i = 0; i < 8; ++i) {
      values.push_back(i);
      sum += values.back();
    }
    keep(&sum);
  });

  suite.throughput("container.vector_push8", 200000, 8, [] {
    std::vector<int> values;
    values.reserve(8);
    int sum = 0;
    for (int i = 0; i < 8; ++i) {
      values.push_back(i);
      sum += values.back();
    }
    keep(&sum);
  });

  RingBuffer<int> ring(16);
  suite.throughput("container.ring_buffer_push_pop16", 200000, 16, [&ring] {
    for (int i = 0; i < 16; ++i) {
      (void)ring.try_push(i);
    }
    for (int i = 0; i < 16; ++i) {
      (void)ring.try_pop();
    }
  });

  SmallFlatMap<int, int, 16> flat;
  for (int i = 0; i < 16; ++i) {
    flat.try_emplace(i, i * 2);
  }
  suite.throughput("container.small_flat_map_lookup16", 300000, 16, [&flat] {
    int sum = 0;
    for (int i = 0; i < 16; ++i) {
      sum += flat.find(i)->second;
    }
    keep(&sum);
  });

  SlotMap<int> slots;
  suite.throughput("container.slot_map_insert_erase16", 100000, 16, [&slots] {
    std::vector<SlotKey> keys;
    keys.reserve(16);
    for (int i = 0; i < 16; ++i) {
      keys.push_back(slots.insert(i));
    }
    for (SlotKey key : keys) {
      (void)slots.erase(key);
    }
  });

  LruCache<int, int> lru(64);
  suite.throughput("container.lru_put_get16", 100000, 16, [&lru] {
    for (int i = 0; i < 16; ++i) {
      lru.put(i, i);
    }
    int sum = 0;
    for (int i = 0; i < 16; ++i) {
      sum += *lru.get(i);
    }
    keep(&sum);
  });

  SegmentedVector<int, 256> segmented;
  suite.throughput("container.segmented_vector_push16", 200000, 16, [&segmented] {
    for (int i = 0; i < 16; ++i) {
      segmented.push_back(i);
    }
    segmented.clear();
  });

  SpscQueue<int> spsc(1024);
  suite.throughput("container.spsc_push_pop16", 300000, 16, [&spsc] {
    for (int i = 0; i < 16; ++i) {
      (void)spsc.try_push(i);
    }
    int value = 0;
    for (int i = 0; i < 16; ++i) {
      (void)spsc.try_pop(value);
    }
    keep(&value);
  });

  DynamicBitset bits(128);
  suite.throughput("container.dynamic_bitset_set128", 200000, 128, [&bits] {
    for (std::size_t i = 0; i < 128; ++i) {
      bits.set(i, (i & 1U) == 0);
    }
    keep(bits.words().data());
  });
}

int main(int argc, char** argv) {
  std::string filter;
  for (int i = 1; i < argc; ++i) {
    const std::string_view argument(argv[i]);
    if (argument.starts_with("--filter=")) {
      filter = std::string(argument.substr(9));
    }
  }

  Suite suite(filter);
  std::printf("CppKit benchmarks (C++23)\n");
  std::printf("%-40s %12s      %10s  %10s  %10s\n", "benchmark", "units", "time",
              "ns/op", "throughput");
  bench_thread_pool(suite);
  bench_log(suite);
  bench_http_parser(suite);
  bench_websocket(suite);
  bench_network(suite);
  bench_coro(suite);
  bench_containers(suite);
  return 0;
}
