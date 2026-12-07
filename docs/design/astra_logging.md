# astra_logging 模块详细设计

> 状态：契约冻结稿（M1）
> 上游契约：`docs/00-system-architecture.md` §3 / §3.1 / §4 / §5 / §7 / §11、`docs/01-module-design-template.md`、
`docs/03-decisions.md` D2
> 实现语言：C++17（本模块**只有 C++ 接口**，不导出 C ABI）；头文件 `.hpp`，源文件 `.cc`
> 用户接口来源：`astra_logging/README.md`（`ALOGI << "DDS " << ddd;`）

## 1. 定位与边界

**一句话定位**：Astra 全仓库唯一的日志门面——统一级别过滤、统一行格式、可插拔的后端（Sink），
同步默认、可选异步，不依赖任何通信模块。

### 1.1 做什么

1. **档位与过滤**：定义 6 档 `Kind`、名字与档位互转（`to_string` / `parse_kind`），
   以及「记录的 kind >= 有效级别才输出」的过滤语义；有效级别 = logger 自身覆盖值，否则全局默认值
   （默认 `Kind::Trace`，即 0）。
2. **记录模型**：定义 `LogRecord`（时间戳、kind、logger 名、文件/行/函数名、pid/tid、消息），
   时间戳来自 `astra_rcutils_system_time_now`，pid/tid 来自 `astra_rcutils_get_pid/get_tid`。
3. **可插拔后端**：抽象 `Sink`（`write` / `flush`），内置 `ConsoleSink`（TTY 才上色）、
   `FileSink`（按大小滚动、滚动失败不丢日志）、`OstreamSink`（**仅测试**）。
4. **门面与配置**：`initialize/shutdown`（幂等）、`set_default_level/default_level`、
   `get_logger`（同名同实例、注册表加锁、永不被销毁）、`set_sinks/add_sink`、
   `statistics()`（written / dropped）、`set_async` / `flush`。
5. **流式宏**：`ALOGT/ALOGD/ALOGI/ALOGW/ALOGE/ALOGF` 六个（一档一个名字，宏集合就这么多），
   被过滤时**不构造消息、不调用任何 `operator<<`**。这是全树唯一的用户日志接口（没有 printf 族，
   也没有具名变体：具名 logger 是程序化接口 `get_logger(name)` / `LogStream`，见 D24）。

### 1.2 不做什么

1. **不依赖 rmw / rcl / rclcpp，不出现任何通信概念**：没有 context、participant、topic、QoS；
   本模块在链接上只出现 `astra::rcutils`。
2. **不引入第三方日志库**（spdlog / glog / fmt / boost.log）：只用 C++17 标准库与 POSIX `isatty`。
3. **不做日志采集、上传、轮转归档压缩、syslog/journald 后端**：落盘与终端是本期全部后端形态。
4. **不做分布式 trace、不做 trace/span 上下文传播**：跨进程关联不在本模块，也不预留隐式全局 context。
5. **不做运行时配置系统**（不做环境变量/配置文件解析、不支持热更新级别）：配置由调用方通过 API 显式设置。
6. **用户面 vs 程序化面（D24）**：**六个宏是用户面**——用户写日志只用它们。`LogStream`、`Logger`、
   `get_logger()` 是**程序化面**：库内部与桥接（astra_rcl 的 LogSink 桥，每个 DDS 后端一个具名 logger、
   kind 与名字都是运行时值）用它们，应用也可以用它做过滤、按节点调级别或接自定义后端。收敛的是「面向用户的
   宏集合」，不是「宏之外不许有日志接口」：宏只有 6 个，程序化入口没有第二个宏形式的替身。
7. **不做崩溃安全/信号安全的日志**（不保证在 SIGSEGV handler 中可用，不加 `fsync`）；
   `ALOGF` 只是 `Fatal` 级别的普通记录，不 abort。
8. **不接管错误状态**：本模块自身从不设置 `astra_rcutils` 的线程局部错误状态，也不会为了「顺手报错」而清空调用方已有的错误信息（唯一的例外是
   rcutils 自身的时钟读取失败时按它自己的契约写入错误状态）。

### 1.3 与 astra_rcl 的边界（架构要求 8）

- `astra_logging` 的对外接口是 **C++**（命名空间 `astra::logging`，头文件 `.hpp`），**不导出 C ABI**。
- `astra_rcl` 内部就是 C++ 实现、只是导出 C ABI（`extern "C"` + `astra_rcl_*_t`）：
  它的 `.cc` 可以直接 `#include "astra/logging/alog.hpp"` 并使用本模块，**不需要任何桥接层或函数指针表**。
  C ABI 边界只约束 `astra_rcl` 的**导出符号**，不约束它的内部 include。
- 反向不成立：`astra_rmw` 及 DDS 后端**不得**依赖本模块（`docs/03-decisions.md` D2）。它们只使用
  返回码 + 错误状态 + 抽象注入点 `astra::rmw::LogSink`；由 `astra_rcl` 在初始化时把
  `LogSink` 的实现转发到 `astra::logging`（**直接构造 `LogStream(kind, ..., "astra.rcl.rmw.<backend>")`**：
  每个后端一个 logger，可单独调级别；六个宏只覆盖默认 logger 的固定档位）。
  因此**更换日志后端不需要重编 DDS 插件**，这是 D2 的可验证后果。
- `astra_rclcpp` / `astra_parameters` / `astra_components` / `astra_tools` 可直接依赖本模块。

### 1.4 依赖规则

- 允许依赖：C++17 标准库（`<atomic>`、`<mutex>`、`<condition_variable>`、`<thread>`、`<vector>`、
  `<map>`、`<memory>`、`<string>`、`<sstream>`、`<cstdio>`、`<ctime>`）、POSIX（`isatty`）、
  以及**唯一**的 Astra 依赖 `astra_rcutils`。
- 禁止依赖：任何 DDS SDK、`astra_rmw*`、`astra_rcl*`、`astra_typesupport`、`astra_idl`、
  `astra_clock`、`astra_parameters`、`astra_components`、`astra_tools`，以及任何第三方库。

## 2. 依赖

| 依赖                                                           | 用途                                                           |
|--------------------------------------------------------------|--------------------------------------------------------------|
| `astra::rcutils`（`astra/rcutils/time.hpp`）                   | `astra_rcutils_system_time_now`：填充 `LogRecord::stamp_ns`     |
| `astra::rcutils`（`astra/rcutils/process.hpp`）                | `astra_rcutils_get_pid` / `astra_rcutils_get_tid`：填充 pid/tid |
| `astra::rcutils`（`astra/rcutils/types.hpp`）                  | `ASTRA_RCUTILS_RET_OK`（时间读取的成功判据）                            |
| `<atomic>` / `<mutex>` / `<condition_variable>` / `<thread>` | 全局状态标志、sink 列表快照、异步后端线程与有界队列                                 |
| `<cstdio>`（`FILE*`、`fopen`、`fwrite`、`rename`、`remove`）       | `ConsoleSink` / `FileSink` 的落盘实现                             |
| `<ctime>`（`localtime_r`）                                     | 行头时间戳的本地时间拆分                                                 |
| `<sstream>`                                                  | `LogStream` 的消息拼装（仅在被级别放行后分配）                                |
| POSIX `isatty(3)`                                            | `ConsoleSink` 的 TTY 探测（决定是否上色）                               |
| `Threads::Threads`                                           | `std::thread` / `std::mutex` 的运行时支持                          |

依赖方向图：

```text
C++17 标准库 + POSIX(isatty)          astra_rcutils
        \                              /
         \                            /
          +-------> astra_logging <---+          （本模块，叶子之上的第二层）
                          ^
                          |
      astra_clock   astra_rcl   astra_rclcpp   astra_parameters
      astra_components   astra_tools   examples/        （允许依赖本模块）
```

