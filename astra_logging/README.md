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
日志宏

| 日志宏   | 等级    | 示例               |
|-------|-------|------------------|
| ALOGI | info  | ALOGI <<"ddd";   |
| ALOGD | debug | ALOGD <<"debug"; |
| ALOGF | fatal | ALOGF <<"fatal"; |
| ALOGW | warn  | ALOGW <<"warn";  |
| ALOGE | error | ALOGE <<"error"; |
| ALOGT | trace | ALOGT <<"trace"; |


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
#include <astra/logging/alog.hpp>     // ASTRA_* 宏
#include <astra/logging/logging.hpp>  // initialize / set_default_level / sink 管理

int main() {
  astra::logging::initialize();                 // 可省略：未初始化也能用（默认 console + Info）
  astra::logging::set_default_level(astra::logging::Severity::Debug);

  ALOGI << "DDS " << ddd;                        // 默认 logger 名 "astra"
  ALOGW << "queue depth " << depth << " exceeded";
  ALOGE << "create writer failed: " << reason;

  astra::logging::shutdown();                    // 幂等；之后记录被丢弃而不是访问已释放状态
}
```

宏是**表达式**（不是 `do{}` 块），因此 `if (x) ALOGI << "a"; else ALOGW << "b";` 合法。

### 4.3 级别与过滤

| 级别     | 宏       | 说明              |
|--------|---------|-----------------|
| Trace   | `ALOGT` | 最详细             |
| Debug   | `ALOGD` | 调试              |
| Info   | `ALOGI` | 正常运行信息（**默认级别**） |
| Warn   | `ALOGW` | 可恢复异常           |
| Error   | `ALOGE` | 失败              |
| Fatal   | `ALOGF` | 致命              |

- 默认级别 `Info`；`set_default_level()` 改全局默认。
- 每个 logger 可单独覆盖：`astra::logging::get_logger("dds").set_level(Severity::Trace)`。
- **过滤发生在格式化之前**：级别不够时连 `operator<<` 都不会被调用，参数不会进缓冲区
  （有单测用计数类型断言"被过滤的语句一次 insertion 都没有"）。

### 4.4 命名 logger

```cpp
astra::logging::Logger& dds = astra::logging::get_logger("dds");
dds.set_level(astra::logging::Severity::Trace);
ALOG_NAMED("dds", astra::logging::Severity::Debug) << "discovery took " << ms << " ms";
```

同名多次调用返回**同一实例**（注册表加锁，logger 永不销毁，引用稳定）。

### 4.5 输出行格式（默认不带文件/行号）

```text
[2026-12-04 21:06:04.142088982] [INFO] [publisher_node]: Hello
 └ 本地时间(纳秒)              └ 级别  └ logger      └ 消息
```

默认 pattern 是 `"[{time}] [{severity}] [{logger}]: {message}"`。
**文件/行号与 pid/tid 不再默认输出** —— 需要它们时自己配一行 pattern 即可。

`ConsoleSink` 默认写 **stderr**，仅在 stderr 是 TTY 时给级别上色（重定向到文件自动无色）。

### 4.5.1 自定义格式

```cpp
#include <astra/logging/format.hpp>

// 想要"文件:行号"就自己拼
astra::logging::set_format_pattern("[{time}] [{severity}] {file}:{line} [{logger}]: {message}");
// → [2026-12-04 21:06:04.142088982] [INFO] publisher.cc:58 [publisher_node]: Hello

// 只要最简形式
astra::logging::set_format_pattern("[{severity}] {message}");
// 空串恢复默认
astra::logging::set_format_pattern("");

// 完全接管渲染（例如输出 JSON，或做脱敏）
astra::logging::set_formatter([](const astra::logging::LogRecord& record, bool) {
    return "{\"level\":\"" + std::string(astra::logging::to_string(record.severity)) +
           "\",\"logger\":\"" + record.logger_name + "\",\"msg\":\"" + record.message + "\"}";
});
astra::logging::set_formatter({});   // 恢复用 pattern
```

支持的占位符：`{time}` `{severity}` `{logger}` `{file}` `{line}` `{tid}` `{pid}` `{message}`；
`{` 与 `}` 用 `{{` / `}}` 转义。

| 行为 | 说明 |
|---|---|
| 未知占位符 `{nope}` | 抛 `std::invalid_argument`，消息里点名是哪一个，**并且不改变**当前格式（不会静默退化成默认） |
| 未闭合 `{time` | 同上，抛异常并给出偏移量 |
| 空 pattern | 恢复默认 |
| `set_formatter` 传空 | 回到当前 pattern |
| 线程安全 | 到处都在打日志时改格式是安全的；渲染线程只在切换瞬间短暂持锁 |
| 颜色 | 只作用于 `{severity}` 字段；其他字段永不上色 |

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
| 看不到日志       | 默认级别是 `Info`，`ALOGD`/`ALOGT` 被过滤；或 `ConsoleSink` 写的是 stderr（`2>/dev/null` 会吞掉） |
| 重定向到文件后没有颜色 | 设计如此：非 TTY 不上色                                                                  |
| 多线程日志顺序乱    | 同一线程内保序；跨线程顺序不保证（异步模式下更明显）                                                      |
| 程序退出时崩溃     | 不应发生：state/registry 永不销毁，`shutdown()` 之后记录被丢弃                                   |
| 想临时关掉全部日志   | `set_sinks({})`（空列表保持为空，不会偷偷加回 console）                                         |

更细的契约见 `docs/design/astra_logging.md`（8 节：接口契约 / 内部结构 / 失败边界 / 扩展点 / 测试策略 / 验收命令）。
