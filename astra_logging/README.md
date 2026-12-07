# 日志

## 1. 定位

统一日志接口和日志后端

## 2. 主要职责

- 日志级别管理。
- 日志格式统一。
- 日志输出控制。
- 日志过滤。
- 日志文件输出。
- 控制台输出。
- 日志异步输出。
- 日志滚动。
- 日志上下文。
- 日志后端适配。

## 3. 支持

日志宏（**唯一**的用户日志接口；仓库里没有 printf 风格的第二套宏）

| 日志宏   | 等级    | 示例               |
|-------|-------|------------------|
| ALOGI | info  | ALOGI <<"ddd";   |
| ALOGD | debug | ALOGD <<"debug"; |
| ALOGF | fatal | ALOGF <<"fatal"; |
| ALOGW | warn  | ALOGW <<"warn";  |
| ALOGE | error | ALOGE <<"error"; |
| ALOGT | trace | ALOGT <<"trace"; |

宏集合就这六个，没有别的拼法（也没有 printf 风格的第二套）：具名 logger 是**程序化**接口
（`get_logger(name)` / `LogStream`），不是宏；它管过滤与 API，不进日志行。

### 3.2. 日志条目

| Component     | Optional | Default  |
|---------------|----------|----------|
| Timestamp     | NO       | ENABLED  |
| ProgressName  | YES      | ENABLED  |
| Level         | NO       | ENABLED  |
| Message       | NO       | ENABLED  |
| File Context  | YES      | DISABLED |
| Function Name | YES      | DISABLED |

**The log timestamp follows the ISO 8601 standard for local timestamps, i.e. YYYY-MM-DD hh:mm:ss.sss. This component cannot be further configured or disabled.**

默认行因此是 `2026-12-07 12:34:56.789 [INFO] [astra_example_publisher] message`：
三个**必有**组件（Timestamp / Level / Message）永远出现；ProgressName（进程名）默认打开，
`set_progress_name_enabled(false)` 关掉；File Context 与 Function Name 由两个开关控制，默认关闭；
logger 名不是组件，默认**不出现**在行里（它是程序化的过滤/API 句柄）。

**注意：日志接口与具体日志实现分离。**

## 4. 如何使用（快速上手）

### 4.1 链接

```cmake
target_link_libraries(my_node PRIVATE astra::logging)
```

`astra::logging` 是**共享库**：全进程只有一份 sink/level 注册表。
（如果各模块静态链接，每个 `.so` 会各带一份，日志就会分裂 —— 见 docs/03-decisions.md D12。）

### 4.2 最小用法

```cpp
#include <astra/logging/alog.hpp>     // ALOG* 宏
#include <astra/logging/logging.hpp>  // initialize / set_default_level / sink 管理

int main() {
  astra::logging::initialize();                 // 可省略：未初始化也能用（默认 console + Trace）
  astra::logging::set_default_level(astra::logging::Kind::Info);   // 想安静一点时显式改

  ALOGI << "DDS " << ddd;                        // 写默认 logger "astra"；行里显示进程名
  ALOGW << "queue depth " << depth << " exceeded";
  ALOGE << "create writer failed: " << reason;

  astra::logging::shutdown();                    // 幂等；之后记录被丢弃而不是访问已释放状态
}
```

宏是**表达式**（不是 `do{}` 块），因此 `if (x) ALOGI << "a"; else ALOGW << "b";` 合法。

### 4.3 级别与过滤

| 级别     | 宏       | 说明              |
|--------|---------|-----------------|
| Trace   | `ALOGT` | 最详细（**默认级别 = 0**） |
| Debug   | `ALOGD` | 调试              |
| Info    | `ALOGI` | 正常运行信息          |
| Warn    | `ALOGW` | 可恢复异常           |
| Error   | `ALOGE` | 失败              |
| Fatal   | `ALOGF` | 致命              |