禁止依赖（与 `docs/00-system-architecture.md` §3 对齐）：`astra_rmw`、`astra_rmw_cyclonedds_cpp`、
`astra_rmw_fastrtps_cpp`、`astra_typesupport`、`astra_idl` **不得**依赖本模块（D2 要求后端的日志入口是
`LogSink` 注入点，更换日志后端不得触发 DDS 插件重编）。

`CMakeLists.txt` 的 `PUBLIC_DEPS` 只有 `astra::rcutils`，`PRIVATE_DEPS` 只有 `Threads::Threads`；
`nm -u` 的未定义 `astra_*` 符号只有 `astra_rcutils_system_time_now/get_pid/get_tid` 三个（§8.2 可验证）。

## 3. 对外接口契约

### 3.0 通用约定（对全部头文件生效）

- 6 个公开头文件位于 `astra_logging/include/astra/logging/`，**全部自包含**（`astra_add_header_check` 逐个单独
  编译成 TU，缺 include 即构建失败）。
- 命名空间只有 `astra::logging`；内部实现符号放在 `astra::logging::detail`（源文件私有头
  `include/astra/logging/detail/state.hpp`、
  `include/astra/logging/detail/format.hpp`），**不属于契约**，可随实现调整。
- 类名 `PascalCase`、函数 `snake_case`、成员变量 `snake_case_`、枚举 `kPascalCase`（与 rcutils 一致）。
- **异常**：公开接口不主动抛异常。可能失败的操作（打开文件失败、队列满、未初始化、已 shutdown）一律降级
  并在返回值/计数器中体现，不让异常穿过 `ASTRA_*`。Sink 实现被要求不抛异常（§3.4）。
- **内存**：除 `LogRecord::message` 与 `std::string name` 外无堆所有权转移；Sink 由 `std::shared_ptr` 共享，
  dispatch 持有快照，因此运行中 `set_sinks` 不会悬垂。
- **线程安全总则**：默认「任意线程可调用」。唯一的例外是 §3.6 明示的 `set_async` / `shutdown` 配置窗口：
  它们不得与同模块的 `flush`、另一次 `set_async` 或 `shutdown` 并发调用（可与其他线程的 `ASTRA_*` 并发）。
- **不触碰错误状态**：本模块任何成功/降级路径都不写 `astra_rcutils` 的线程局部错误状态（只有 rcutils 自己的时间读取失败会写它自己的错误状态）。

### 3.1 头文件清单

| 头文件                            | 引入的公开内容                                                                               | 依赖的自包含 include                                                                                  |
|--------------------------------|---------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------|
| `astra/logging/kind.hpp`       | `Kind`、`kKindCount`、`to_string`、`parse_kind`                                          | `<string>`                                                                                      |
| `astra/logging/log_record.hpp` | `LogRecord` 及其 9 个字段                                                                  | `kind.hpp`、`<cstdint>`、`<string>`                                                               |
| `astra/logging/sink.hpp`       | `Sink`、`ConsoleSink`、`FileSink`、`OstreamSink`                                         | `log_record.hpp`、`<cstdio>`、`<cstdint>`、`<mutex>`、`<ostream>`、`<string>`                        |
| `astra/logging/logger.hpp`     | `Logger`                                                                              | `kind.hpp`、`log_record.hpp`、`<atomic>`、`<string>`                                              |
| `astra/logging/logging.hpp`    | `initialize`、`shutdown`、级别/logger/sink/统计/异步/刷新 API、`Statistics`                      | `kind.hpp`、`logger.hpp`、`sink.hpp`、`<cstddef>`、`<cstdint>`、`<memory>`、`<string>`、`<vector>`    |
| `astra/logging/format.hpp`     | `kDefaultFormatPattern`、`Formatter`、`set_format_pattern`/`set_formatter`/`format_record`、三个组件开关 | `log_record.hpp`、`<functional>`、`<string>`                                                     |
| `astra/logging/alog.hpp`       | `kDefaultLoggerName`、`LogStream`、`ALOGT..ALOGF`（**仅此六个**）、内部宏 `ASTRA_ALOG_STREAM_` | `kind.hpp`、`logger.hpp`、`<memory>`、`<sstream>`                                                |

### 3.2 `kind.hpp`

```cpp
enum class Kind { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4, Fatal = 5 };
constexpr int kKindCount = 6;
```

- 不变量：枚举的**数值顺序即过滤顺序**（越大越关键），且数值本身是契约（0 = Trace 是默认级别）；
  `kKindCount` 等于枚举项数，是「合法值」的开区间上界，单测断言 `kKindCount - 1 == (int)Kind::Fatal`。
- `const char* to_string(Kind)`：返回 `"TRACE"/"DEBUG"/"INFO"/"WARN"/"ERROR"/"FATAL"` 的静态字符串；
  越界值返回 `"UNKNOWN"`。**总函数、永不返回 null、不分配**（可被热路径调用）。
- `bool parse_kind(const std::string&, Kind*)`：
    - 前置：大小写不敏感地等于某个规范名（不做 trim，不接受 `"WARNING"`）。
    - 后置：成功时写 `*kind` 并返回 true；失败（含 `kind == nullptr`）返回 false 且**不写** `*kind`。
    - 错误路径：无异常、无错误状态；往返性由单测锁定（`to_string` → `parse_kind` 必须回到原值）。
- 命名：枚举名是 `Kind`，行里对应的组件名是 **Level**（展示名 `[INFO]`），二者指同一件事的两面。

### 3.3 `log_record.hpp`

```cpp
struct LogRecord {
  int64_t stamp_ns = 0;              // CLOCK_REALTIME 纳秒；0 表示「无时间戳」
  Kind kind = Kind::Trace;           // 默认值就是零值，与默认级别一致
  const char* logger_name = "";      // 指向 Logger 内部名字，进程生命周期内有效（logger 永不销毁）
  const char* file = "";             // 通常为 __FILE__；sink 渲染其 basename
  const char* function = "";         // 通常为 __builtin_FUNCTION()
  int line = 0;
  int32_t thread_id = 0;             // astra_rcutils_get_tid()
  int32_t process_id = 0;            // astra_rcutils_get_pid()
  std::string message;               // 唯一由记录拥有的数据
};
```

- 不变量：`logger_name` / `file` / `function` 指向**不会被本模块释放**的存储（`Logger::name()` 的 `c_str()`
  与字符串字面量），
  因此 `LogRecord` 可安全拷贝、可跨线程传递；`message` 是值语义。
- 由 `ASTRA_*` 自动填充时：`stamp_ns` 来自 `astra_rcutils_system_time_now`（失败时留 0，不报错），
  pid/tid 来自 rcutils，`file/line/function` 为宏展开处的 `__FILE__/__LINE__/__builtin_FUNCTION()`。
- 手工构造记录（如 `LogSink` 桥接）时调用方负责按上表填写；未填字段不导致崩溃。
- **ProgressName 不是记录字段**：它是进程级状态（进程名），由 `format_record` 在渲染时读取。
  这样「同一进程的每一行都一致」是结构性的，而不是靠每个生产者自觉填同一个值；代价是
  `LogRecord` 保持 9 个字段不变（自定义 formatter 需要名字时自己取）。

### 3.4 `sink.hpp`

```cpp
class Sink {
 public:
  virtual ~Sink();                                  // out-of-line，保证 vtable 只有一份
  virtual void write(const LogRecord& record) = 0;   // 必须线程安全、不得抛异常、不得回调日志
  virtual void flush() {}                            // 默认空实现
};
```

