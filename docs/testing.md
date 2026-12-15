# CppKit 测试体系

## 测试分层

| 层级 | 位置 | 说明 |
| --- | --- | --- |
| 单元测试 | `tests/`、`tests/container` | 自研轻量 harness，无第三方测试框架依赖 |
| 容器测试 | `tests/container` | 内联/堆切换、环绕、generation、并发队列、LRU、分块存储 |
| 配置测试 | `tests/config` | INI 语法、类型转换、单位、分层 ConfigStore、环境/CLI、Schema |
| 网络应用测试 | `tests/net`、`tests/http` | Stream、路由参数、middleware、健康检查、Prometheus、优雅关闭 |
| 集成测试 | `tests/net`、`tests/http` | 本机 loopback TCP/UDP/Unix socket、HTTP/WebSocket server/client |
| 并发与生命周期 | ThreadPool/Coro/Net 测试 | 随机取消风暴、连接 churn、重连、超时、背压、带活跃连接析构 |
| HTTP 客户端 | `tests/http/test_http_client.cpp` | keep-alive 复用、读超时、256 KiB body 往返 |
| Sanitizer | CI + presets | Linux ASan/UBSan/TSan，Windows ASan |
| 覆盖率 | CI coverage job | gcovr 行/分支覆盖率 |
| Fuzz | `fuzz/` | libFuzzer 覆盖 HTTP/1.x 与 WebSocket 解析器 |
| 重复压力 | CI stress + nightly | `ctest --repeat until-fail:N` |

当前核心构建包含 8 个 CTest 目标、249 个测试用例；启用 `CPPKIT_WITH_TLS=ON`
时额外增加 `cppkit_tls_tests` 的 6 个用例（原始 TLS 握手、HTTPS 往返与
keep-alive、HTTPS 超时、非法客户端拒绝、WSS 回显）。

## 本地命令

```bash
cmake --preset debug
cmake --build --preset debug -j
ctest --preset debug
```

Sanitizer：

```bash
cmake --preset asan
cmake --build --preset asan -j
ctest --preset asan

cmake --preset tsan
cmake --build --preset tsan -j
ctest --preset tsan
```

重复压力：

```bash
ctest --test-dir build/debug --schedule-random \
  --repeat until-fail:10 --output-on-failure
```

## 覆盖率

```bash
cmake --preset coverage
cmake --build --preset coverage -j
ctest --preset coverage
gcovr --root . \
  --filter 'include/cppkit/' --filter 'src/' \
  --exclude 'tests/' --exclude 'build/' \
  --txt --json-summary coverage-summary.json \
  --xml coverage.xml --html-details coverage.html
```

CI 使用 gcovr 生成文本、JSON、XML 和 HTML 报告，并上传 artifact。当前基线约为：

- 行覆盖率：约 80%
- 分支覆盖率：约 47%

CI 门槛暂定为行覆盖 70%、分支覆盖 40%，用于防止明显回退。

## Fuzz

Parser fuzz target 位于 `fuzz/`，只支持 Clang，默认不构建：

```bash
CC=clang CXX=clang++ cmake -S . -B build/fuzz \
  -DCPPKIT_BUILD_FUZZERS=ON \
  -DCPPKIT_BUILD_TESTS=OFF \
  -DCPPKIT_BUILD_EXAMPLES=OFF
cmake --build build/fuzz -j

mkdir -p fuzz/corpus/http fuzz/corpus/websocket
./build/fuzz/fuzz/cppkit_fuzz_http fuzz/corpus/http -max_total_time=60
./build/fuzz/fuzz/cppkit_fuzz_websocket fuzz/corpus/websocket -max_total_time=60
```

> Clang 18 会把 `__cpp_concepts` 报告为 `201907L`，libstdc++ 14 因此隐藏
> `std::expected`。默认 libstdc++ 环境建议使用 Clang 19+。

CI 每次 push 运行 30 秒 smoke；nightly workflow 运行 300 秒。

## CI 矩阵

| Job | 内容 |
| --- | --- |
| Build (g++) | Release，测试 + 示例 |
| Build (clang++-19) | Release，测试 + 示例 |
| Sanitizers (asan-ubsan) | Debug，ASan + UBSan |
| Sanitizers (tsan) | Debug，TSan |
| Shared libraries | Release 动态库 |
| TLS (OpenSSL) | 可选 `CppKit::tls` 构建，TLS/HTTPS/WSS 客户端与服务端集成测试 |
| Coverage (gcovr) | Debug + 覆盖率门槛 |
| Repeat stress | Debug，`--schedule-random` 且全量测试重复 3 次 |
| Parser fuzz smoke | Clang 19，HTTP/WebSocket 各 30 秒 |
| Benchmarks build | Release benchmark harness 编译检查 |
| Windows (MSVC, select) | Release，select poller，包含安装与 package consumer |
| Windows ASan | Debug，MSVC AddressSanitizer |
| Install and consume | Linux 安装后 package consumer |

Nightly workflow 额外运行 ASan 10 次、TSan 5 次和 300 秒 parser fuzz。
