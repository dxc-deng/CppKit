# CppKit 错误模型

## 定位

CppKit 的错误模型以“可恢复失败返回值化、程序员错误异常化、取消控制流化”为核心：

- 新的可恢复 API 返回 `cppkit::Result<T>` / `cppkit::Status`。
- 异常只用于契约违反（非法参数、非法生命周期）和协程内部传播。
- 取消不是失败；协程内使用 `TaskCancelled`，同步边界使用 `errc::k_cancelled`。
- HTTP 状态码、WebSocket close code 是结果值，不进入错误通道。
- 事件循环、线程池、日志 sink 等边界不允许异常逃逸。

旧抛异常 API 保留为兼容层，新代码优先使用 `try_*` API。

## 核心类型

### errc

`include/cppkit/Error.h` 定义库级错误域：

```cpp
enum class errc {
  k_cancelled, k_timeout, k_closed, k_not_connected, k_already_connected,
  k_protocol, k_invalid_url, k_resolution_failed, k_handshake_failed,
  k_unsupported, k_rejected, k_overflow, k_shutdown, k_invalid_state,
  k_io, k_unknown,
};
```

- 库语义错误使用 `cppkit_category()`。
- OS 错误继续使用 `std::system_category()` / `std::generic_category()`。
- 比较方式：`error.code() == cppkit::errc::k_timeout`。

### Error

```cpp
class Error {
 public:
  Error() noexcept = default;
  Error(std::error_code code) noexcept;
  Error(std::error_code code, std::string context);

  bool ok() const noexcept;
  const std::error_code& code() const noexcept;
  std::string_view context() const noexcept;
  std::string message() const;  // 按需格式化
};
```

`code` 保留错误域和数值；`context` 只在失败路径保存可读上下文，成功路径不分配。

### Result / Status

```cpp
template <typename T>
using Result = std::expected<T, Error>;

using Status = Result<void>;
```

辅助函数：

```cpp
Result<T> ok(T&& value);
Status ok();
std::unexpected<Error> fail(errc code, std::string context = {});
std::unexpected<Error> fail(std::error_code code, std::string context = {});
```

## 错误分类

| 类别 | 表达方式 |
| --- | --- |
| 程序员错误 / 契约违反 | `std::invalid_argument`、`std::logic_error`、内部 `assert` |
| 可恢复运行错误 | `Result<T>` / `Status` |
| 预期无数据 | `std::optional` 或显式 outcome |
| 取消 | `TaskCancelled`（协程）/ `errc::k_cancelled`（同步边界） |
| 生命周期拒绝 | `errc::k_shutdown` / `k_rejected` / `k_overflow` |
| HTTP / WebSocket 协议结果 | `HttpResponse.status`、close code |
| 内部不变量破坏 | 日志 + `assert`/abort，不进入公开错误模型 |

不要用 `optional` 表示失败，不要用字符串作为主要错误类型，不要用裸 `int` 跨模块传错误。

## API 约定

| 场景 | 约定 |
| --- | --- |
| 新的同步可恢复 API | `try_*()` 返回 `Result<T>` / `Status` |
| 旧的抛异常 API | 保留，作为兼容层 |
| 异步错误 | `ErrorCallback`（`std::function<void(const Error&)>`） |
| 启动/连接完成 | `std::function<void(Status)>` |
| 非阻塞无数据 | `std::optional`，不返回错误 |
| 超时 | `Error(errc::k_timeout, context)` |
| 对端关闭 | `Error(errc::k_closed, context)` 或明确的关闭结果 |
| 队列满 | `Error(errc::k_overflow, context)` |
| 组件停止 | `Error(errc::k_shutdown, context)` |

## 已迁移 API

### net

