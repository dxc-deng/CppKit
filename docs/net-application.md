# 网络应用层能力

本文档记录 CppKit 在基础 net 之上新增的应用层能力，以及所有可选依赖的启用方式。

## Stream / AsyncStream

```cpp
#include <cppkit/net/Stream.h>

auto stream = cppkit::net::TcpStream::connect(
    cppkit::net::InetAddress("127.0.0.1", 8080), 2s);
if (!stream) {
  // 连接失败或超时
}
stream->write_all("hello");
char buffer[1024];
auto n = stream->read(buffer, sizeof(buffer));
```

- `Stream`：同步字节流，支持读/写、`write_all`、超时、关闭。
- `TcpStream` / `UnixStream`：TCP 与 Unix socket 的连接实现。
- `AsyncStream`：协程接口 `Task<size_t> read(Buffer&)` / `Task<void> write(string_view)`。
- `CoroConnectionStream`：将已有 `CoroConnection` 适配为 `AsyncStream`。

## HTTP 应用层

### Query / Form / Cookie

```cpp
#include <cppkit/http/HttpQuery.h>

auto query = cppkit::http::parse_query("page=2&name=hello+world");
auto form = cppkit::http::parse_urlencoded("user=alice&role=admin");

auto cookies = cppkit::http::parse_cookie_header("session=abc; theme=dark");
std::string header = cppkit::http::serialize_cookies(*cookies);
```

### Multipart

```cpp
#include <cppkit/http/Multipart.h>

auto parts = cppkit::http::parse_multipart(content_type, body);
for (const auto& part : parts.value()) {
  // part.name / part.filename / part.content_type / part.data
}
```

### 路径参数与 Middleware

```cpp
server.add_route(cppkit::http::Method::k_get, "/users/{id}",
                 [](const cppkit::http::HttpRequest& request,
                    cppkit::http::HttpResponse& response) {
                   response.body = request.param("id");
                 });

server.use([](const cppkit::http::HttpRequest& request,
              cppkit::http::HttpResponse& response,
              const std::function<void()>& next) {
  response.headers.set("X-App", "cppkit");
  next();
});
```

Matching order：精确路由 → 路径模式路由 → fallback。路径参数保存在
`HttpRequest::path_params`，通过 `request.param("id")` 读取。

## 运维能力

### 连接上限

```cpp
cppkit::net::TcpServer::Options options;
options.max_connections = 1000;  // 0 = unlimited
```

超过上限的 accepted socket 会立即关闭，并计入
`metrics().rejected_connections`。

### 优雅关闭

```cpp
server.stop_graceful(std::chrono::seconds(5));
```

停止 accept 后等待现有连接关闭；超时后强制关闭剩余连接并停止 I/O 线程池。

### 健康检查与 Prometheus

```cpp
#include <cppkit/http/HttpHealth.h>

auto ready = [&] { return database_ready; };
cppkit::http::install_health_routes(*server, ready);
cppkit::http::install_metrics_route(*server, "my_service");
```

- `GET /health`：200 `ok`
- `GET /ready`：200 `ready` 或 503 `not ready`
- `GET /metrics`：Prometheus 文本格式

底层格式化函数：

```cpp
std::string text = cppkit::net::prometheus_metrics(
    "my_service", server.tcp_server().metrics());
```

### 限流

```cpp
#include <cppkit/net/RateLimiter.h>

cppkit::net::TokenBucket bucket(100.0, 200.0);  // 100/s, burst 200
if (!bucket.try_acquire()) {
  // 429 / reject
}
```

## 可选 TLS 组件

TLS 默认关闭，核心库不查找、不链接 OpenSSL：

```bash
cmake -S . -B build \
  -DCPPKIT_WITH_TLS=ON \
  -DCPPKIT_TLS_BACKEND=openssl
```

公共 API：

```cpp
#include <cppkit/tls/Tls.h>

cppkit::tls::ContextOptions options;
options.cert_file = "server.crt";
options.key_file = "server.key";

auto server_ctx = cppkit::tls::Context::server(options);

cppkit::tls::ContextOptions client_options;
client_options.ca_file = "ca.crt";
auto client_ctx = cppkit::tls::Context::client(client_options);

auto stream = cppkit::tls::Stream::connect(
    *client_ctx, address, "example.com", 5s);
```

- `CPPKIT_TLS_BACKEND=auto|openssl`
- Schannel 后端保留接口，当前未实现
- 公共头文件不暴露 OpenSSL 类型
- OpenSSL 后端失败统一映射为 `cppkit::Error`

## 测试

- `tests/net/test_stream.cpp`
- `tests/net/test_server_ops.cpp`
- `tests/http/test_http_app.cpp`
- `tests/tls/test_tls.cpp`（仅在 `CPPKIT_WITH_TLS=ON` 时构建）
