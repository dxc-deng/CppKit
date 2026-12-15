# CppKit

English | [简体中文](README.zh-CN.md)

CppKit is a small C++23 toolkit for Linux and Windows, built as a single
library with seven grouped components:

| Component | Public header | Namespace | Description |
| --- | --- | --- | --- |
| ThreadPool | `include/cppkit/ThreadPool.h` | `cppkit` | Thread pool with bounded/unbounded queues, priorities, delayed tasks, cancellation, metrics, and dynamic scaling. |
| container | `include/cppkit/container` | `cppkit::container` | SmallVector, RingBuffer, IntrusiveList, SlotMap, SmallFlatMap, SPSC/MPMC queues, LRU, SegmentedVector, DynamicBitset. |
| config | `include/cppkit/config` | `cppkit::config` | Zero-dependency INI parser with typed getters, ranges, durations, sizes, merge, and structured errors. |
| log | `include/cppkit/log` | `cppkit::log` | Structured, thread-safe logging with format strings, composable sinks, rotation, and optional async output. |
| coro | `include/cppkit/coro` | `cppkit::coro` | Lazy `Task<T>`, sync/async generators, channels and `select`, `Strand`, thread-pool runtime, semaphores, scopes, and async mutexes. |
| net | `include/cppkit/net` | `cppkit::net` | epoll/select reactor, TCP/UDP/Unix sockets, IPv4/IPv6, timers, metrics, and coroutine adapters. |
| http | `include/cppkit/http` | `cppkit::http` | HTTP/1.1 parser, serializer, synchronous client, server, and WebSocket server/client. |

All components are compiled into the single CMake target `CppKit::cppkit`.
Their internal layering is:

```text
config   container   ThreadPool   log

coro    (uses ThreadPool + log)
    |
net     (uses coro + log)
    |
http    (uses net + log + container)
```

Public headers stay grouped by component:

```cpp
#include <cppkit/ThreadPool.h>
#include <cppkit/container/SmallVector.h>
#include <cppkit/config/Config.h>
#include <cppkit/log/Logging.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/TcpServer.h>
```

Container semantics and benchmarks are documented in
[docs/containers.md](docs/containers.md); configuration syntax and typed access
are documented in [docs/config.md](docs/config.md); network application
features and optional TLS are documented in
[docs/net-application.md](docs/net-application.md).

## Requirements

- Linux, or Windows 10+ with Winsock
- CMake 3.21+
- A C++23 compiler and standard library with `<format>` and
  `std::move_only_function` support: GCC 13+ (libstdc++ 13+), Clang with
  libstdc++ 13+, or Visual Studio 2022 17.4+

## Build

```bash
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Or manually:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
ctest --test-dir build --output-on-failure
```

On Windows, the Visual Studio generator is selected by default:

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Or use the `windows` preset:

```powershell
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

### Options

| Option | Default | Description |
| --- | --- | --- |
| `CPPKIT_BUILD_TESTS` | `ON` when top-level | Build the test suite. |
| `CPPKIT_BUILD_EXAMPLES` | `ON` when top-level | Build the examples. |
| `CPPKIT_SANITIZE` | empty | Comma-separated sanitizers, e.g. `address,undefined` or `thread`. MSVC supports `address` only. |
| `CPPKIT_COVERAGE` | `OFF` | GCC/Clang gcov coverage instrumentation for gcovr reports. |
| `CPPKIT_BUILD_FUZZERS` | `OFF` | Build libFuzzer HTTP/WebSocket parser targets (Clang only). |
| `CPPKIT_WITH_TLS` | `OFF` | Build the optional `CppKit::tls` component. |
| `CPPKIT_TLS_BACKEND` | `auto` | TLS backend: `auto` or `openssl`. |
| `CPPKIT_NET_POLLER` | `epoll` on Linux, `select` elsewhere | Network poller backend: `epoll` or `select`. |
| `BUILD_SHARED_LIBS` | `OFF` | Build shared libraries instead of static libraries. |

### Presets

`CMakePresets.json` provides `debug`, `release`, `asan`, `tsan`, `shared`,
`select`, `ci`, `coverage`, and `windows` configurations with matching build
and test presets. Coverage, fuzzing, stress, and CI details are in
[docs/testing.md](docs/testing.md).

```bash
cmake --preset asan
cmake --build --preset asan
ctest --preset asan
```

## Install and consume

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix /opt/cppkit
```

