# CppKit

[English](README.md) | 简体中文

CppKit 是一个面向 Linux 和 Windows 的小型 C++23 工具库，以单个库的形式提供
七个组件：

| 组件 | 公开头文件 | 命名空间 | 说明 |
| --- | --- | --- | --- |
| ThreadPool | `include/cppkit/ThreadPool.h` | `cppkit` | 支持有界/无界队列、优先级、延迟任务、取消、指标和动态扩缩容的线程池。 |
| container | `include/cppkit/container` | `cppkit::container` | SmallVector、RingBuffer、IntrusiveList、SlotMap、SmallFlatMap、SPSC/MPMC 队列、LRU、SegmentedVector、DynamicBitset。 |
| config | `include/cppkit/config` | `cppkit::config` | 零依赖 INI 解析器，支持类型读取、范围/时长/大小单位、合并和结构化错误。 |
| log | `include/cppkit/log` | `cppkit::log` | 结构化、线程安全的日志库，支持格式化字符串、可组合 sink、文件轮转和可选异步输出。 |
| coro | `include/cppkit/coro` | `cppkit::coro` | 惰性 `Task<T>`、同步/异步 Generator、Channel 与 `select`、`Strand`、线程池 Runtime、信号量、Scope 和异步互斥锁。 |
| net | `include/cppkit/net` | `cppkit::net` | epoll/select reactor、TCP/UDP/Unix socket、IPv4/IPv6、定时器、指标和协程适配层。 |
| http | `include/cppkit/http` | `cppkit::http` | HTTP/1.1 解析器、序列化、同步客户端、服务端，以及 WebSocket 服务端/客户端。 |

所有组件都编译进同一个 CMake target：`CppKit::cppkit`。内部依赖层次如下：

```text
config   container   ThreadPool   log

coro    (使用 ThreadPool + log)
    |
net     (使用 coro + log)
    |
http    (使用 net + log + container)
```

公开头文件按组件分组：

```cpp
#include <cppkit/ThreadPool.h>
#include <cppkit/container/SmallVector.h>
#include <cppkit/config/Config.h>
#include <cppkit/log/Logging.h>
#include <cppkit/coro/Task.h>
#include <cppkit/net/TcpServer.h>
```

容器语义与基准见 [docs/containers.md](docs/containers.md)；配置语法与类型读取见
[docs/config.md](docs/config.md)；网络应用能力与可选 TLS 见
[docs/net-application.md](docs/net-application.md)。

## 环境要求

- Linux，或 Windows 10+（Winsock）
- CMake 3.21+
- 支持 `<format>` 和 `std::move_only_function` 的 C++23 编译器和标准库：
  GCC 13+（libstdc++ 13+）、使用 libstdc++ 13+ 的 Clang，或
  Visual Studio 2022 17.4+

## 构建

```bash
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

或者手动构建：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Windows 下默认使用 Visual Studio 生成器：

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

也可以使用 `windows` preset：

```powershell
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

### 选项

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `CPPKIT_BUILD_TESTS` | 顶层构建时为 `ON` | 是否构建测试。 |
| `CPPKIT_BUILD_EXAMPLES` | 顶层构建时为 `ON` | 是否构建示例。 |
| `CPPKIT_SANITIZE` | 空 | 逗号分隔的 sanitizer，例如 `address,undefined` 或 `thread`。MSVC 仅支持 `address`。 |
| `CPPKIT_COVERAGE` | `OFF` | GCC/Clang gcov 覆盖率插桩，配合 gcovr 生成报告。 |
| `CPPKIT_BUILD_FUZZERS` | `OFF` | 构建 libFuzzer HTTP/WebSocket 解析器目标，仅支持 Clang。 |
| `CPPKIT_WITH_TLS` | `OFF` | 构建可选 `CppKit::tls` 组件。 |
| `CPPKIT_TLS_BACKEND` | `auto` | TLS 后端：`auto` 或 `openssl`。 |
| `CPPKIT_NET_POLLER` | Linux 下为 `epoll`，其他平台为 `select` | 网络 poller 后端：`epoll` 或 `select`。 |
| `BUILD_SHARED_LIBS` | `OFF` | 构建共享库而不是静态库。 |