- `write` 的前置条件：`record` 在调用期间有效。后置条件：记录已「消费」（落盘/入流/计数）。
  实现**必须**自行串行化内部状态：同步模式下多线程直接调用同一 Sink，异步模式下由后端线程调用。
- 禁止在 Sink 内再打日志（自递归）；本模块不检测该误用（文档约束）。

**ConsoleSink**

```cpp
explicit ConsoleSink(std::FILE* stream = stderr, bool color = true);
void write(const LogRecord&) override;
void flush() override;          // fflush(stream_)
bool color_enabled() const;     // 当前是否真的上色
```

- 构造时做一次 `isatty(fileno(stream))` 探测：`color == true` **且**是 TTY 才上色；非 TTY 一律无色
  （重定向到文件/管道的日志必须是可解析的纯文本）。`stream == nullptr` 视为 `stderr`。
- `write` 每条记录只调用一次 `fwrite`（glibc 对该调用持 `FILE` 锁），因此并发下不会把两行交错。
- 颜色只包住 `[LEVEL]` 字段（`\033[3Xm[LEVEL]\033[0m`），其它字段不带转义序列。

**FileSink**

```cpp
FileSink(std::string path, size_t max_bytes, size_t max_files);
~FileSink() override;                 // flush + fclose
void write(const LogRecord&) override;
void flush() override;                // fflush
const std::string& path() const;      // 构造参数原样（非滚动文件名）
bool is_open() const;                 // 当前是否持有可写文件
uint64_t rotation_failures() const;   // 滚动失败次数（退化继续写的次数）
```

- 构造：以 `"a"` 打开 `path`，并用 `fseek/ftell` 恢复已有大小（重启后继续累积）。父目录不存在时
  `is_open() == false`，后续 `write` 尝试重新打开；仍失败则**丢弃**该记录（无目标可写，不计入滚动失败）。
- 滚动触发条件：`max_bytes > 0 && current_bytes > 0 && current_bytes + line.size() > max_bytes`。
  即「写这一行会超限」时先滚动；单行本身超限时仍完整写入（保证行长不被截断）。
- 滚动算法（§4.3）：删 `path.<max_files>` → `path.<i>` 依次后移 → `path` → `path.1` → 用新文件顶替。
  `max_bytes == 0` 关闭滚动；`max_files == 0` 视为 1。
- **滚动失败不得丢日志**：任一 rename 失败即放弃本次滚动，旧文件描述符保持可用（Linux 上 rename 不影响
  已打开的 `FILE*`），记录继续写入当前文件，`rotation_failures()` 自增。若新文件打开失败，
  会把刚重命名的文件**回滚**成 `path` 再继续追加。
- 线程安全：单个 `FileSink` 内部互斥（`write/flush/is_open/rotation_failures` 都可并发）。
- 已知边界：滚动时若进程被 kill，最多丢失未 flush 的 stdio 缓冲（不做 `fsync`，见 §1.2）。

**OstreamSink**

```cpp
explicit OstreamSink(std::ostream& stream);
void write(const LogRecord&) override;   // 写入规范行（不持全局锁）
void flush() override;                   // stream_.flush()
```

- **仅供测试使用**：用于断言「写了什么」，不作为生产后端。流不归本类所有、生命周期须长于 Sink；
  `std::ostream` 本身没有线程安全契约（本类只串行化自己的调用，无法阻止别处直接写同一个流）。

### 3.5 `logger.hpp`

```cpp
class Logger {
 public:
  const char* name() const;                 // 进程生命周期内有效，非空
  void set_level(Kind);                     // 覆盖本 logger 的有效级别，越界值被夹到 [Trace,Fatal]
  Kind level() const;                       // 覆盖值，否则当前全局默认值
  bool should_log(Kind) const;              // (int)kind >= (int)level()
  void log(const LogRecord&) const;         // 先按同一过滤器判断，通过才交给 sinks
 private:
  explicit Logger(std::string name);        // 仅注册表可构造
};
```

- 不变量：**同名同实例**、**永不销毁**（注册表持有到进程结束），因此 `Logger&` / `Logger::name()` 稳定，
  `LogRecord::logger_name` 可长期引用。
- `level()` 每次调用现算：未覆盖的 logger 会即时反映之后 `set_default_level` 的变化（不缓存、不失效）。
- 过滤语义（唯一权威定义）：**记录的 kind >= 有效级别才输出**；默认级别 `Kind::Trace`（0），因此默认
  **六档全部输出**。`should_log` 与 `log` 使用同一判据，二者不会给出不同结论。
- 线程安全：全部成员可并发调用（名字不可变、级别是单个 `std::atomic<int>`）。
- 构造器私有：用户只能通过 `logging.hpp` 的 `get_logger` 获取实例（避免出现「未注册的 logger」）。

### 3.6 `logging.hpp`

```cpp
void initialize();
void shutdown();
void set_default_level(Kind);
Kind default_level();
Logger& get_logger(const std::string& name);
void set_sinks(std::vector<std::shared_ptr<Sink>> sinks);
void add_sink(std::shared_ptr<Sink> sink);
struct Statistics { uint64_t written = 0; uint64_t dropped = 0; };
Statistics statistics();
void set_async(bool enabled, size_t queue_capacity = 8192);
void flush();
```

- `initialize()`：打开日志开关（`enabled = true`），幂等、可在 `shutdown()` 之后再次调用。
  它**不**清空应用已配置的 sink 列表与 per-logger 级别；若 sink 列表为空则恢复「自动 console」兜底。
  **默认级别在这里落实**：应用没调用过 `set_default_level` 时把全局默认设为 `Kind::Trace`（0）；
  调用过则原样保留（一个显式配置不会被初始化覆盖）。
- `shutdown()`：`enabled = false`（此后所有记录被丢弃，不再触碰 sink）→ 停止并 join 后端线程（排空队列）→
  对所有 sink `flush` → 清空 sink 列表并把兜底恢复为「自动 console」。**幂等**，且无需先 `initialize`。
- **未 initialize 时可用**：进程级状态是函数内静态单例、常量初始化，没有 C++ 初始化顺序依赖；
  未调用 `initialize` 的第一次日志会退化为「默认 ConsoleSink(stderr) + 默认级别 Trace」，不崩溃、不空指针。
- `set_default_level` / `default_level`：全局默认级别，初始 `Kind::Trace`（0）；只影响未覆盖的 logger。
- `get_logger(name)`：注册表（`std::map` + `std::mutex`）内查找或创建；空名字合法（返回名为 `""` 的 logger）。
- `set_sinks` / `add_sink`：整体替换 / 追加；`nullptr` 条目被忽略。**显式配置后不再自动加 console**；
  显式设为空列表就保持为空（不再兜底）。
- `Statistics`：`written` = 真正到达 sink 的记录数（同步写 + 异步排空 + WARN 及以上降级同步写都计入）；
  `dropped` = 因异步队列满且低于 `Warn` 被丢弃的记录数。`shutdown` **不**清零（便于进程级统计）。
- `set_async(enabled, queue_capacity = 8192)`：默认同步。异步时有界环形缓冲（容量 `queue_capacity`，
  0 夹到 1）由单后端线程消费；切换模式会先排空并 join 旧线程。**配置窗口约束**：`set_async` 与 `shutdown`
  不得与 `flush` / 另一次 `set_async` / `shutdown` 并发（可与任意线程的日志调用并发）。
- `flush()`：同步模式下对每个 sink 调 `flush`；异步模式下**阻塞**到「调用前已入队的记录全部写完」
  且各 sink 已 `flush`。并发调用 `flush` 允许共享一次排空。

### 3.7 `alog.hpp`

