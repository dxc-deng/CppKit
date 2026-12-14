# Parser fuzz targets

使用 libFuzzer 对 HTTP/1.x 解析器和 WebSocket 帧解析器做覆盖率引导的模糊测试。
只支持 Clang，默认不构建。

## 构建

需要支持 `-fsanitize=fuzzer` 的 Clang（Ubuntu 24.04 的 Clang 18 因
`__cpp_concepts` 兼容问题不能直接使用，建议 Clang 19+）：

```bash
CC=clang CXX=clang++ cmake -S . -B build/fuzz \
  -DCPPKIT_BUILD_FUZZERS=ON \
  -DCPPKIT_BUILD_TESTS=OFF \
  -DCPPKIT_BUILD_EXAMPLES=OFF
cmake --build build/fuzz -j
```

## 运行

仓库自带最小 seed corpus（`fuzz/corpus/`），CI 会在此基础上继续变异：

```bash
./build/fuzz/fuzz/cppkit_fuzz_http fuzz/corpus/http -max_total_time=60
./build/fuzz/fuzz/cppkit_fuzz_websocket fuzz/corpus/websocket -max_total_time=60
```

崩溃样本会写入当前目录，建议通过 `-artifact_prefix=build/fuzz/` 指定位置。
CI 每次 push 运行短时 smoke，nightly workflow 运行更长时间。