### Presets

`CMakePresets.json` 提供 `debug`、`release`、`asan`、`tsan`、`shared`、
`select`、`ci`、`coverage` 和 `windows` 配置，以及对应的构建和测试 preset。
覆盖率、fuzz、压力测试和 CI 说明见 [docs/testing.md](docs/testing.md)。

```bash
cmake --preset asan
cmake --build --preset asan
ctest --preset asan
```

## 安装与使用

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix /opt/cppkit
```

下游项目使用方式：

```cmake
find_package(CppKit CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE CppKit::cppkit)
```

## 线程池快速开始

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
    return 1;  // 被拒绝或线程池已停止
  }
  int result = future->get();  // 42

  auto posted = pool.post([] { /* 在 worker 线程执行 */ });
  if (!posted) {
    // k_shutdown、k_rejected 或 k_overflow
  }
  pool.wait_idle();
  pool.shutdown(true);  // 排空队列中的任务
}
```

`shutdown(false)` 会丢弃队列中的任务。提交失败通过 `Error` 返回；任务自身抛出的
异常仍由返回的 future 携带。完整示例见
[examples/thread_pool.cpp](examples/thread_pool.cpp)。

线程池支持运行时扩缩容并暴露指标：

```cpp
pool.set_thread_count(8);

auto submitted = pool.submit_cancellable([] { return compute(); });
if (!submitted) {
  return;  // 被拒绝或线程池已停止
}
auto future = std::move(submitted->first);
const std::uint64_t id = submitted->second;
if (!pool.cancel(id)) {
  // 任务已经开始执行
}

const cppkit::ThreadPoolMetrics metrics = pool.metrics();
// thread_count、worker_count、pending/active/completed/rejected/cancelled
```

被取消任务的 future 会抛出 `ThreadPoolCancelled`。任务还可以设置优先级、
延迟执行或带 future 调度：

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

`Options::queue_policy` 可选 `k_fifo`（默认）或 `k_lifo`。

## TCP 服务端快速开始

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

  // 在各自 IO loop 上关闭活跃连接，并 join 线程池。
  server.stop();
}
```

`stop()` 是阻塞且幂等的；析构一个仍在运行的 server 会自动执行同样的关闭流程。
`CoroServer` 也提供相同的 `stop()`。

### 超时与发送背压

`TcpServer::Options` 还可以配置连接保护：

```cpp
cppkit::net::TcpServer::Options options;
options.idle_timeout = std::chrono::seconds(60);    // 无读写进展
options.read_timeout = std::chrono::seconds(30);    // 收到部分请求后未消费完
options.write_timeout = std::chrono::seconds(30);   // 输出缓冲未排空
options.max_output_buffer_size = 16 * 1024 * 1024;  // 默认 64 MiB，0 表示不限

server.set_high_water_mark_callback(
    [](const cppkit::net::TcpConnectionPtr&, std::size_t size) { /* ... */ },
    8 * 1024 * 1024);
server.set_low_water_mark_callback(
    [](const cppkit::net::TcpConnectionPtr&, std::size_t size) { /* ... */ },
    2 * 1024 * 1024);
```

超时为 `0` 表示禁用。输出缓冲超过硬上限会直接关闭连接。`read_timeout` 从收到
一个请求的首字节开始计时，应用把输入缓冲消费完后取消。

`InetAddress` 支持 IPv4 和 IPv6 字面量，`resolve()` 使用 `AF_UNSPEC` 的
`getaddrinfo`，返回 `Result<InetAddress>`。域名解析可以放到线程池：

```cpp
cppkit::net::InetAddress v6("::1", 9000);