For a consumer:

```cmake
find_package(CppKit CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CppKit::cppkit)
```

## Thread pool quick start

```cpp
#include <cppkit/ThreadPool.h>

int main() {
  cppkit::ThreadPool::Options options;
  options.thread_count = 4;
  options.queue_capacity = 1024;
  options.overflow = cppkit::ThreadPool::OverflowPolicy::k_block;

  cppkit::ThreadPool pool(options);

  auto future = pool.submit([](int value) { return value * 2; }, 21);
  if (!future) {
    return 1;  // rejected or pool already shut down
  }
  int result = future->get();  // 42

  auto posted = pool.post([] { /* run on a worker thread */ });
  if (!posted) {
    // k_shutdown, k_rejected, or k_overflow
  }
  pool.wait_idle();
  pool.shutdown(true);  // drain queued tasks
}
```

`shutdown(false)` discards queued tasks. Submission failures are returned as
`Error`; exceptions thrown by the task itself stay in the returned future. See
[examples/thread_pool.cpp](examples/thread_pool.cpp).

The pool can grow or shrink at runtime and exposes metrics:

```cpp
pool.set_thread_count(8);

auto submitted = pool.submit_cancellable([] { return compute(); });
if (!submitted) {
  return;  // rejected or pool already shut down
}
auto future = std::move(submitted->first);
const std::uint64_t id = submitted->second;
if (!pool.cancel(id)) {
  // already running
}

const cppkit::ThreadPoolMetrics metrics = pool.metrics();
// thread_count, worker_count, pending/active/completed/rejected/cancelled
```

A cancelled task's future throws `ThreadPoolCancelled`. Tasks can also be
prioritized, delayed, or scheduled with a future:

```cpp
pool.post(high_priority_task, cppkit::ThreadPool::Priority::k_high);

auto timer_id = pool.schedule_after(100ms, [] { /* ... */ });
if (timer_id) {
  pool.cancel_timer(*timer_id);
}

auto delayed = pool.submit_after(250ms, [] { return 42; });
if (delayed) {
  int value = delayed->get();
}
```

`Options::queue_policy` can be `k_fifo` (default) or `k_lifo`.

## TCP server quick start

```cpp
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TcpServer.h>

int main() {
  cppkit::net::EventLoop loop;
  cppkit::net::TcpServer::Options options;
  options.thread_num = 4;
  options.reuse_port = true;
  options.backlog = 1024;

  cppkit::net::TcpServer server(
      &loop, cppkit::net::InetAddress("0.0.0.0", 9000), "Echo", options);

  server.set_message_callback(
      [](const cppkit::net::TcpConnectionPtr& connection, cppkit::net::Buffer* buffer,
         cppkit::net::ReceiveTime) {
        connection->send(buffer->view());
        buffer->retrieve_all();
      });

  if (!server.start()) {
    return 1;
  }
  loop.loop();

  // Closes live connections on their I/O loops and joins the thread pool.
  server.stop();
}
```

`stop()` is blocking and idempotent; destroying a running server performs the
same shutdown automatically. `CoroServer` exposes the same `stop()`.

### Timeouts and backpressure

`TcpServer::Options` also configures per-connection protection:

```cpp
cppkit::net::TcpServer::Options options;
options.idle_timeout = std::chrono::seconds(60);    // no read/write progress
options.read_timeout = std::chrono::seconds(30);    // partial input never consumed
options.write_timeout = std::chrono::seconds(30);   // output buffer never drained
options.max_output_buffer_size = 16 * 1024 * 1024;  // default 64 MiB, 0 = unlimited

server.set_high_water_mark_callback(
    [](const cppkit::net::TcpConnectionPtr&, std::size_t size) { /* ... */ },
    8 * 1024 * 1024);
server.set_low_water_mark_callback(
    [](const cppkit::net::TcpConnectionPtr&, std::size_t size) { /* ... */ },
    2 * 1024 * 1024);
```