```cpp
inline constexpr const char* kDefaultLoggerName = "astra";

class LogStream {
 public:
  LogStream(Kind kind, const char* file, int line, const char* function,
            const char* logger_name = kDefaultLoggerName);   // 名字是程序化入口，宏不传
  ~LogStream();                                   // 组装 LogRecord 并分发
  LogStream(const LogStream&) = delete;
  LogStream& operator=(const LogStream&) = delete;
  template <typename T> LogStream& operator<<(const T& value);
};

#define ALOGT   ASTRA_ALOG_STREAM_(astra::logging::Kind::Trace)
#define ALOGD   ... Debug ...
#define ALOGI   ... Info ...
#define ALOGW   ... Warn ...
#define ALOGE   ... Error ...
#define ALOGF   ... Fatal ...
// ASTRA_ALOG_STREAM_ 展开为 LogStream(kind, __FILE__, __LINE__, __builtin_FUNCTION())
```

- 用法：`ALOGI << "DDS " << ddd;`。**只有这六个宏**：没有具名变体，也没有 printf 族（D24）。
  具名 logger 走程序化路径 —— `get_logger(name)` 拿 `Logger&`，或直接构造 `LogStream`
  传入名字（astra_rcl 的 `LogSink` 桥就是后者）—— 名字与级别用于过滤/API，不进日志行。
- 宏展开为**一个 prvalue 临时 `LogStream`**（含 kind/file/line/function/logger 名）：
    - 构造函数里先做级别过滤，**被过滤时 `active_ == false`，`operator<<` 直接 return `*this`**：
      不会分配 `ostringstream`、不会把任何参数写进流、**不会调用用户类型的 `operator<<`**（单测用计数类型证明）；
    - 析构（整条表达式结束时）才组装 `LogRecord` 并调 `Logger::log`。
- 宏是**表达式**而非语句块：`if (x) ALOGI << "a"; else ALOGW << "b";` 合法（无悬垂 else、无需花括号）。
- 线程安全：每个语句一个独立临时对象，不跨线程共享；任意线程并发 `ALOG*` 安全。
- `shutdown()` 之后再 `ALOG*`：`Logger::log` → `dispatch` 首行检查 `enabled` 后返回，**丢弃**记录，
  不触碰已清空的 sink 列表（无 use-after-free）。
- 内部宏 `ASTRA_ALOG_STREAM_` 是实现细节（文档化但不建议直接使用）；宏名带 `ASTRA_` 前缀避免与用户宏冲突。

### 3.8 公开符号清单（与 §8 的 `nm` 输出逐一对应）

`kind.hpp`：`to_string`、`parse_kind`（+ 枚举 `Kind`、常量 `kKindCount`）。
`log_record.hpp`：结构体 `LogRecord`（无函数）。
`format.hpp`：`set_format_pattern`、`set_formatter`、`format_pattern`、`set_progress_name_enabled`、
`progress_name_enabled`、`set_file_context_enabled`、`file_context_enabled`、`set_function_name_enabled`、
`function_name_enabled`、`format_record`。
`sink.hpp`：`Sink::~Sink`；`ConsoleSink::ConsoleSink/write/flush/color_enabled`；
`FileSink::FileSink/~FileSink/write/flush/path/is_open/rotation_failures`；
`OstreamSink::OstreamSink/write/flush`。
`logger.hpp`：`Logger::Logger`（私有）、`Logger::name/set_level/level/should_log/log`。
`logging.hpp`：`initialize`、`shutdown`、`set_default_level`、`default_level`、`get_logger`、
`set_sinks`、`add_sink`、`statistics`、`set_async`、`flush`（+ 结构体 `Statistics`）。
`alog.hpp`：`LogStream::LogStream/~LogStream`、模板 `LogStream::operator<<`（头内联，无导出符号）、
常量 `kDefaultLoggerName`、6 个档位宏（且仅此 6 个：CTest `astra_logging.macro_family` 守着）。
内部（`detail::`，非契约）：`LoggerRegistry::instance/get_or_create`、`effective_default_level`、
`dispatch`、`format_timestamp`、`kind_ansi_color`、`source_basename`，以及 `FileSink` 的三个私有方法
`open_path_locked/shift_rotated_files_locked/rotate_locked`。

> 符号计数说明：构造函数与析构函数会为 ABI 生成多个变体（`C1`/`C2`、`D0`/`D1`/`D2`），因此
> `nm` 里 45 个不同的 `astra::logging` 名字对应本文的 35 个公开声明（含私有构造/析构）+ 9 个内部声明；
> 模板 `LogStream::operator<<` 与 `inline` 常量不产生强符号（弱符号，归档成员中不出现）。

## 4. 内部结构

### 4.1 文件划分

| 文件                                            | 职责                                                                       |
|-----------------------------------------------|--------------------------------------------------------------------------|
| `src/kind.cc`                                 | 档位名互转（`to_string` / 大小写不敏感 `parse_kind`）                               |
| `include/astra/logging/format.hpp` + `src/format.cc` | 公开的**可配置行格式**：pattern 解析（7 个占位符）、三个组件开关（ProgressName 默认开）、进程名缓存、时间戳硬性、格式化函数接管、线程安全切换 |
| `include/astra/logging/detail/format.hpp` | **内部**：时间戳/占位符渲染的辅助（`format_timestamp`、`source_basename`、ANSI 颜色表） |
| `src/sink.cc`                                 | `Sink::~Sink`、`ConsoleSink`、`FileSink`（含滚动与失败退化）、`OstreamSink`           |
| `src/logger.cc`                               | `Logger` 的 5 个成员（级别现算、过滤、转发到 `detail::dispatch`）                         |
| `src/logging.cc`                              | 进程级 `State`（单例）、注册表、同步/异步分发、统计、`initialize/shutdown/set_async/flush`     |
| `include/astra/logging/detail/state.hpp`      | **内部**：`detail::LoggerRegistry`、`effective_default_level`、`dispatch` 的声明 |
| `src/alog.cc`                                 | `LogStream` 构造（过滤）/析构（组装记录）                                              |
| `include/astra/logging/*.hpp`                 | 6 个公开头（§3.1）                                                             |
| `test/*.cc`、`test/test_util.hpp`              | 8 个 gtest 可执行文件 + 测试辅助（捕获 sink、阻塞 sink、计数类型、临时目录）                        |

### 4.2 关键数据结构

```cpp
// src/logging.cc（匿名命名空间，进程内唯一一份，永不销毁）
struct State {
  std::atomic<bool> enabled{true};                              // shutdown 后为 false
  std::atomic<int>  default_level{(int)Kind::Trace};           // 全局默认级别（0）
  std::atomic<bool> default_level_explicit{false};              // 应用显式设过级别（initialize 不再覆盖）
  std::mutex sinks_mutex;                                       // 保护下面两项
  std::vector<std::shared_ptr<Sink>> sinks;                      // 交付顺序 == 向量顺序
  bool auto_console{true};                                      // 空列表时是否装默认 ConsoleSink
  std::atomic<uint64_t> written{0}, dropped{0};                 // 统计（relaxed）
  std::atomic<bool> async{false};                               // 是否有后端线程消费队列
  std::mutex async_mutex;                                        // 保护下面全部字段与 ring 槽位
  std::condition_variable not_empty, drained;
  std::vector<LogRecord> ring;                                  // 预分配的有界环形缓冲
  size_t ring_capacity{0}, ring_head{0}, ring_count{0};
  bool stop{false}, flush_requested{false}, flush_done{true};
  std::thread worker;                                            // 单后端线程
};
```