auto pending = cppkit::net::InetAddress::resolve_async(pool, "example.com", 80);
auto resolved = pending.get();
if (resolved) {
  cppkit::net::TcpClient client(&loop, *resolved, "Client");
  client.connect([](cppkit::Status status) {
    // status 报告异步连接结果
  });
}
```

`TcpServer::metrics()` 提供 accept/关闭/活跃连接数、收发字节数和事件循环中
待处理任务数。

UDP 与 Unix domain socket 作为底层原语提供：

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

## HTTP 快速开始

`HttpServer` 和 `HttpClient` 实现 HTTP/1.1：请求/响应解析、Content-Length 与
chunked body、keep-alive、HEAD 和精确路径路由。HTTPS 由可选 `CppKit::tls`
组件提供（`CPPKIT_WITH_TLS=ON`）：客户端在 `HttpClientOptions` 中配置
`transport_factory`，服务端在 `HttpServer::Options` 中配置
`connection_filter_factory`，详见
[docs/net-application.md](docs/net-application.md)。未启用时使用 `http://` URL。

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

// 客户端：
// cppkit::http::HttpClient client;  // 复用空闲 keep-alive 连接
// const auto response = client.get("http://127.0.0.1:8080/hello");
```

示例见 [examples/http/http_server.cpp](examples/http/http_server.cpp) 和
[examples/http/http_client.cpp](examples/http/http_client.cpp)。

### WebSocket

基于 HTTP upgrade 实现 RFC 6455 WebSocket：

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

支持：masking、分片、ping/pong、close 握手、text/binary、UTF-8 与 close code
校验、子协议协商、路径校验和消息大小限制。`wss://` 由可选 `CppKit::tls`
组件提供（`make_websocket_transport_factory` / `make_server_filter_factory`）。
暂不支持 permessage-deflate。

示例见 [examples/http/ws_echo_server.cpp](examples/http/ws_echo_server.cpp) 和
[examples/http/ws_client.cpp](examples/http/ws_client.cpp)。

### 自动重连

`TcpClient` 可以在已建立连接断开后自动重连：

```cpp
cppkit::net::TcpClient client(&loop, address, "Client");
client.set_auto_reconnect(true, std::chrono::seconds(1), 5);
client.connect();
```

`max_attempts` 表示自上次显式 `connect()` 以来的重连次数；`< 0` 表示无限，
`0` 表示禁用。显式调用 `disconnect()` 总会停止重连。

网络层使用平台抽象（`Platform.h`、`socket_t` 和可移植错误助手）以及两个 poller。
Linux 默认使用 `epoll`，Windows 默认使用 `select`；可移植的 `select` 后端也可以
在 Linux 上通过 `select` preset 或 `-DCPPKIT_NET_POLLER=select` 启用，并且会跑
完整测试套件。`select` 受 `FD_SETSIZE` 限制，每次等待都要扫描全部描述符，因此
面向可移植性和中小规模并发，而不是高性能网络。

## 日志快速开始

日志库没有宏。所有消息使用 `std::format` 语法，`logger->syserr()` /
`logger->sysfatal()` 会自动追加当前 `errno`。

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

用 `AsyncSink` 包裹 sink 即可开启异步文件输出：

```cpp
auto file = std::make_shared<cppkit::log::AsyncSink>(
    std::make_shared<cppkit::log::RotatingFileSink>(
        "logs/app.log", 10 * 1024 * 1024, 5));
```

默认 free function（`cppkit::log::info(...)`、`warn(...)`、`syserr(...)` 等）
写入进程级默认 logger。可以通过 `get_logger("app")` 获取 logger，每个 logger
可以有自己的级别、格式和 sink。

完整 API 见 [include/cppkit/log/Logging.h](include/cppkit/log/Logging.h)，
可运行示例见 [examples/log/logging.cpp](examples/log/logging.cpp)。

## 协程快速开始