A timeout of `0` disables it. Exceeding the output-buffer limit closes the
connection. `read_timeout` starts when the first byte of a partially received
request arrives and is canceled once the application consumes all input.

`InetAddress` accepts IPv4 and IPv6 literals, and `resolve()` uses
`getaddrinfo` with `AF_UNSPEC`, returning `Result<InetAddress>`. Name resolution
can run on a thread pool:

```cpp
cppkit::net::InetAddress v6("::1", 9000);

auto pending = cppkit::net::InetAddress::resolve_async(pool, "example.com", 80);
auto resolved = pending.get();
if (resolved) {
  cppkit::net::TcpClient client(&loop, *resolved, "Client");
  client.connect([](cppkit::Status status) {
    // status reports the async connect result
  });
}
```

`TcpServer::metrics()` reports accepted/closed/active connections, bytes
received/sent, and tasks currently queued in the event loops.

UDP and Unix domain sockets are available as low-level primitives:

```cpp
cppkit::net::UdpSocket udp;
udp.bind(cppkit::net::InetAddress("127.0.0.1", 9000));
auto sent = udp.send_to("ping", cppkit::net::InetAddress("127.0.0.1", 9001));

char buffer[64];
cppkit::net::InetAddress peer;
auto received = udp.receive_from(buffer, sizeof(buffer), &peer);
if (received && *received) {
  std::string_view datagram(buffer, **received);
}

cppkit::net::UnixSocket unix_socket;
unix_socket.bind(cppkit::net::UnixAddress("/tmp/cppkit.sock"));
unix_socket.listen();
```

## HTTP quick start

`HttpServer` and `HttpClient` implement HTTP/1.1: request/response parsing,
Content-Length and chunked bodies, keep-alive, HEAD, and exact-path routing.
HTTPS is available through the optional `CppKit::tls` component
(`CPPKIT_WITH_TLS=ON`) by supplying a `transport_factory` to `HttpClientOptions`
or a `connection_filter_factory` to `HttpServer::Options`; see
[docs/net-application.md](docs/net-application.md). Without it, use `http://`
URLs.

```cpp
#include <cppkit/http/HttpClient.h>
#include <cppkit/http/HttpServer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/InetAddress.h>

int main() {
  cppkit::net::EventLoop loop;
  cppkit::http::HttpServer server(
      &loop, cppkit::net::InetAddress("127.0.0.1", 8080), "Example");

  server.add_route("/hello",
                   [](const cppkit::http::HttpRequest&, cppkit::http::HttpResponse& response) {
                     response.body = "hello\n";
                     response.headers.set("Content-Type", "text/plain");
                   });

  server.add_route(cppkit::http::Method::k_post, "/echo",
                   [](const cppkit::http::HttpRequest& request,
                      cppkit::http::HttpResponse& response) {
                     response.body = request.body;
                   });

  server.add_stream_route(
      "/events",
      [](const cppkit::http::HttpRequest&,
         const cppkit::http::HttpResponseStream::Ptr& stream) {
        stream->set_header("Content-Type", "text/event-stream");
        stream->write("data: one\n\n");
        stream->write("data: two\n\n");
        stream->finish();
      });

  if (!server.start()) {
    return 1;
  }
  loop.loop();
  server.stop();
}

// Client side:
// cppkit::http::HttpClient client;  // reuses idle keep-alive connections
// const auto response = client.get("http://127.0.0.1:8080/hello");
```

See [examples/http/http_server.cpp](examples/http/http_server.cpp) and
[examples/http/http_client.cpp](examples/http/http_client.cpp).

### WebSocket

RFC 6455 WebSocket is implemented on top of HTTP upgrade:

```cpp
cppkit::http::WebSocketServer::Options options;
options.path = "/ws";
cppkit::http::WebSocketServer server(&loop, address, "WsServer", options);

server.set_message_handler(
    [](const cppkit::http::WebSocketConnection::Ptr& connection,
       const cppkit::http::WebSocketMessage& message) {
      connection->send_text(message.data);
    });

if (!server.start()) {
  return 1;
}

// Client:
cppkit::http::WebSocketClient client;
if (!client.connect("ws://127.0.0.1:8090/ws")) {
  return 1;
}
if (!client.send_text("hello")) {
  return 1;
}
auto message = client.receive();  // Result<optional<WebSocketMessage>>
if (message && *message) {
  use((*message)->data);
}
```