- `Logger` 自身只有 `std::string name_` + `std::atomic<int> level_override_`（`-1` 表示继承默认）。
- 注册表 `LoggerRegistry`：`std::mutex` + `std::map<std::string, std::unique_ptr<Logger>>`
  （节点式容器 + 堆对象 ⇒ `Logger*` 地址稳定；`Logger` 构造函数私有，只能由 `new Logger(name)`
  在 friend 成员函数内调用）。
- `FileSink`：`std::mutex`（`mutable`）+ `FILE*` + `current_bytes_`（当前文件字节数，打开时用
  `fseek/ftell` 恢复）+ `rotation_failures_`。

### 4.3 关键算法

**分发（同步路径，不长时间持锁）**

```text
dispatch(record):
  if (!enabled) return                                  // shutdown 后丢弃
  if (async):
      if enqueue(record) return                        // 由后端线程写并计数
      if (!enabled) return
      if (record.kind < Kind::Warn) { dropped++; return }  // 队列满：低档位丢弃并计数
      // WARN 及以上：落到下面的同步写
  sinks = snapshot()                                    // 锁内只做一次 vector 拷贝
  for sink in sinks: sink->write(record)                 // 锁外调用 sink
  written++
```

**异步后端（单线程，FIFO）**

```text
worker_loop:
  loop:
    lock:
      wait(ring_count > 0 || stop || flush_requested)
      if ring_count > 0:  取队头记录（移动 + 清槽），解锁 → 写 sink → written++ → 继续
      elif flush_requested: 解锁 → 对 sinks flush → lock → flush_done = true、notify drained
      else: return                                     // stop 且队列已空
```

`flush()`（异步）：`lock → flush_done = false → flush_requested = true → notify → wait(flush_done)`。
因为后端线程**只有在队列为空时**才会看到 `flush_requested`，返回时「调用前入队的记录」必已全部写完。

**FileSink 滚动**

```text
write(record):
  line = format(record)
  lock:
    if (!file_ && !open(path,"a")) return               // 无任何目标：丢弃
    if (max_bytes>0 && current_bytes>0 && current_bytes+line.size()>max_bytes):
        if (!rotate()) rotation_failures_++             // 失败：继续写当前文件
    fwrite(line); current_bytes += written

rotate():
  remove(path.max_files)
  for i = max_files-1 .. 1: rename_if_exists(path.i, path.(i+1))   // ENOENT 视为成功
  rename(path, path.1)                                               // 失败 → return false（旧 fd 仍可用）
  fresh = fopen(path, "w")                                           // 失败 → 把 path.1 改回 path 后 return false
  flush+close 旧 FILE*; file_ = fresh; current_bytes = 0
```

**行格式（三个 sink 共用公开的 `astra::logging::format_record`，默认 pattern 见 `format.hpp`）**

```text
YYYY-mm-dd hh:mm:ss.sss [LEVEL] [PROGRESS_NAME] message   (默认 pattern = "{time} [{level}] [{progress_name}] {message}")
YYYY-mm-dd hh:mm:ss.sss [LEVEL] [PROGRESS_NAME] message [file:line] [function]   (File Context / Function Name 打开后依次追加)
YYYY-mm-dd hh:mm:ss.sss [LEVEL] message                  (set_progress_name_enabled(false) 之后)
```

- 组件表（D24）：

  | Component     | Optional | Default  |
  |---------------|----------|----------|
  | Timestamp     | NO       | ENABLED  |
  | ProgressName  | YES      | ENABLED  |
  | Level         | NO       | ENABLED  |
  | Message       | NO       | ENABLED  |
  | File Context  | YES      | DISABLED |
  | Function Name | YES      | DISABLED |

- 组件契约：Timestamp / Level / Message **不可关闭**；ProgressName 与 File Context / Function Name 是
  **独立开关**，前者默认打开、后两者默认关闭；logger 名不是组件，只作程序化句柄（`Logger::name()`）。
- ProgressName 的值是**进程名**：启动时算一次并缓存（优先 `program_invocation_short_name`，即
  `argv[0]` 的 basename；其次 `/proc/self/exe` 的 basename；兜底 `"astra"`），`initialize()` 会触发这次解析。
  同一进程的每行一致，且每行没有 `/proc` 读开销。关掉后该占位符连同它所在的 `[...]` 一起消失
  （不会留下 `[]` 或双空格）；自定义 formatter 接管整行，不受此开关影响。
- 时间戳由 `stamp_ns` 经 `localtime_r` 拆成本地时间，按 ISO 8601 本地时间渲染，小数部分固定 **3 位毫秒**。
- 时间戳硬性有两层：`set_format_pattern` 拒绝（抛 `std::invalid_argument`）不含 `{time}` 的 pattern，
  且**不改变**当前格式；`set_formatter` 的返回值不由我们拼，所以 `format_record` 在渲染后检查：
  不以本记录时间戳开头就补 `"<时间戳> "` 在最前。
- `{file}` 只渲染 basename（`/a/b/c.cc` → `c.cc`），空/null 渲染成 `unknown`；`{line}` 直出；
  `{function}` 空/null 渲染成 `unknown`。
- 可选组件与占位符不重复：pattern 里已经出现 `{file}`/`{line}` 时不再追加 File Context，
  出现 `{function}` 时不再追加 Function Name。
- 占位符集合 == 组件集合 + `{file}`/`{line}`/`{function}`：
  `{time}` `{level}` `{progress_name}` `{message}` `{file}` `{line}` `{function}`（共 7 个）。
  `{logger}` 已随 D24 删除（logger 名不是组件）；旧 pattern 会在 `set_format_pattern` 处收到
  点名 `{logger}` 的 `std::invalid_argument`，不会静默降级。
- 换行由 sink 追加：`format_record()` 返回**不含** `\n` 的一行，方便 `set_formatter` 的自定义实现。
- `color == true` 时只把 `[LEVEL]` 包进 ANSI 前导序列与 `\033[0m`；其余字节与无色版本完全相同。

### 4.4 生命周期与状态机

```text
（进程启动，State 常量初始化：enabled=true, default_level=Trace, auto_console=true, async=false）
        │
        │ 任意日志调用（未 initialize 也合法）
        ▼
   [可用：兜底 console + Trace] ──initialize()──> [可用：保留已有 sinks/级别]
        │                                              │
        │ shutdown()                                   │ shutdown()
        ▼                                              ▼
   [关闭：enabled=false，sink 清空，兜底复位，异步线程已 join]
        │
        └──initialize()/任意 ASTRA_*（丢弃）──> 回到 [可用]
```

- `set_async(true)`：`stop_worker` → 重建 ring（容量 = `queue_capacity`）→ 置 `async = true` → 起线程；`set_async(false)`：
  `stop_worker`。
- `stop_worker`：`async=false` → 置 `stop` → `notify_all` → `join`（线程会先排空队列再退出）→ 清 ring。
  先置 `async=false` 保证后续 `dispatch` 不再入队（已读过 `async` 的线程会在 `enqueue` 里看到 `stop` 而失败，
  随后走同步写），因此不会出现「记录进队列但无人消费」的悬挂记录。

### 4.5 静态析构顺序问题与规避（必读）

**问题**：本模块的状态是进程级单例，而 `ASTRA_*` 可能出现在任意静态对象的析构函数里。若把
`State` / `LoggerRegistry` 做成普通静态对象（或 `std::shared_ptr` 静态），会出现两类未定义行为：
(a) 本模块的静态对象先于调用方静态对象析构，析构期间打日志访问已销毁的 mutex/vector → UAF；
(b) `State` 里持有 `std::thread`，若进程退出时该线程仍 joinable，`std::thread` 析构会调用 `std::terminate()`。

**规避（两道，均已实现）**：