| 旧 API | 新 API |
| --- | --- |
| `InetAddress::resolve` | `InetAddress::try_resolve` |
| `InetAddress::resolve_async` | `InetAddress::try_resolve_async` |
| `TcpServer::start` | `TcpServer::try_start` |
| `TcpClient::set_error_callback(int)` | `TcpClient::set_error_handler(ErrorCallback)` |
| `TcpClient::connect()` | `TcpClient::connect(ConnectCallback)` |
| `TcpConnection::send` | `TcpConnection::try_send` + `set_error_callback` |
| `UdpSocket::send_to/receive_from` | `try_send_to` / `try_receive_from` |
| `UnixSocket::connect/send/receive` | `try_connect` / `try_send` / `try_receive` |
| `EventLoopThread::start_loop` | `try_start_loop` |

`TcpConnection::try_send` 从非 loop 线程调用时，成功只表示已入队；后续 I/O 失败通过
`ErrorCallback` 上报并关闭连接。

### http / websocket

| 旧 API | 新 API |
| --- | --- |
| `HttpParser::error()/error_status()` | `HttpParser::parse_error()`（`ParseError`） |
| `serialize` | `try_serialize` |
| `HttpClient::get/post/request` | `try_get/try_post/try_request` |
| `HttpResponseStream::write/finish` | `try_write/try_finish` |
| `WebSocketFrameParser::error()` | `parse_error()`（`WebSocketParseError`） |
| `WebSocketClient::connect/send/receive` | `try_connect/try_send_*/try_receive` |
| `HttpServer::start` | `try_start` + `set_error_handler` |
| `WebSocketServer::start` | `try_start` + `set_error_handler` |

`HttpClient::try_*` 对 HTTP 4xx/5xx 返回成功结果；连接、超时、解析失败才返回 `Error`。
`WebSocketClient::try_receive()` 的 `nullopt` 表示对端正常关闭；超时和协议错误是
`Error`。

### coro

- `TaskHandle::join_result()`：非异常等待，将 `TaskCancelled` 映射为
  `errc::k_cancelled`。
- `Channel::try_send_result()` / `try_receive_result()`。
- `Channel::close(Error)`，`ChannelClosed::error()` 保留关闭原因。
- 协程内部继续使用 `TaskCancelled` 和异常传播；同步适配层负责转换为 `Result`。

### ThreadPool

- `try_post()`：区分 `k_shutdown`、`k_rejected`、`k_overflow`。
- `try_submit()`：提交失败返回 `Result`；任务内部异常仍由 `future` 携带。
- `try_schedule_after()`：不再使用 `0` 哨兵。

### log

- 日志调用保持 `noexcept`，sink 异常不会传播到调用点。
- `Logger::set_error_handler()` 接收 sink 抛出的写入/刷新失败。
- `FileSink::last_error()` / `RotatingFileSink` 继承的 `last_error()` 暴露最近一次
  打开或轮转错误（这类内部失败不会从日志调用点抛出）。

## 边界规则

1. 事件循环 Channel 回调、TcpConnection 用户回调、HTTP/WebSocket handler 异常由
   库捕获并上报，不允许逃逸。
2. ThreadPool worker 捕获任务异常并交给 `ErrorHandler`。
3. 日志 sink 异常由 Logger 捕获并交给 logger error handler。
4. 错误回调自身抛异常时被吞掉，避免二次崩溃。
5. 协程 detached task 的未消费异常记录日志。

## 兼容与迁移状态

- 新 API 为增量添加，旧 API 继续可用。
- 旧 `TcpClient::set_error_callback(std::function<void(int)>)`、解析器字符串错误访问器、
  `schedule_after` 的 `0` 返回值属于兼容接口；新代码不应使用。
- 1.0 前完成旧接口的 deprecation 标注和清理。

## 示例

```cpp
auto response = client.try_get(url);
if (!response) {
  const cppkit::Error& error = response.error();
  if (error.code() == cppkit::errc::k_timeout) {
    // 超时
  } else if (error.code() == cppkit::errc::k_closed) {
    // 对端关闭
  }
  log.error("request failed: {}", error.message());
  return;
}

if (response->status == 404) {
  // 正常 HTTP 结果
}
```

```cpp
auto status = pool.try_post(task, cppkit::ThreadPool::Priority::k_normal);
if (!status) {
  if (status.error().code() == cppkit::errc::k_overflow) {
    // 队列满
  }
}
```