Supported: masking, fragmentation, ping/pong, close handshake, text/binary
frames, UTF-8 and close-code validation, subprotocol negotiation, path
validation, and message size limits. `wss://` is available through the optional
`CppKit::tls` component (`make_websocket_transport_factory` /
`make_server_filter_factory`). Not included: permessage-deflate.

See [examples/http/ws_echo_server.cpp](examples/http/ws_echo_server.cpp) and
[examples/http/ws_client.cpp](examples/http/ws_client.cpp).

### Reconnect

`TcpClient` can reconnect after an established connection is closed:

```cpp
cppkit::net::TcpClient client(&loop, address, "Client");
client.set_auto_reconnect(true, std::chrono::seconds(1), 5);
client.connect();
```

`max_attempts` counts reconnects since the last explicit `connect()`; `< 0`
means unlimited and `0` disables reconnecting. Calling `disconnect()`
explicitly always stops reconnect attempts.

The network layer uses a platform abstraction (`Platform.h`, `socket_t`, and
portable error helpers) and two pollers. The default is `epoll` on Linux and
`select` on Windows; the portable `select` backend can also be selected on Linux
with the `select` preset or `-DCPPKIT_NET_POLLER=select`, and runs the full test
suite. `select` is limited by `FD_SETSIZE` and scans all descriptors on every
wait, so it targets portability and small/medium concurrency rather than
high-performance networking.

## Logging quick start

There are no logging macros. All messages use `std::format` syntax, and
`logger->syserr()` / `logger->sysfatal()` append the current `errno`.

```cpp
#include <cppkit/log/Logging.h>

#include <memory>

int main() {
  auto console = std::make_shared<cppkit::log::ConsoleSink>();
  auto file = std::make_shared<cppkit::log::RotatingFileSink>(
      "logs/app.log", 10 * 1024 * 1024, 5);

  auto logger = cppkit::log::create_logger(
      "app", {console, file}, cppkit::log::LogLevel::k_info);
  cppkit::log::set_default_logger(logger);

  logger->info("server started on port {}", 9000);
  logger->warn("slow client id={}", 42);
  logger->syserr("cannot open config");

  cppkit::log::flush_all();
}
```

Enable asynchronous file output by wrapping a sink:

```cpp
auto file = std::make_shared<cppkit::log::AsyncSink>(
    std::make_shared<cppkit::log::RotatingFileSink>(
        "logs/app.log", 10 * 1024 * 1024, 5));
```

The default free functions (`cppkit::log::info(...)`, `warn(...)`, `syserr(...)`,
etc.) target the process-wide default logger. Loggers can be retrieved with
`get_logger("app")`, and each logger can have its own level, pattern, and sinks.

See [include/cppkit/log/Logging.h](include/cppkit/log/Logging.h)
for the full API and [examples/log/logging.cpp](examples/log/logging.cpp) for a
runnable example.

## Coroutine quick start

`Task<T>` is lazy and move-only. `spawn` returns a `TaskHandle<T>` that can be
cancelled and joined; `sync_wait` blocks a non-runtime thread until completion.

```cpp
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <chrono>
#include <iostream>

using namespace cppkit::coro;
using namespace std::chrono_literals;

Task<int> compute(Runtime& runtime) {
  co_await sleep_for(runtime, 10ms);
  co_return 42;
}

int main() {
  ThreadPoolRuntime runtime(2);

  auto handle = spawn(runtime, compute(runtime));
  // handle.cancel();  // requests cancellation
  std::cout << handle.join() << '\n';

  std::cout << sync_wait(runtime, compute(runtime)) << '\n';
}
```

Cancellation uses `std::stop_token`. Async primitives default to the current
Task token; `Channel`, `AsyncMutex`, `Semaphore`, `sleep_for`, and the net
coroutine awaits also accept an explicit token. A cancelled operation throws
`coro::TaskCancelled`. See [TODO.md](TODO.md) for the remaining coroutine
roadmap.

Non-blocking helpers are available as well:
`AsyncMutex::try_lock` with `AsyncLockGuard`,
`Semaphore::try_acquire` / `count` / `capacity`, and
`Channel::try_send` / `try_receive` / `size` / `capacity`.