- 默认级别 `Kind::Trace`（0）：未显式设置时 `ALOGT` 也有输出，开箱不隐藏任何记录。
  默认值由 `initialize()` 决定；应用调用过 `set_default_level()` 之后 `initialize()` 不再覆盖它。
- 每个 logger 可单独覆盖：`astra::logging::get_logger("dds").set_level(astra::logging::Kind::Trace)`。
- **过滤发生在格式化之前**：级别不够时连 `operator<<` 都不会被调用，参数不会进缓冲区
  （有单测用计数类型断言"被过滤的语句一次 insertion 都没有"）。

### 4.4 命名 logger（程序化）

```cpp
// 名字 + 级别是程序化接口：用来过滤、给某个后端/节点单独调级别，或做 API 句柄。
astra::logging::Logger& dds = astra::logging::get_logger("dds");
dds.set_level(astra::logging::Kind::Trace);

// 要按名字取记录（而不是走六个宏写死的默认 logger）就直接构造 LogStream，
// astra_rcl 的 LogSink 桥就是这么做的：每个 DDS 后端一个 logger，可单独静音。
astra::logging::LogStream(astra::logging::Kind::Debug, __FILE__, __LINE__,
                          __builtin_FUNCTION(), "dds") << "discovery took " << ms << " ms";
```

同名多次调用返回**同一实例**（注册表加锁，logger 永不销毁，引用稳定）。

### 4.5 输出行格式（默认带时间、级别、进程名、消息）

```text
2026-12-07 12:34:56.789 [INFO] [astra_example_publisher] Hello
└ 本地时间(毫秒)          └ 级别   └ 进程名              └ 消息
```

默认 pattern 是 `"{time} [{level}] [{progress_name}] {message}"`。时间戳**不可关闭**
（ISO 8601 本地时间，毫秒精度）；ProgressName 默认打开，可关；File Context 与 Function Name 是两个
独立开关，默认关闭：

```cpp
#include <astra/logging/format.hpp>

astra::logging::set_file_context_enabled(true);     // → "... Hello [node.cc:58]"
astra::logging::set_function_name_enabled(true);    // → "... Hello [node.cc:58] [Publish]"
astra::logging::set_progress_name_enabled(false);   // → "2026-12-07 12:34:56.789 [INFO] Hello"
```

进程名在 `initialize()` 时算一次并缓存（优先 `argv[0]` 的 basename，其次 `/proc/self/exe`，
兜底 `"astra"`），所以同一进程的每一行都一致，且没有逐行开销。

`ConsoleSink` 默认写 **stderr**，仅在 stderr 是 TTY 时给 Level 上色（重定向到文件自动无色）。

### 4.5.1 自定义格式

```cpp
#include <astra/logging/format.hpp>

// 想换掉进程名那一段（例如换成固定标签）就自己写 pattern
astra::logging::set_format_pattern("{time} [{level}] [vehicle] {message}");
// → 2026-12-07 12:34:56.789 [INFO] [vehicle] Hello

// 想完全手排 file:line 也行（开关就不会再追加一次）
astra::logging::set_format_pattern("{time} [{level}] {file}:{line} {message}");
// 空串恢复默认
astra::logging::set_format_pattern("");

// 完全接管渲染（例如输出 JSON，或做脱敏）
astra::logging::set_formatter([](const astra::logging::LogRecord& record, bool) {
    return "{\"level\":\"" + std::string(astra::logging::to_string(record.kind)) +
           "\",\"logger\":\"" + record.logger_name + "\",\"msg\":\"" + record.message + "\"}";
});
astra::logging::set_formatter({});   // 恢复用 pattern
```

支持的占位符：`{time}` `{level}` `{progress_name}` `{message}` `{file}` `{line}`
`{function}`；`{` 与 `}` 用 `{{` / `}}` 转义。

