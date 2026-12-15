# CppKit 配置读取

`cppkit::config::Config` 是一个零依赖的 INI 风格配置读取器，返回统一的
`Result<T>` / `Status`，错误上下文包含文件名和行号。

## 语法

```ini
; 全局配置
global = 42
enabled = yes
name = "cpp kit"

[server]
host: 127.0.0.1
port = 8080
timeout = 250ms
max_body = 1MiB
escaped = "line\nnext"
```

支持：

- `[section]` 分组；没有分组的键位于默认 section。
- `key = value` 和 `key: value`。
- `;` / `#` 整行注释；未加引号的值可用空白后的 `#` / `;` 追加行尾注释。
- 单引号或双引号值，支持 `\n`、`\r`、`\t`、`\\`、`\"`、`\'`、`\0`。
- CRLF、UTF-8 BOM。
- 重复键最后一次生效。
- 带点号的键使用最后一次 `.` 分隔 section：`server.port`。
  section 名本身包含点时，使用 `get(section, key)` 重载。

## 快速开始

```cpp
#include <cppkit/config/Config.h>

auto loaded = cppkit::config::Config::load("app.ini");
if (!loaded) {
  log.error("config: {}", loaded.error().message());
  return;
}

const auto& config = *loaded;
const auto host = config.get_or<std::string>("server.host", "127.0.0.1");
const auto port = config.get_or<int>("server.port", 8080);
const auto timeout =
    config.get_or<std::chrono::milliseconds>("server.timeout", 5s);
```

也可以直接解析内存文本：

```cpp
auto config = cppkit::config::Config::parse("[app]\nname = demo\n", "inline.ini");
```

## 类型读取

```cpp
Result<std::string> get_string(...);
Result<bool>        get_bool(...);
Result<std::int64_t> get_int64(...);
Result<std::uint64_t> get_uint64(...);
Result<double>      get_double(...);
Result<std::chrono::milliseconds> get_duration(...);
Result<std::uint64_t> get_size(...);
```

泛型版本支持 `std::string`、`bool`、整数、浮点数和
`std::chrono::milliseconds`：

```cpp
auto port = config.get<int>("server.port");
auto timeout = config.get<std::chrono::milliseconds>("server.timeout");
```

整数范围检查会返回 `errc::k_invalid_value`；缺失键返回 `errc::k_not_found`；
语法错误返回 `errc::k_protocol`，上下文包含 `source:line`。

## 单位

持续时间后缀：

| 后缀 | 含义 |
| --- | --- |
| 无 / `ms` | 毫秒 |
| `ns` | 纳秒 |
| `us` | 微秒 |
| `s` | 秒 |
| `m` | 分钟 |
| `h` | 小时 |
| `d` | 天 |

大小后缀：

| 后缀 | 含义 |
| --- | --- |
| 无 / `B` | 字节 |
| `KB` / `KiB` | 1000 / 1024 |
| `MB` / `MiB` | 10^6 / 1024² |
| `GB` / `GiB` | 10^9 / 1024³ |
| `TB` / `TiB` | 10^12 / 1024⁴ |

## 写入与合并

```cpp
cppkit::config::Config config;
config.set("server.port", "8080");
config.set("server.host", "127.0.0.1");

cppkit::config::Config overlay;
overlay.set("server.port", "9090");

config.merge(overlay, false);  // 不覆盖已有值
config.merge(overlay, true);   // 覆盖已有值

const std::string text = config.to_string();  // 确定性排序
```

`keys(section)` 和 `sections()` 用于遍历。`to_string()` 会自动为包含空白、注释
字符、引号或反斜杠的值加引号。

## 分层配置与校验

```cpp
auto store = cppkit::config::ConfigStoreBuilder()
    .add_file("config/defaults.ini")
    .add_file_if_exists("config/local.ini")
    .add_env("APP_")
    .add_cli(argc, argv)
    .build();
if (!store) {
  log.error("store: {}", store.error().message());
  return;
}

const int port = store->get_or<int>("server.port", 8080);
```

优先级按加入顺序递增，后加入的 source 覆盖先加入的 source。环境变量使用
`APP_SERVER__PORT` 映射为 `server.port`；CLI 支持 `--server.port=9000` 和
`--server.port 9000`。

```cpp
cppkit::config::ConfigSchema schema;
schema.required<int>("server.port")
      .range<int>("server.port", 1, 65535)
      .required<std::string>("server.host")
      .optional<bool>("server.tls");

std::vector<cppkit::config::ConfigIssue> issues;
if (!schema.validate(config, &issues).has_value()) {
  // issues 包含所有校验失败的 key 和 Error
}
```

每个配置项保留来源文件和行号，合并后转换失败仍能定位到原始 source。

## 线程安全与文件读取

- `Config` 本身不是线程安全的；加载完成后的只读访问可以由多个线程并发进行。
- `load()` 一次性读取文件；不存在运行时重载、文件监视或环境变量覆盖。
- 默认不展开 `${...}` 占位符；需要时由应用层处理。

## 示例

[examples/config/config.cpp](../examples/config/config.cpp)：

```bash
cmake --preset debug
cmake --build --preset debug -j
./build/debug/examples/config_example app.ini
```