`combinators` add `when_any()`, `race()`, variadic `when_all()` including typed
result aggregation, and `with_timeout()`. `Scope` supports cancellation, an
lvalue `Task` can be awaited directly, and a `TaskHandle` can be awaited without
blocking a runtime thread.

```cpp
auto value = co_await with_timeout(runtime, fetch(runtime), 500ms);
if (!value) {
  // deadline expired; fetch() was cancelled
}
```

`Generator<T>` provides a synchronous, lazy sequence with `co_yield`; exceptions
from the generator body are rethrown by the iterator:

```cpp
#include <cppkit/coro/Generator.h>

cppkit::coro::Generator<int> range(int count) {
  for (int i = 0; i < count; ++i) {
    co_yield i;
  }
}

for (int value : range(3)) {
  // 0, 1, 2
}
```

Coroutine frame allocation can be customized globally with
`cppkit::coro::set_frame_allocator()`. Both `Task` and `Generator` use it, which
makes it possible to plug in a pool or an arena; pass an empty
`FrameAllocator{}` to restore the default allocator.

`AsyncGenerator<T>` allows `co_await` before each value is yielded:

```cpp
#include <cppkit/coro/AsyncGenerator.h>

cppkit::coro::AsyncGenerator<int> numbers(Runtime& runtime) {
  for (int i = 0; i < 3; ++i) {
    co_await sleep_for(runtime, 1ms);
    co_yield i;
  }
}

auto generator = numbers(runtime);
while (auto value = co_await generator.next()) {
  use(*value);
}
```

`select()` waits for the first ready channel. Values in the other channels stay
queued and can be consumed by a later receive/select:

```cpp
auto result = co_await cppkit::coro::select(first, second);
// result.index identifies the channel; result.value is the moved value
```

`Strand` is a serial executor over a runtime. Work posted to a strand runs one
callable at a time in FIFO order, which gives coroutine state a thread-affine
critical section without blocking a worker:

```cpp
cppkit::coro::Strand strand(runtime);
strand.post([] { /* serialized with other strand work */ });
```

## Error handling

Recoverable runtime failures are returned as `cppkit::Result<T>` /
`cppkit::Status`; `cppkit::Error` carries a `std::error_code` plus optional
context. Exceptions are reserved for programmer errors and coroutine control
flow. Legacy throwing variants have been removed; the public I/O and scheduling
API is Result-first, with structured parser errors and error callbacks. See
[docs/error-model.md](docs/error-model.md) for the detailed model.

```cpp
auto response = client.get(url);
if (!response) {
  if (response.error().code() == cppkit::errc::k_timeout) {
    // deadline expired
  }
  return;
}

if (response->status == 404) {
  // a normal HTTP result, not an Error
}
```

## Examples

| Example | Description |
| --- | --- |
| `examples/thread_pool.cpp` | thread pool, futures, bounded queue |
| `examples/config/config.cpp` | INI config loading, typed access, units |
| `examples/log/logging.cpp` | logging, rotating file, async sink |
| `examples/net/echo_server.cpp`, `echo_client.cpp` | TCP echo |
| `examples/net/timer.cpp` | event-loop timers |
| `examples/coro/coro_echo_server.cpp`, `coro_echo_client.cpp` | coroutine echo |
| `examples/http/http_server.cpp`, `http_client.cpp` | HTTP server/client |
| `examples/http/ws_echo_server.cpp`, `ws_client.cpp` | WebSocket echo |

## Version

CMake generates and installs `cppkit/Version.h`:

```cpp
#include <cppkit/Version.h>

const char* version = cppkit::version_string();
```

## Platform

CppKit supports Linux and Windows 10+:

- Linux uses the `epoll` poller and POSIX sockets.
- Windows uses Winsock with the portable `select` poller. Thread names use
  `SetThreadDescription`, and ANSI console colors are enabled through virtual
  terminal processing.
- The `select` backend is limited by `FD_SETSIZE` and scans the registered set
  on every wait. An IOCP backend is a possible future addition for large-scale
  Windows servers.

## License

MIT. See [LICENSE](LICENSE).