| 行为 | 说明 |
|---|---|
| pattern 缺 `{time}` | 抛 `std::invalid_argument`，消息里说明"时间戳不可关闭"，**并且不改变**当前格式 |
| 未知占位符 `{nope}` | 同上，抛异常并点名是哪一个（不会静默退化成默认） |
| 未闭合 `{time` | 同上，抛异常并给出偏移量 |
| 空 pattern | 恢复默认（默认 pattern 含 `{time}`，时间戳仍在） |
| `set_formatter` 传空 | 回到当前 pattern |
| `set_formatter` 自定义函数 | 接管整行，但时间戳仍强制：返回的行不以本记录时间戳开头时，`"<时间戳> "` 补在最前 |
| 线程安全 | 到处都在打日志时改格式是安全的；渲染线程只在切换瞬间短暂持锁 |
| 颜色 | 只作用于 `{level}` 字段；其他字段永不上色 |

### 4.6 文件输出与滚动

```cpp
auto file = std::make_shared<astra::logging::FileSink>(
    "/var/log/astra/node.log", /*max_bytes=*/64u * 1024 * 1024, /*max_files=*/5);
astra::logging::add_sink(file);    // 或者 set_sinks({...}) 整体替换
```

滚动生成 `node.log.1`、`node.log.2`…；`max_bytes == 0` 关闭滚动，`max_files == 0` 视为 1。
滚动失败不会丢日志（继续写当前文件并把次数记在 `rotation_failures()`）。

### 4.7 异步模式

```cpp
astra::logging::set_async(true, /*queue_capacity=*/8192);
// ... 高频日志 ...
astra::logging::flush();          // 阻塞到调用前入队的记录全部写完并 flush 各 sink
auto stats = astra::logging::statistics();   // {written, dropped}
```

有界队列 + 单后端线程。队列满时：`< Warn` 的记录被丢弃并计入 `dropped`，`>= Warn` **退化为同步写**
（关键日志不会因为异步队列满而消失）。

### 4.8 自定义后端

实现 `astra::logging::Sink`（`write(const LogRecord&)` + 可选 `flush()`）并 `add_sink()` 即可；
新增后端**不需要改任何宏或调用方代码**。测试里用 `OstreamSink`（写任意 `std::ostream`），
生产里可对接车载文件系统、远程上报等。

## 5. 与通信层的关系

`astra_rmw` **不依赖**本模块（见 docs/03-decisions.md D2）：后端插件通过 `rmw::LogSink` 函数指针输出诊断，
由 `astra_rcl` 在 `init_context` 时注册转发，落到本模块的 logger `astra.rcl.rmw.<backend>`。
这样换日志实现不需要重编 DDS 插件。

验证方式（设计文档 §7.4）：把 `options.log_sink.log` 置空，`astra_rcl.log_sink` 用例会失败
—— 证明"后端告警确实经 rcl 桥到了 logging 的 sink"。

## 6. 常见坑

| 现象          | 原因                                                                              |
|-------------|---------------------------------------------------------------------------------|
| 默认输出太多    | 默认级别是 `Kind::Trace`（0），什么都不隐藏；用 `set_default_level(Kind::Info)` 收紧        |
| 看不到日志       | 某个 logger 自己的 `set_level` 高于记录级别；或 `ConsoleSink` 写的是 stderr（`2>/dev/null` 会吞掉） |
| 行里没有 logger 名 | 设计如此：logger 名不是组件（组件表里只有进程名），只作程序化过滤/API 句柄                          |
| 重定向到文件后没有颜色 | 设计如此：非 TTY 不上色                                                                  |
| 多线程日志顺序乱    | 同一线程内保序；跨线程顺序不保证（异步模式下更明显）                                                      |
| 程序退出时崩溃     | 不应发生：state/registry 永不销毁，`shutdown()` 之后记录被丢弃                                   |
| 想临时关掉全部日志   | `set_sinks({})`（空列表保持为空，不会偷偷加回 console）                                         |

更细的契约见 `docs/design/astra_logging.md`（8 节：接口契约 / 内部结构 / 失败边界 / 扩展点 / 测试策略 / 验收命令）。