1. **状态永不销毁**：`State` 与 `LoggerRegistry` 都用「函数内静态指针 + `new`」创建
   （`static State* instance = new State();`）。C++11 保证该指针的初始化线程安全，而对象本身**不注册析构**，
   于是不存在「析构顺序」问题：任何静态析构函数里的日志调用都能找到活着的状态与活的 logger 名字。
   代价是有意泄漏一份进程级状态（几个 mutex/vector 与日志队列），对进程生命周期而言可接受，单测与
   `valgrind`/ASan 的 leak 检查需把这条计入预期（见 §7.3）。
2. **shutdown 后置空 sink 列表**：`shutdown()` 关闭开关后清空 `sinks`（`shared_ptr` 引用计数归零 → sink 析构）
   并把兜底复位。即便之后（含静态析构期）仍有 `ASTRA_*`，`dispatch` 在 `enabled == false` 处直接返回，
   不会访问已清空的容器。
   `Logger` 本身永不销毁（注册表持有），所以 `LogRecord::logger_name` 与 `Logger&` 在静态析构期仍有效。

**推论（契约）**：`logger` 名称指针与 `Logger&` 在进程整个生命周期（含静态析构期）有效；
`sink` 的生命周期由 `shared_ptr` 决定，`shutdown()` 是唯一会批量释放 sink 的入口。

## 5. 失败与边界

| 场景                                               | 处理方式                                                                                                           |
|--------------------------------------------------|----------------------------------------------------------------------------------------------------------------|
| 内存分配失败（`ostringstream`、`vector`、`shared_ptr`）    | 标准库抛出 `std::bad_alloc`；本模块不捕获、不做「吞异常继续跑」。`ASTRA_*` 在极端内存耗尽下可能抛 `bad_alloc`，这是与标准容器一致的行为，文档明示；运行时热路径的其它失败一律降级而非抛出 |
| `FileSink` 父目录不存在 / 无权限                          | 构造后 `is_open() == false`；`write` 每次尝试重开，仍失败则丢弃该记录（无目标），`rotation_failures()` 不变                                |
| 滚动失败（rename 失败、新文件无法创建）                          | 放弃本次滚动，回滚已改名的文件（如可能），继续写当前文件，`rotation_failures()++`；**不丢记录**                                                  |
| 异步队列满                                            | 低于 `Warn`：丢弃并 `dropped++`；`Warn` 及以上：退化为同步写（不丢）                                                              |
| 未 `initialize`                                   | 退化为默认 console + `Info`，不崩溃、不空指针                                                                               |
| `initialize` 重复调用 / `shutdown` 重复调用              | 幂等：只翻转开关、必要时恢复兜底；不清空用户配置（`initialize`）/ 稳定地重复清空（`shutdown`）                                                    |
| `shutdown` 之后记日志                                 | `dispatch` 首行丢弃，`written/dropped` 都不变；`Logger&` 仍有效（永不销毁）                                                      |
| `set_sinks({})` 后又记日志                            | 保持空列表（不偷偷加 console）；记录计入 `written` 但无 sink 收到                                                                  |
| `add_sink(nullptr)` / `set_sinks` 含 `nullptr` 元素 | `add_sink(nullptr)` 直接忽略；`set_sinks` 会保留该条目，`dispatch` 侧跳过空指针，不崩溃                                              |
| `queue_capacity == 0`                            | 夹到 1（仍是有界队列，队列满时按上面的丢弃/降级规则处理）                                                                                 |
| `set_async` / `shutdown` 与 `flush` 并发            | **不支持**（§3.6 显式声明）；内部不会死锁，但语义未定义（例如 flush 可能等待一次被取消的请求）                                                        |
| `Kind` 越界值（强转）                                  | `to_string` → `"UNKNOWN"`；`Logger::set_level` 夹到 `[Trace,Fatal]`；过滤器按数值比较，不产生 UB                             |
| `parse_kind` 传入 `nullptr`                        | 返回 `false`，不解引用                                                                                                |
| pattern 缺 `{time}`                                 | `set_format_pattern` 抛 `std::invalid_argument`（消息说明时间戳不可关闭），当前格式不变                                       |
| pattern 里有 `{logger}`（D24 已删除）                   | 同上：抛异常并列出 7 个可用占位符，当前格式不变                                                            |
| ProgressName 关掉但 pattern 仍写 `{progress_name}`        | 占位符与它所在的 `[...]` 一起不渲染（不留 `[]`/双空格）；pattern 本身不变                                    |
| `set_formatter` 返回不带时间戳的行                      | 渲染时补 `"<时间戳> "` 在最前，其余字节保持调用方返回内容                                                                         |
| `ConsoleSink` 传入 `nullptr` 流                     | 视为 `stderr`                                                                                                    |
| 资源泄漏                                             | 唯一有意的泄漏是 §4.5 的进程级状态；其余（文件句柄、线程）都由析构函数/`shutdown` 释放                                                           |

清理顺序（`shutdown`）：关开关 → 停并 join 后端线程（排空）→ `flush` 各 sink → 清空 sink 列表 → 复位兜底。
先关开关再动 sink，保证没有线程在「读 sink 列表」与「析构 sink」之间竞争。

## 6. 扩展点

| 扩展                     | 改动位置                                              | 不允许改动                                                    |
|------------------------|---------------------------------------------------|----------------------------------------------------------|
| 新增日志后端（syslog、网络、内存缓冲） | 新建 `Sink` 子类并 `add_sink`/`set_sinks`              | 宏接口、`LogRecord`、分发路径                                     |
| 新增行格式（JSON 等）          | 新建自带格式化的 `Sink`                                   | `detail::format_log_record` 的既有语义（ConsoleSink 的行格式由单测锁定） |
| 新增档位                   | `kind.hpp/.cc` 追加枚举项与名字，同步更新 `kKindCount` | 既有档位的数值（顺序即过滤顺序，属于契约）                                    |
| 新增前缀/上下文（模块名、线程名）      | 写进 pattern（`{function}`/`{file}`）或自定义 `Sink`/`Formatter` | `LogRecord` 字段顺序与既有字段语义；6 个宏的名字                                  |
| 异步实现细节（批量写、多消费者）       | `src/logging.cc` 内部                               | `set_async`/`flush` 的对外语义与 `Statistics` 语义               |

不变量（必须一直成立）：**新增 `Sink` 实现不需要修改本模块任何既有文件**——`Sink` 是唯一后端扩展点；
`ConsoleSink`/`FileSink`/`OstreamSink` 与第三方 Sink 走完全同一条分发路径（`Sink::write` 虚调用）。
这条不变量由 §7.2 的「第三方 Sink 契约测试」守住：测试里自定义的 `CapturingSink` 就是一个不修改本模块、
只依赖 `Sink` 的后端实现。

## 7. 测试策略

### 7.1 单元测试（gtest，`astra_logging/test/`，CTest 名 `astra_logging.<name>`）