`Task<T>` 是惰性的、只能移动。`spawn` 返回可取消、可 join 的
`TaskHandle<T>`；`sync_wait` 会在非 Runtime 线程上阻塞等待任务完成。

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
  // handle.cancel();  // 请求取消
  std::cout << handle.join() << '\n';

  std::cout << sync_wait(runtime, compute(runtime)) << '\n';
}
```

取消基于 `std::stop_token`。异步原语默认使用当前 Task 的 token；
`Channel`、`AsyncMutex`、`Semaphore`、`sleep_for` 以及 net 协程 await 也支持
显式传入 token。被取消的操作会抛出 `coro::TaskCancelled`。剩余协程路线图见
[TODO.md](TODO.md)。

同时提供非阻塞辅助接口：
`AsyncMutex::try_lock` 与 `AsyncLockGuard`、
`Semaphore::try_acquire` / `count` / `capacity`、
`Channel::try_send` / `try_receive` / `size` / `capacity`。

组合器提供 `when_any()`、`race()`、变参 `when_all()`（含类型化结果聚合）和
`with_timeout()`。`Scope` 支持取消，左值 `Task` 可以直接 `co_await`，
`TaskHandle` 也可以在不阻塞 Runtime 线程的情况下 `co_await`。

```cpp
auto value = co_await with_timeout(runtime, fetch(runtime), 500ms);
if (!value) {
  // 超时，fetch() 已被取消
}
```

`Generator<T>` 提供同步的惰性序列，使用 `co_yield` 逐个产生值；生成器体抛出的
异常会由迭代器重新抛出：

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

协程帧分配可通过 `cppkit::coro::set_frame_allocator()` 全局定制，`Task` 和
`Generator` 都会使用它，可接入内存池或 arena；传入空的 `FrameAllocator{}`
恢复默认分配器。

`AsyncGenerator<T>` 允许在每次 `co_yield` 前 `co_await`：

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

`select()` 等待多个 Channel 中第一个就绪的值；其他 Channel 的值保持排队，
后续 receive/select 仍可消费：

```cpp
auto result = co_await cppkit::coro::select(first, second);
// result.index 是就绪 Channel 的下标，result.value 是移动出的值
```

`Strand` 是 Runtime 上的串行执行器。投递到同一个 Strand 的 callable 按 FIFO
逐个执行，可在不阻塞 worker 的情况下为协程状态提供线程亲和的临界区：

```cpp
cppkit::coro::Strand strand(runtime);
strand.post([] { /* 与同一 Strand 的其他任务串行 */ });
```

## 错误处理

可恢复的运行失败统一通过 `cppkit::Result<T>` / `cppkit::Status` 返回；
`cppkit::Error` 同时保留 `std::error_code` 和可选上下文。异常只用于程序员错误和协程控制流。
旧抛异常接口已移除；公开的 I/O 与调度接口采用 Result-first，并配合结构化解析
错误和错误回调。完整规则见 [docs/error-model.md](docs/error-model.md)。

```cpp
auto response = client.get(url);
if (!response) {
  if (response.error().code() == cppkit::errc::k_timeout) {
    // 超时
  }
  return;
}

if (response->status == 404) {
  // 正常 HTTP 结果，不是 Error
}
```

## 示例

| 示例 | 说明 |
| --- | --- |
| `examples/thread_pool.cpp` | 线程池、future、有界队列 |
| `examples/config/config.cpp` | INI 配置加载、类型读取、单位 |
| `examples/log/logging.cpp` | 日志、轮转文件、异步 sink |
| `examples/net/echo_server.cpp`、`echo_client.cpp` | TCP echo |
| `examples/net/timer.cpp` | EventLoop 定时器 |
| `examples/coro/coro_echo_server.cpp`、`coro_echo_client.cpp` | 协程 echo |
| `examples/http/http_server.cpp`、`http_client.cpp` | HTTP 服务端/客户端 |
| `examples/http/ws_echo_server.cpp`、`ws_client.cpp` | WebSocket echo |

## 版本

CMake 会生成并安装 `cppkit/Version.h`：

```cpp
#include <cppkit/Version.h>

const char* version = cppkit::version_string();
```

## 平台

CppKit 支持 Linux 和 Windows 10+：

- Linux 使用 `epoll` poller 和 POSIX socket。
- Windows 使用 Winsock 和可移植的 `select` poller。线程名使用
  `SetThreadDescription`，ANSI 控制台颜色通过 virtual terminal processing 开启。
- `select` 后端受 `FD_SETSIZE` 限制，每次等待都会扫描已注册集合。IOCP 后端是
  后续面向大规模 Windows 服务端的可选方向。

## 许可证

MIT，见 [LICENSE](LICENSE)。
