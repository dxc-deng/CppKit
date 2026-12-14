# CppKit 错误模型

## 定位

CppKit 的错误模型以“可恢复失败返回值化、程序员错误异常化、取消控制流化”为核心：

- 所有可恢复的公开 API 直接返回 `cppkit::Result<T>` / `cppkit::Status`。
- 异常只用于契约违反（非法参数、非法生命周期）和协程内部传播。
- 取消不是失败；协程内使用 `TaskCancelled`，同步边界使用 `errc::k_cancelled`。
- HTTP 状态码、WebSocket close code 是结果值，不进入错误通道。
- 事件循环、线程池、日志 sink 等边界不允许异常逃逸。

项目尚未发布，网络、HTTP、线程池等 I/O 与调度接口的旧抛异常版本及 `try_*`
兼容包装已经删除。协程内部仍使用异常传播；`TaskHandle::join()` 保留原始异常
类型，`TaskHandle::join_result()` 提供 Result 形态。

## 核心类型

### errc

`include/cppkit/Error.h` 定义库级错误域：

```cpp
enum class errc {
  k_cancelled, k_timeout, k_closed, k_not_connected, k_already_connected,
  k_protocol, k_invalid_url, k_not_found, k_invalid_value,
  k_resolution_failed, k_handshake_failed, k_unsupported, k_rejected,
  k_overflow, k_shutdown, k_invalid_state, k_io, k_unknown,
};
```

- 库语义错误使用 `cppkit_category()`。
- OS 错误继续使用 `std::system_category()` / `std::generic_category()`，不丢失原始
  `errno` / Win32 错误码。
- 比较方式：`error.code() == cppkit::errc::k_timeout`。

| 错误码 | 语义 |
| --- | --- |
| `k_cancelled` | 操作被停止令牌取消 |
| `k_timeout` | 截止时间或 I/O 超时 |
| `k_closed` | 对端关闭、连接已关闭或对象已关闭 |
| `k_not_connected` | 连接尚未建立 |
| `k_already_connected` | 重复连接 |
| `k_protocol` | 协议解析或状态机错误 |
| `k_invalid_url` | URL 不合法 |
| `k_not_found` | 配置项、文件或对象不存在 |
| `k_invalid_value` | 字符串无法转换为目标类型 |
| `k_resolution_failed` | 域名解析失败 |
| `k_handshake_failed` | WebSocket 握手失败 |
| `k_unsupported` | 当前实现不支持的特性或版本 |
| `k_rejected` | 执行器拒绝任务 |
| `k_overflow` | 队列、缓冲区或消息大小超限 |
| `k_shutdown` | 组件已停止，不再接受工作 |
| `k_invalid_state` | 对象状态不允许该操作 |
| `k_io` | 无更具体分类的 I/O 失败 |
| `k_unknown` | 未分类异常或错误 |

### Error

```cpp
class Error {
 public:
  Error() noexcept = default;
  Error(std::error_code code) noexcept;
  Error(std::error_code code, std::string context);

  bool ok() const noexcept;
  explicit operator bool() const noexcept;
  const std::error_code& code() const noexcept;
  std::string_view context() const noexcept;
  std::string message() const;  // 按需格式化
};
```

`code` 保留错误域和数值；`context` 只在失败路径保存可读上下文，成功路径不分配。
`message()` 组合错误码文本和上下文，用于日志展示，不参与错误判断。

### Result / Status

```cpp
template <typename T>
using Result = std::expected<T, Error>;

using Status = Result<void>;
```

辅助函数：

```cpp
template <typename T>
Result<std::decay_t<T>> ok(T&& value);
Status ok() noexcept;

std::unexpected<Error> fail(errc code, std::string context = {});
std::unexpected<Error> fail(std::error_code code, std::string context = {});

Error from_exception(std::exception_ptr) noexcept;
```

`from_exception()` 将 `std::system_error` 映射为其错误码，其余异常映射为
`k_unknown`，供线程池、事件循环和协程适配层统一转换。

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
| 同步可恢复 API | 直接返回 `Result<T>` / `Status`，没有 `try_` 前缀 |
| Channel 非阻塞操作 | `try_send()` / `try_receive()`，`try` 表示“不等待”，不是兼容层 |
| 异步错误 | `ErrorCallback`（`std::function<void(const Error&)>`） |
| 启动/连接完成 | `ConnectCallback = std::function<void(Status)>` |
| 非阻塞无数据 | `std::optional`，不返回错误 |
| 超时 | `Error(errc::k_timeout, context)` |
| 对端关闭 | `Error(errc::k_closed, context)` 或明确的关闭结果 |
| 队列满 | `Error(errc::k_overflow, context)` |
| 组件停止 | `Error(errc::k_shutdown, context)` |

公开 API 不使用 `bool` 表示失败，不使用 `0`/空字符串哨兵，不通过输出参数返回错误。

## 各模块约定

### net