| 可执行文件 / CTest 名                               | 用例                                                      | 断言的不变量                                                             |
|-----------------------------------------------|---------------------------------------------------------|--------------------------------------------------------------------|
| `test_kind.cc` / `astra_logging.kind`       | `ToStringCoversEveryLevel`                              | 6 个规范名 + 越界值 → `"UNKNOWN"`                                         |
|                                               | `KindCountMatchesEnumeration`                           | `kKindCount == 6`、`Fatal == count-1`                               |
|                                               | `ParseRoundtrip`                                        | 6 档 `to_string → parse_kind` 回到原值（含全小写）                            |
|                                               | `ParseRejectsUnknownTextAndLeavesTargetUntouched`       | `""`/`"WARNING"`/`"verbose"`/`" INFO"` → false 且不改写目标              |
|                                               | `ParseRejectsNullTarget` / `LevelOrderIsMonotonic`      | 空指针不崩；档位数值严格递增                                                     |
| `test_format.cc` / `astra_logging.format`   | `DefaultLineIsTimestampLevelProgressNameAndMessage`     | 默认行 = 时间戳 + `[INFO] [<进程名>] hello`；无 file/function/logger 名 |
|                                               | `TimestampKeepsMillisecondPrecision`                    | 小数固定 3 位（`123456789 ns` → `.123`），第 4 个字符是空格                     |
|                                               | `FileContextIsAnOptionalComponent` / `FunctionNameIsAnOptionalComponent` | 默认关闭；打开后行尾分别为 `[unit.cc:42]` / `[unit_function]`；两者互不影响     |
|                                               | `BothOptionalComponentsAreIndependentAndOrdered`        | 同时打开：`... both [unit.cc:42] [unit_function]`（先 File 后 Function）       |
|                                               | `PatternWithoutTimeIsRejectedBecauseTheTimestampCannotBeDisabled` | 抛 `std::invalid_argument`，消息含「timestamp cannot be disabled」与 `{time}`；pattern 不变 |
|                                               | `ProgressNameIsEnabledByDefaultAndCanBeTurnedOff`      | 默认行含 `[<进程名>]`；关掉后整段消失（无空方括号、无双空格）                     |
|                                               | `ProgressNameIsTheSameForEveryLineOfTheProcess`        | 两条不同档位的行取出的进程名完全相同（一进程一个值）                                |
|                                               | `ProgressNameCoexistsWithEveryOtherPlaceholder`        | 7 个占位符同排时各就各位；pattern 已放的组件不重复追加                            |
|                                               | `LoggerNameIsNotAPlaceholderAnyMore` / `PatternPlaceholdersCoverFileLineAndFunction` | `{logger}` 按未知占位符抛异常且点名 `{progress_name}`；pattern 已放 file/line/function 时不重复 |
|                                               | `EmptyPatternRestoresTheDefaultAndKeepsTheTimestamp`     | 空串恢复默认，时间戳与进程名都在、logger 名不在                                     |
|                                               | `FormatterCallbackOverridesThePatternAndCanBeCleared` / `FormatterThatAlreadyStartsWithTheTimestampIsLeftAlone` | 自定义渲染器接管整行；缺时间戳时补在最前，已有则原样保留                    |
|                                               | `UnknownPlaceholderThrowsAndKeepsThePreviousPattern` / `UnterminatedPlaceholderThrows` / `DoubleBracesAreLiteralBraces` | 配置错误抛异常且不改现状；`{{`/`}}` 输出字面量花括号                 |
|                                               | `ColorOnlyWrapsTheLevelField` / `ChangingThePatternWhileLoggingIsSafe` | 只给 `[LEVEL]` 上色；边打日志边改 pattern 不崩、不空洞                      |
| `test_defaults.cc` / `astra_logging.defaults` | `UninitializedLoggingUsesConsoleAndTrace`               | **未 initialize**：级别 `Trace`、六档全输出；`ALOGT` 与 `ALOGI` 各使 `written+1` |
|                                               | `ShutdownWithoutInitializeIsSafe`                       | 未 init 先 shutdown 不崩；之后日志被丢弃（计数不变）                                 |
|                                               | `InitializeArmsTheDefaultPathAndKeepsTrace`             | 重复 initialize 幂等，默认级别仍是 `Trace`，`ALOGT` 仍到达默认 console            |
|                                               | `InitializeKeepsAnExplicitlyConfiguredDefaultLevel`     | 显式设过 `Warn` 后 initialize 不覆盖：`ALOGT` 被过滤、`ALOGW` 写出                |
| `test_sink.cc` / `astra_logging.sink`         | `ConsoleSinkOnNonTtyHasNoColor`                         | 非 TTY：`color_enabled()==false`、输出无 `\033[`                         |
|                                               | `ConsoleSinkRendersTheCanonicalLine`                    | 正则匹配 `时间戳 [ERROR] 消息`（logger 名与 file/function 都不在默认行里）            |
|                                               | `FormatterColorizesOnlyTheLevelField`                   | 上色只多出 `\033[33mWARN\033[0m` 的字节                                   |
|                                               | `FormatterFallsBackOnMissingFields`                     | 默认构造的记录 → `[TRACE]`；开组件后缺字段渲染成 `unknown:0`/`unknown`，不崩      |
|                                               | `OstreamSinkWritesTheCanonicalLine`                     | 测试用 sink 写出同一格式（` [INFO] to stream\n`，无 logger 段）                  |
|                                               | `FileSinkWritesEveryRecord`                             | 5 条 → 5 行；`max_bytes=0` 不滚动；`path()` 原样                            |
|                                               | `FileSinkRotatesBySize`                                 | 20 条 → 生成 `path.1`/`path.2`，**跨文件合计仍 20 行**（不丢）                    |
|                                               | `FileSinkRotationFailureKeepsWriting`                   | 目录只读 → rename 失败：`rotation_failures()>=1`、10 行全在、`is_open()`       |
|                                               | `FileSinkDoesNotRotateWhenMaxBytesIsZero`               | 50 条全在一个文件、无 `path.1`                                              |
|                                               | `FileSinkReportsMissingParentDirectory`                 | 父目录不存在 → `is_open()==false` 且写入不崩                                  |
| `test_logger.cc` / `astra_logging.logger`     | `GetLoggerReturnsTheSameInstancePerName`                | 同名同地址、不同名不同地址、空名字合法                                                |
|                                               | `InheritsTheDefaultLevel`                               | 未覆盖的 logger 随 `set_default_level` 实时变化                             |
|                                               | `PerLoggerOverrideWinsOverTheDefault`                   | 覆盖值优先，兄弟 logger 仍继承默认（**per-logger 覆盖**）                           |
|                                               | `SetLevelClampsOutOfRangeValues`                        | 越界级别被夹到 `Fatal`/`Trace`                                          |
|                                               | `LogAppliesTheFilterAndDispatches`                      | `log()` 与 `should_log()` 判据一致，被过滤的不计数                              |
| `test_logging.cc` / `astra_logging.logging`   | `DefaultLevelRoundtrip`                                 | `set/get_default_level` 往返                                         |
|                                               | `SetSinksReplacesTheListAndKeepsOrder`                  | 两个 sink 都按顺序收到；`set_sinks` 替换而非追加                                  |
|                                               | `AddSinkAppendsAndIgnoresNull`                          | 追加生效；`nullptr` 被忽略                                                 |
|                                               | `StatisticsCountWrittenRecords`                         | 3 条 → `written+3`、`dropped` 不变                                     |
|                                               | `FlushCallsEverySink`                                   | 同步 flush 对每个 sink 调一次 `flush`                                      |
|                                               | `ShutdownDropsFurtherRecordsAndIsRepeatable`            | shutdown 后 5 条全部丢弃且计数不变；二次 shutdown；重启后能再接 sink                    |
|                                               | `InitializeKeepsConfiguredSinksAndLevels`               | initialize 不清空已配置的 sink 与级别                                        |
| `test_async.cc` / `astra_logging.async`       | `PreservesOrderAndFlushes`                              | 200 条异步日志**顺序一致**；`flush` 阻塞到全部落盘并调 sink flush                     |
|                                               | `FullQueueDropsBelowWarnAndCountsIt`                    | 容量 2 + 阻塞 sink：`dropped+98`、排空后 `written+3`、`written+dropped==101` |
|                                               | `WarnAndAboveNeverDropAndFallBackToSynchronousWrite`    | 队列满时 50 条 `WARN` 全部同步写出、`dropped` 不变                               |
|                                               | `DisablingAsyncReturnsToSynchronousDispatch`            | `set_async(false)` 先排空，之后立即同步可见                                    |
|                                               | `SetAsyncTwiceRebuildsTheQueue`                         | 重建队列不丢已入队记录、顺序不变                                                   |
| `test_alog.cc` / `astra_logging.alog`         | `FilteredStatementCallsNoInsertionOperator`             | **过滤级别下计数类型 `operator<<` 调用次数为 0**；放行后为 1                          |
|                                               | `RecordCarriesEveryField`                               | 消息拼接、kind、logger 名、`test_alog.cc`、行号、`function`、时间戳、pid、tid      |
|                                               | `EveryMacroMapsToItsKind`                               | 6 个宏 → 6 档 kind，顺序与数值一致                                            |
|                                               | `NamedStreamIsProgrammaticBecauseNoMacroNamesALogger`   | `LogStream` 直传的名字与档位正确（astra_rcl 桥走的路径）                        |
|                                               | `NamedStreamHonoursThatLoggersOwnLevel`                 | 具名 logger 的覆盖级别生效（程序化路径同样先过滤）                                  |
|                                               | `MacroIsAnExpressionSoIfElseNeedsNoBraces`              | **编译期**证明 `if/else` 无花括号合法，且两分支各执行一次                               |
|                                               | `RecordAfterShutdownIsDroppedInsteadOfCrashing`         | shutdown 后 `ALOG*` 不崩、不计 `written`                                   |
|                                               | `EmptyStatementStillEmitsAnEmptyMessage`                | `ALOGI;` 产生空消息而非崩溃                                                 |
| `test_thread.cc` / `astra_logging.thread`     | `ConcurrentSynchronousLoggingIsConserved`               | 8 线程 × 2000 条同步：`written+16000`、`dropped` 不变、sink 收到 16000         |
|                                               | `ConcurrentAsyncLoggingKeepsWrittenPlusDropped`         | 8 线程 × 2000 条异步：`written+dropped==16000`、sink 收到数 == `written`     |
|                                               | `ConcurrentMacrosDoNotInterleaveMessages`               | 并发 `ALOGI` 的消息不交错（每条一个完整消息）                                        |