| API | 返回 |
| --- | --- |
| `InetAddress::resolve` | `Result<InetAddress>` |
| `InetAddress::resolve_async` | `std::future<Result<InetAddress>>` |
| `TcpServer::start` / `HttpServer::start` / `WebSocketServer::start` | `Status` |
| `TcpClient::connect(ConnectCallback)` | 完成时回调 `Status` |
| `TcpConnection::send` | `Status` |
| `UdpSocket::send_to` | `Result<std::size_t>` |
| `UdpSocket::receive_from` | `Result<std::optional<io_size>>` |
| `UnixSocket::connect` | `Status` |
| `UnixSocket::send` | `Result<std::size_t>` |
| `UnixSocket::receive` | `Result<std::optional<io_size>>` |
| `EventLoopThread::start_loop` | `Result<EventLoop*>` |

`TcpConnection::send` 从非 loop 线程调用时，成功只表示已入队；后续 I/O 失败通过
`set_error_handler(ErrorCallback)` 上报并关闭连接。`TcpClient` 和 server 类同样通过
`set_error_handler` 暴露异步连接/accept/回调异常。

`UdpSocket::receive_from` 返回 `optional` 为空表示当前没有数据报；长度为零的数据报
是 `optional` 包含 `0`，两者不混淆。

### http / websocket

| API | 返回 |
| --- | --- |
| `HttpParser::parse_error()` | `ParseError { code, detail, http_status }` |
| `HttpSerializer::serialize` | `Result<std::string>` |
| `HttpClient::get/post/request` | `Result<HttpResponse>` |
| `HttpResponseStream::start/write/finish` | `Status` |
| `WebSocketFrameParser::parse_error()` | `WebSocketParseError { code, detail }` |
| `WebSocketClient::connect` | `Status` |
| `WebSocketClient::send_text/send_binary/ping` | `Status` |
| `WebSocketClient::receive` | `Result<std::optional<WebSocketMessage>>` |
| `WebSocketClient::close` | `Status` |

`HttpClient` 对 HTTP 4xx/5xx 返回成功结果；连接、超时、解析失败才返回 `Error`。

`WebSocketClient::receive()` 的 `nullopt` 表示对端正常关闭；超时和协议错误是
`Error`，其中握手失败为 `k_handshake_failed`，帧解析失败为 `k_protocol`，
消息过大为 `k_overflow`。

### coro

- `TaskHandle::join_result()`：非异常等待，将 `TaskCancelled` 映射为
  `errc::k_cancelled`，`std::system_error` 映射为原始错误码。
- `Channel::try_send()`：返回 `Status`，容量耗尽为 `k_overflow`，关闭为 `k_closed`。
- `Channel::try_receive()`：返回 `Result<std::optional<T>>`，空 `optional` 表示暂无值。
- `Channel::close(Error)`，`ChannelClosed::error()` 保留关闭原因。
- 协程内部继续使用 `TaskCancelled` 和异常传播；同步适配层负责转换为 `Result`。
- `select()` 的取消原因和 Channel 关闭原因都以 `Error` 暴露。

### ThreadPool

| API | 返回 |
| --- | --- |
| `post` | `Status` |
| `post_cancellable` | `Result<std::uint64_t>` |
| `submit` | `Result<std::future<T>>` |
| `submit_cancellable` | `Result<std::pair<std::future<T>, std::uint64_t>>` |
| `schedule_after` | `Result<std::uint64_t>` |
| `submit_after` | `Result<std::future<T>>` |

- 提交失败区分 `k_shutdown`、`k_rejected`、`k_overflow`。
- 任务内部异常仍由返回的 `future` 携带，不进入提交 `Result`。
- 调度接口不再使用 `0` 哨兵；失败直接返回 `Error`。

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
6. 析构、关闭和 `shutdown` 路径不抛异常，失败通过 `last_error()` 或错误回调保留。

## 已移除的旧接口

以下早期接口已全部删除，文档和示例不得再引用：

- 抛异常的 `resolve` / `start` / `serialize` / HTTP 客户端方法（现在由同名
  Result 版本取代）。
- `try_resolve` / `try_start` / `try_send` / `try_serialize` / `try_get` /
  `try_post` / `try_request` / `try_submit` / `try_schedule_after` 等兼容包装。
- `TcpClient::set_error_callback(std::function<void(int)>)`，改用
  `set_error_handler(ErrorCallback)`。
- 解析器的 `error()` / `error_status()` 字符串访问器，改用 `parse_error()`。
- `Channel::try_send_result` / `try_receive_result`，改用 `try_send` / `try_receive`。
- `schedule_after` 失败返回 `0` 的哨兵语义。
- `Channel::close(std::exception_ptr)`，改用 `close(Error)`。

## 示例

```cpp
auto response = client.get(url);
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
auto status = pool.post(task, cppkit::ThreadPool::Priority::k_normal);
if (!status) {
  if (status.error().code() == cppkit::errc::k_overflow) {
    // 队列满
  }
}
```

```cpp
auto resolved = cppkit::net::InetAddress::resolve("example.com", 80);
if (!resolved) {
  log.error("resolve failed: {}", resolved.error().message());
  return;
}
client.connect(*resolved);
```