### 7.2 契约测试

- **头文件自包含**：`astra_add_header_check(MODULE astra_logging)` 把 6 个公开头逐个单独编译（构建期基座）。
- **扩展点不变量**：测试自带的 `CapturingSink` / `BlockingTraceSink` 只实现 `Sink` 接口、不改本模块任何文件，
  即「新增后端不需要修改本模块」的实证。
- **格式一致性**：`ConsoleSink` / `OstreamSink` 的行格式由同一个 `detail::format_log_record` 产生，
  单测用正则锁定字段顺序，任何后端都不得自行改写格式。
- **零警告**：`astra_target_defaults` 已带 `-Wall -Wextra -Wpedantic`，构建日志 `warning:` 计数必须为 0。
- **宏集合闭合**：CTest `astra_logging.macro_family`（`test/check_macro_family.cmake`）断言
  `alog.hpp` 里恰好 6 个 `#define ALOG*`（名字就是六档）且全树 `.hpp/.cc/.cpp/.md` 里不再出现
  被删除的具名宏 —— 与 §8.2 的 grep 判据互为机器化版本。

### 7.3 外部依赖 mock

| 依赖      | 手段                                                                              |
|---------|---------------------------------------------------------------------------------|
| 时钟      | 不 mock：`stamp_ns` 用真实 `CLOCK_REALTIME`，只断言 `> 0`；行格式用固定 `stamp_ns` 的记录直接测       |
| pid/tid | 不 mock：断言 `> 0`；固定记录用 9/7 断言渲染                                                  |
| 终端      | 用 `tmpfile()`（非 TTY）测「不上色」；上色分支用 `detail::format_log_record(record, true)` 直接断言 |
| 文件系统    | `mkdtemp` 临时目录（用例结束递归删除）；滚动失败用 `chmod 0500` 目录模拟（真实 `rename` 失败）                |
| 异步队列    | 不 mock 线程：用会阻塞的 `BlockingTraceSink` 让队列**确定性地**满，避免 sleep 型 flaky 断言            |
| 内存分配失败  | 不注入：本模块不提供分配器钩子（与 rcutils 不同），`bad_alloc` 行为见 §5                                |

> 备注：§4.5 的进程级状态是**有意泄漏**的，因此在 ASan/LSan 下会报一次 `State`/`LoggerRegistry` 的
> 直接泄漏；这不是缺陷，评测时按预期忽略（或用 `__lsan_ignore_object` 包围）。

## 8. 验收标准

### 8.1 硬性判据

1. `cmake -S . -B build-logging -G Ninja -DASTRA_ONLY="astra_rcutils;astra_logging"` 配置成功。
2. `cmake --build build-logging -j` 成功，且 `warning:` 计数为 0（`-Wall -Wextra -Wpedantic`）。
3. `ctest --test-dir build-logging -R astra_logging --output-on-failure`：10/10 通过
   （9 个 gtest 可执行文件 + 结构哨兵 `astra_logging.macro_family`，见 §7.1）。
4. 6 个公开头文件全部被 `astra_add_header_check` 逐个独立编译通过（`header_self_containment/*.cc`）。
5. 本文 §3 的每个公开类型/函数/宏都在实现中存在；`nm` 导出的 `astra::logging` 符号与 §3.8 一一对应。
6. 本模块只依赖 `astra::rcutils`：未定义符号中不出现除
   `astra_rcutils_system_time_now` / `astra_rcutils_get_pid` / `astra_rcutils_get_tid` 之外的 `astra_*`。

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra
cmake -S . -B build-logging -G Ninja -DASTRA_ONLY="astra_rcutils;astra_logging"
cmake --build build-logging -j
ctest --test-dir build-logging -R astra_logging --output-on-failure

# 零警告（全量重建后检查）
cmake --build build-logging --clean-first -j 2>&1 | grep -c "warning:"   # 期望 0

# 宏集合闭合：恰好 6 行，名字就是六档（ALOGT/ALOGD/ALOGI/ALOGW/ALOGE/ALOGF）
grep -n "#define ALOG" astra_logging/include/astra/logging/alog.hpp

# D24 删除的具名宏已不在树里（机器判据就是上面第 3 条的 astra_logging.macro_family；
# 允许出现旧宏名的唯一位置是那个 .cmake 脚本，它不在 C/C++ 许可头检查范围内）
ctest --test-dir build-logging -R astra_logging.macro_family --output-on-failure

# 公开符号清单（与 §3.8 对照）
nm -C -g --defined-only build-logging/astra_logging/libastra_logging.a \
  | grep ' T astra::logging' | sed 's/.* T //' | sort -u

# 只依赖 rcutils（未定义符号里除三个 rcutils 函数外不应有 astra_*）
nm -C -u build-logging/astra_logging/libastra_logging.a | grep -o 'astra_rcutils_[a-z_]*' | sort -u
# 期望：astra_rcutils_get_pid  astra_rcutils_get_tid  astra_rcutils_system_time_now

# 头文件自包含（6 个 TU 全部编译）
ls build-logging/astra_logging/header_self_containment/*.cc | wc -l   # 期望 6

# 并发用例稳定性（异步/线程用例重复跑 15 次）
for i in $(seq 1 15); do ctest --test-dir build-logging \
  -R 'astra_logging.(async|thread)' --output-on-failure || break; done
```

### 8.3 完成定义（DoD）

- 设计文档 8 节齐全，§3 与实现逐符号对应（§3.8 ↔ `nm`）。
- 构建零警告；8 个单测可执行文件全绿；6 个公开头文件自包含检查通过。
- 本模块之外的文件未发生任何修改（`git status` 只显示 `astra_logging/` 与
  `docs/design/astra_logging.md`）。
