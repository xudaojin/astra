# astra_clock 模块详细设计

> 状态：契约冻结稿（M1）
> 上游契约：`docs/00-system-architecture.md` §3/§4/§5/§7/§11、`docs/01-module-design-template.md`
> 实现语言：C++17，头文件 `.hpp`，源文件 `.cc`，命名空间 `astra::clock`

## 1. 定位与边界

**一句话定位**：Astra 的统一时间抽象——把「现在几点」「等到某刻」「时间跳变了」抽象成 `Clock` 接口，
提供系统时钟、稳态时钟与可切换的仿真时钟，并把跳变事件以回调形式通知上层。

### 1.1 做什么

1. **时间值**：`Duration`（有符号纳秒间隔）与 `Time`（有符号纳秒时刻），提供工厂、`std::chrono` 互转、
   带溢出检查的加减乘与比较；精度固定为纳秒，`Time` 允许负值。
2. **时钟抽象与三种实现**：`Clock` / `ClockType`；`SystemClock`（`CLOCK_REALTIME`）、
   `SteadyClock`（`CLOCK_MONOTONIC`）、`SimulationClock`（仿真时间，任意线程可推进）。
3. **等待语义**：`sleep_for` / `sleep_until`——真实时钟用 `nanosleep` 并在提前唤醒后**重新读取时钟、重算剩余时间**；
   仿真时钟阻塞在条件变量上、由仿真时间唤醒，**绝不退化为墙钟 sleep**。
4. **跳变事件**：`ClockEvent` / `TimeJump` / `JumpHandler`，带阈值过滤、pre/post 两阶段回调、
   回调在锁外执行、回调异常被吞掉并计数。
5. **时间源扩展点**：`TimeSource` 抽象基类，供后续接入 DDS `/clock` topic 或 gPTP；本期只冻结接口，不含派生实现。

### 1.2 不做什么

1. **不做定时器 / executor / 周期调度**：没有 Timer、deadline、callback group 概念，这些属于 `astra_rcl` / `astra_rclcpp`；
   本模块只回答「现在几点」和「阻塞到某刻」。
2. **不做 PTP/gPTP 驱动，也不实现 DDS `/clock` 订阅**：只保留 `TimeSource` 扩展点（见 §6），本期无派生实现。
3. **不依赖亦不调用 rcl/rmw/DDS/日志**：不向 stdout/stderr 打印任何内容，故障只通过 C++ 异常表达。
4. **不做日历/时区/格式化**，不做 `Rate`（循环频率补偿）一类上层策略。
5. **不做时钟注册表与多时钟域管理**：不维护全局默认时钟，谁需要时钟谁持有 `Clock*`
   （`astra_rclcpp` 的 `Node::now()` 负责注入）。

### 1.3 依赖规则

- 允许依赖：C++17 标准库、POSIX（`clock_gettime` / `nanosleep`）、`astra::rcutils`。
- 禁止依赖：`astra_rcl` / `astra_rmw` / 具体 DDS SDK / `astra_logging` / `astra_rcpputils`。
- 反向：`astra_rcl`（定时器）与 `astra_rclcpp`（时钟注入）依赖本模块；本模块不反向引用任何上层模块
  （`nm -u` 中只允许出现 `astra_rcutils_*`，见 §8.2）。

## 2. 依赖

| 依赖                                                              | 用途                                                                                 |
|-----------------------------------------------------------------|------------------------------------------------------------------------------------|
| `<chrono>`                                                      | `to_chrono()` / `from_chrono()` 的 `std::chrono::nanoseconds`                       |
| `<cstdint>`、`<cstddef>`、`<limits>`（仅测试）                         | `int64_t` / `size_t` 与极值                                                           |
| `<cmath>`                                                       | `std::isfinite`、`std::llround`（`from_seconds(double)`）                             |
| `<stdexcept>`、`<string>`                                        | 错误路径：`std::overflow_error` / `std::invalid_argument` / `std::runtime_error` + 可读消息 |
| `<functional>`、`<map>`、`<mutex>`、`<atomic>`、`<vector>`          | `ClockEvent` 的注册表、快照与异常计数                                                          |
| `<condition_variable>`、`<mutex>`                                | `SimulationClock` 的等待/唤醒                                                           |
| `astra::rcutils`（`astra/rcutils/time.hpp`、`error_handling.hpp`） | 读取 `CLOCK_REALTIME`/`CLOCK_MONOTONIC` 纳秒值；错误码 → 线程局部错误状态 → 转异常                     |
| POSIX `nanosleep(2)`（`<ctime>`/`<cerrno>`/`<cstring>`）          | 真实时钟的等待原语                                                                          |
| `Threads::Threads`（pthread）                                     | `std::mutex` / `std::condition_variable` 的底层实现                                     |
| gtest（仅测试）                                                      | 单测框架                                                                               |

依赖方向图：

```text
POSIX 运行库（clock_gettime / nanosleep / pthread）
        ^
        |
   astra_rcutils            （纳秒时钟读取 + 错误状态）
        ^
        |
   astra_clock              （本模块）
        ^
        |
   astra_rcl / astra_rclcpp （executor 定时器，Node::now() 的时钟注入）
```

与 `docs/00-system-architecture.md` §3 的对齐：矩阵中 `astra_clock` 的「允许依赖」为 `astra_rcutils`，
「禁止依赖」为 RCL/RMW/DDS/日志。本实现的全部 Astra 依赖仅 `astra_rcutils`（`CMakeLists.txt` 中
`PRIVATE_DEPS astra::rcutils`），
公开头文件不 include 任何 Astra 头文件，因此依赖不会经本模块的头文件扩散到上层。

## 3. 对外接口契约

### 3.0 通用约定（对全部头文件生效）

- 头文件统一位于 `astra_clock/include/astra/clock/`，全部自包含；`astra_add_header_check` 把 8 个公开头
  各自编译成一个 TU（`header_self_containment/0..7.cc`）作为构建期契约。
- 命名空间 `astra::clock`；类名 `PascalCase`，函数/方法 `snake_case`，成员变量 `snake_case_`。
- **错误模型**（架构 §5 的 C++ 层）：不用错误码，用异常表达失败。

  | 异常 | 触发条件 |
    |---|---|
  | `std::overflow_error` | 算术结果无法用 int64 纳秒表示（加减乘、`from_seconds` 超范围、`sleep_for` 目标溢出） |
  | `std::invalid_argument` | 入参本身不可表示：`from_seconds(NaN/±Inf)`、`from_seconds(seconds, nanoseconds >= 1e9)` |
  | `std::runtime_error` | OS 调用失败（`clock_gettime` / `nanosleep`），消息以 `"astra_clock: "` 开头并带 `errno` 文本 |
  | `std::bad_alloc` | 注册表/快照的容器分配失败（不吞） |

  模块内所有消息以 `astra_clock: ` 前缀指明来源模块与函数，例如
  `"astra_clock: nanosleep(CLOCK_MONOTONIC) failed: Invalid argument"`。
- **单位与范围**：一律 int64 纳秒；`Time` 可为负；纳秒时间戳与 `astra_rcutils_time_point_value_t` 同构（同为 int64 纳秒），
  上层可在两者之间无损搬运。
- **线程安全**：默认「同一对象可并发调用」，逐项声明见 §3.10；不变量是**任何用户回调都在内部锁之外执行**，
  `now()` 只加一次锁、不分配内存。

### 3.1 头文件清单

| 头文件                                | 引入的公开内容                               | 自包含 include                                                                                     |
|------------------------------------|---------------------------------------|-------------------------------------------------------------------------------------------------|
| `astra/clock/time.hpp`             | `Duration`、`Time` 及其运算符               | `<chrono>`、`<cstdint>`                                                                          |
| `astra/clock/clock_type.hpp`       | `enum class ClockType`                | 无                                                                                               |
| `astra/clock/clock.hpp`            | `Clock` 抽象基类                          | `clock_type.hpp`、`time.hpp`                                                                     |
| `astra/clock/system_clock.hpp`     | `SystemClock`                         | `clock.hpp`                                                                                     |
| `astra/clock/steady_clock.hpp`     | `SteadyClock`                         | `clock.hpp`                                                                                     |
| `astra/clock/clock_event.hpp`      | `TimeJump`、`JumpHandler`、`ClockEvent` | `clock_type.hpp`、`time.hpp`、`<atomic>`、`<cstddef>`、`<cstdint>`、`<functional>`、`<map>`、`<mutex>` |
| `astra/clock/simulation_clock.hpp` | `SimulationClock`                     | `clock.hpp`、`clock_event.hpp`、`<condition_variable>`、`<cstddef>`、`<cstdint>`、`<mutex>`          |
| `astra/clock/time_source.hpp`      | `TimeSource`                          | 无（仅前置声明 `SimulationClock`）                                                                      |

### 3.2 time.hpp——Duration 与 Time

```cpp
class Duration {
 public:
  constexpr Duration() noexcept = default;                                    // 零
  static constexpr Duration from_nanoseconds(int64_t nanoseconds) noexcept;
  static Duration from_seconds(double seconds);
  static Duration from_seconds(int64_t seconds, uint32_t nanoseconds);
  constexpr int64_t nanoseconds() const noexcept;
  constexpr double seconds() const noexcept;
  constexpr std::chrono::nanoseconds to_chrono() const noexcept;
  static constexpr Duration from_chrono(std::chrono::nanoseconds value) noexcept;
 private:
  int64_t nanoseconds_ = 0;
};

Duration operator+(Duration lhs, Duration rhs);
Duration operator-(Duration lhs, Duration rhs);
Duration operator*(Duration duration, int factor);
Duration operator*(int factor, Duration duration);
constexpr bool operator==(Duration, Duration) noexcept;   // 以及 != < <= > >=

class Time {
 public:
  constexpr Time() noexcept = default;                                        // 时钟纪元
  static constexpr Time from_nanoseconds(int64_t nanoseconds) noexcept;
  static Time from_seconds(double seconds);
  static Time from_seconds(int64_t seconds, uint32_t nanoseconds);
  constexpr int64_t nanoseconds() const noexcept;
  constexpr double seconds() const noexcept;
  constexpr std::chrono::nanoseconds to_chrono() const noexcept;
  static constexpr Time from_chrono(std::chrono::nanoseconds value) noexcept;
 private:
  int64_t nanoseconds_since_epoch_ = 0;
};

Time operator+(Time time_point, Duration duration);
Time operator-(Time time_point, Duration duration);
Duration operator-(Time lhs, Time rhs);
constexpr bool operator==(Time, Time) noexcept;           // 以及 != < <= > >=
```

| 函数                                           | 前置                                 | 后置                                            | 错误路径                                                                                                        |
|----------------------------------------------|------------------------------------|-----------------------------------------------|-------------------------------------------------------------------------------------------------------------|
| `from_nanoseconds`                           | 无                                  | 纳秒原样保存（含负值）                                   | 不抛（`noexcept`）                                                                                              |
| `from_seconds(double)`                       | `seconds` 有限且绝对值不超过 9223372036.0 秒 | `llround(seconds*1e9)`（四舍五入到最近纳秒）             | `invalid_argument`（NaN/±Inf）、`overflow_error`（超出保守边界）                                                       |
| `from_seconds(seconds, nanoseconds)`         | `nanoseconds < 1e9`                | `seconds*1e9 + nanoseconds`（两段加，`seconds` 可负） | `invalid_argument`（`nanoseconds >= 1e9`）、`overflow_error`（乘或加溢出）                                            |
| `nanoseconds()` / `seconds()`                | 无                                  | 纳秒值 / 秒值（`int64/1e9` 的 double 表示）             | 不抛                                                                                                          |
| `to_chrono()` / `from_chrono()`              | 无                                  | `std::chrono::nanoseconds` 双向无损               | 不抛（`from_chrono` 接受任何可精确转成纳秒的 `std::chrono` duration）                                                       |
| `operator+` / `operator-` / `operator*(int)` | 无                                  | 结果                                            | 溢出抛 `overflow_error`（`__builtin_add_overflow` / `__builtin_sub_overflow` / `__builtin_mul_overflow` 检测，不回绕） |
| 比较运算符                                        | 无                                  | 布尔                                            | 不抛（`constexpr noexcept`）                                                                                    |

不变量：

1. `Duration` 与 `Time` 都只有一个 `int64_t` 成员，可平凡复制；`sizeof` 为 8。
2. `Time` 的纪元由产生它的时钟定义（kSystem：Unix epoch；kSteady：任意开机时刻；kSimulation：仿真起点 0），
   不同 `ClockType` 的时间值**不可比较、不可相减**——该约束由调用方保证，类型系统不区分。
3. `from_seconds(double)` 的保守边界 9223372036.0 秒（≈292 年）比 `INT64_MAX` 纳秒略小，
   为 `llround` 留出安全余量；越界一律抛异常，不做饱和。

### 3.3 clock_type.hpp

```cpp
enum class ClockType { kSystem, kSteady, kSimulation };
```

枚举值顺序是冻结契约（`kSystem=0`、`kSteady=1`、`kSimulation=2`），`TimeJump::clock_type` 直接携带它。
不提供字符串转换函数：诊断格式化属于上层（`astra_tools`），本模块不引入额外公开符号。

### 3.4 clock.hpp

```cpp
class Clock {
 public:
  virtual ~Clock() = default;
  virtual ClockType type() const = 0;
  virtual Time now() const = 0;
  virtual void sleep_for(Duration duration) = 0;
  virtual void sleep_until(Time time_point) = 0;
  virtual bool is_steady() const { return false; }
};
```

| 函数               | 前置 | 后置                              | 错误路径                                 |
|------------------|----|---------------------------------|--------------------------------------|
| `type()`         | 无  | 该时钟的 `ClockType`，对象生命周期内恒定      | 不抛                                   |
| `now()`          | 无  | 当前时间；是否可能回退由 `is_steady()` 决定   | 具体实现：OS 失败抛 `runtime_error`（仿真时钟不抛）  |
| `sleep_for(d)`   | 无  | `d <= 0` 立即返回；否则阻塞到时钟前进至少 `d`   | 同 `now()`；仿真时钟目标溢出抛 `overflow_error` |
| `sleep_until(t)` | 无  | `t <= now()` 立即返回；否则阻塞到时钟到达 `t` | 同上                                   |
| `is_steady()`    | 无  | 仅「永不跳变」的时钟为 `true`；基类默认 `false` | 不抛                                   |

`clock.hpp` 不含源文件：析构与 `is_steady()` 都是内联默认实现，基类无状态，因此没有唯一 vtable 锚点，
派生类的 vtable 落在各自 `.cc`（`nm` 可见 `vtable for astra::clock::SystemClock` 等）。

### 3.5 system_clock.hpp / steady_clock.hpp

```cpp
class SystemClock final : public Clock {      // CLOCK_REALTIME
 public:
  SystemClock() = default;  ~SystemClock() override = default;
  ClockType type() const override;            // kSystem
  Time now() const override;
  void sleep_for(Duration duration) override;
  void sleep_until(Time time_point) override;
  // is_steady() 继承基类的 false
};

class SteadyClock final : public Clock {      // CLOCK_MONOTONIC
 public:
  SteadyClock() = default;  ~SteadyClock() override = default;
  ClockType type() const override;            // kSteady
  Time now() const override;
  void sleep_for(Duration duration) override;
  void sleep_until(Time time_point) override;
  bool is_steady() const override;            // true
};
```

| 函数                            | 后置                                                    | 错误路径                                                  |
|-------------------------------|-------------------------------------------------------|-------------------------------------------------------|
| `SystemClock::now()`          | `CLOCK_REALTIME` 的纳秒值（Unix epoch 起），墙钟被调整时**可前进也可后退** | `runtime_error`（`clock_gettime` 失败，消息来自 rcutils 错误状态） |
| `SystemClock::sleep_until(t)` | 每次醒来都重读时钟：若睡眠期间墙钟前跳则提前返回，后跳则继续睡到 `t`                  | 同上；`nanosleep` 失败抛 `runtime_error`                    |
| `SteadyClock::now()`          | `CLOCK_MONOTONIC` 纳秒值；成功调用之间**单调不减**（内核保证，非严格递增）      | 同上                                                    |
| `SteadyClock::sleep_until(t)` | 单调时钟上阻塞到 `t`                                          | 同上                                                    |
| `sleep_for(d)`（两者）            | 以调用时刻为基准换算绝对截止时间后转调 `sleep_until`；`d <= 0` 立即返回       | 截止时间溢出抛 `overflow_error`                              |
| `is_steady()`                 | `SystemClock` → `false`；`SteadyClock` → `true`        | 不抛                                                    |

两者都是无状态 `final` 类：同一实例可被任意多线程并发调用；拷贝被删除，因为「复制一个时钟」没有语义。

### 3.6 clock_event.hpp

```cpp
struct TimeJump {
  ClockType clock_type;
  Time before;
  Time after;
  bool is_forward;          // after > before
};

struct JumpHandler {
  std::function<void(const TimeJump&)> pre_callback;
  std::function<void(const TimeJump&)> post_callback;
  Duration threshold;       // 默认 Duration(0)
  void* user_data = nullptr;
};

class ClockEvent {
 public:
  using HandlerId = std::uint64_t;                 // 0 永不返回
  ClockEvent() = default;  ~ClockEvent() = default;
  ClockEvent(const ClockEvent&) = delete;
  ClockEvent& operator=(const ClockEvent&) = delete;
  HandlerId add_jump_handler(JumpHandler handler);
  bool remove_jump_handler(HandlerId id);
  void trigger(const TimeJump& jump);
  std::size_t failed_callback_count() const noexcept;
 private:
  std::mutex mutex_;
  std::map<HandlerId, JumpHandler> handlers_;
  HandlerId next_handler_id_ = 1;
  std::atomic<std::size_t> failed_callback_count_{0};
};
```

| 成员                        | 前置/参数                | 后置                                                                               | 错误路径                |
|---------------------------|----------------------|----------------------------------------------------------------------------------|---------------------|
| `add_jump_handler(h)`     | `h` 的两个回调可为空（空则跳过调用） | 返回非零 id并按注册顺序落位；同一事件可注册多个 handler                                                | 分配失败抛 `bad_alloc`   |
| `remove_jump_handler(id)` | `id` 可为任意值           | 移除并返回 `true`；未知/已移除的 id 返回 `false`（幂等）                                           | 不抛                  |
| `trigger(jump)`           | 任意线程                 | 先对**所有**通过阈值的 handler 依次调 `pre_callback`，再依次调 `post_callback`；调用顺序 = 注册顺序（id 升序） | 回调异常被吞掉并计数，**不向外抛** |
| `failed_callback_count()` | 无                    | 自构造以来被吞掉的回调异常数（`relaxed` 原子，近似值即可）                                               | 不抛                  |

阈值语义（冻结）：

1. `delta = |after - before|`；`delta == 0` 一律不算跳变。
2. `delta < threshold` 不触发；`delta >= threshold` 触发，即 **delta 恰好等于 threshold 时算跳变**。
3. `threshold` 默认 `Duration(0)` 表示「任何变化都算跳变」；负阈值等价于 0。
4. `delta` 用无符号域计算：before/after 分别取 int64 两端时距离为 2^64-1，必然 `>= ` 任何可表示阈值，不会溢出。

分发语义（冻结）：

1. 锁内只做一次快照（复制 handler 列表），锁外调用回调；因此回调内 `add_jump_handler` / `remove_jump_handler`（含移除自身）不会死锁。
2. 快照语义：在一次 `trigger` 的 pre 阶段被移除的 handler **仍会收到本次的 post_callback**；移除对下一次 `trigger` 生效。
3. 每个回调独立 `try/catch(...)`：`std::exception` 与非 std 异常都被吞掉并累加计数，`set_time` 永不因回调失败而抛出。
4. `user_data` 只是原样保存的不透明指针，`ClockEvent` 不解引用、不释放。

### 3.7 simulation_clock.hpp

```cpp
class SimulationClock final : public Clock {
 public:
  SimulationClock() = default;
  ~SimulationClock() override;                 // 等价于 shutdown()
  SimulationClock(const SimulationClock&) = delete;
  SimulationClock& operator=(const SimulationClock&) = delete;
  ClockType type() const override;             // kSimulation
  Time now() const override;
  void sleep_for(Duration duration) override;
  void sleep_until(Time time_point) override;
  bool is_steady() const override;             // false
  void set_time(Time time_point);
  ClockEvent::HandlerId add_jump_handler(JumpHandler handler);
  bool remove_jump_handler(ClockEvent::HandlerId id);
  std::size_t failed_callback_count() const noexcept;
  void shutdown();
 private:
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  int64_t nanoseconds_since_epoch_ = 0;
  bool shutdown_ = false;
  ClockEvent event_;
};
```

| 成员                                                                   | 前置             | 后置                                                                                                      | 错误路径                                    |
|----------------------------------------------------------------------|----------------|---------------------------------------------------------------------------------------------------------|-----------------------------------------|
| `now()`                                                              | 无              | 当前仿真时间（初始 0，可为负）；**只加一次锁、不分配**                                                                          | 不抛                                      |
| `set_time(t)`                                                        | 任意线程           | 时间置为 `t`，唤醒满足 `now >= 目标` 的等待者；若 `t != before` 则以 `TimeJump{kSimulation, before, t, t > before}` 触发跳变事件 | 传引用而非抛出：事件异常被 `ClockEvent` 吞掉           |
| `sleep_until(t)`                                                     | 无              | `t <= now()` 或已 `shutdown()` 立即返回；否则阻塞在条件变量上直到谓词 `shutdown_` 为真或 `now >= t`                             | 不抛                                      |
| `sleep_for(d)`                                                       | 无              | `d <= 0` 立即返回；否则 `sleep_until(now() + d)`                                                               | `now()+d` 溢出抛 `overflow_error`（不会回绕成过去） |
| `add_jump_handler` / `remove_jump_handler` / `failed_callback_count` | 同 `ClockEvent` | 转发到内部 `event_`                                                                                          | 同 `ClockEvent`                          |
| `shutdown()`                                                         | 无              | 置位停止标志并唤醒全部等待者；之后 `sleep_*` 立即返回；**幂等**                                                                 | 不抛                                      |
| `is_steady()`                                                        | 无              | `false`（仿真时间可前后跳变）                                                                                      | 不抛                                      |

**仿真停滞是预期行为**：`sleep_for`/`sleep_until` 只等待仿真时间推进，不设任何墙钟超时。若没有任何线程调用
`set_time`，阻塞线程会一直等待——这正是「仿真卡住」应当暴露的现象，而不是 bug。解除阻塞只有两条路径：
`set_time` 到达目标，或 `shutdown()`。上层若要「仿真卡住也要能退出」，应使用 `shutdown()`（例如测试 teardown）。

### 3.8 time_source.hpp

```cpp
class TimeSource {
 public:
  virtual ~TimeSource();
  virtual bool attach(SimulationClock* clock);
  virtual bool detach();
  virtual const char* name() const = 0;
 protected:
  SimulationClock* clock() const noexcept;
};
```

| 成员                   | 前置         | 后置                                                                                     | 错误路径 |
|----------------------|------------|----------------------------------------------------------------------------------------|------|
| `attach(clock)`      | `clock` 非空 | 记录指针并返回 `true`；重复 attach 同一时钟幂等返回 `true`；已 attach 到另一时钟或 `clock == nullptr` 返回 `false` | 不抛   |
| `detach()`           | 无          | 清除指针并返回 `true`；未 attach 时返回 `false`（幂等）                                                | 不抛   |
| `name()`             | 无          | 稳定的诊断名，**不得为空**                                                                        | 不抛   |
| `clock()`（protected） | 无          | 已 attach 的时钟或 `nullptr`，供派生类在 `attach` 成功后驱动时钟                                         | 不抛   |

基类只保存一个裸指针，不做任何同步；派生源若启动监听线程，必须自行串行化 `attach`/`detach`，
并在**被驱动的时钟析构前** `detach`（见 §5）。

### 3.9 公开符号与实现的一一对应

下表按头文件统计「定义在 `.cc` 里的公开符号」（`nm` 可见的 `T astra::clock::...`，去重后共 33 个；
`constexpr`/`inline` 成员与比较运算符只在头文件内联展开，不产生独立符号）。`.cc` 中另有 4 个
`astra::clock::internal::*` 私有符号，不属于公开契约。

| 头文件                    | 公开类型                                  | 公开函数/成员                                                                                                                                   | out-of-line 符号数 |
|------------------------|---------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------|-----------------|
| `time.hpp`             | `Duration`、`Time`                     | 2 个 `from_seconds(double)`、2 个 `from_seconds(int64_t,uint32_t)`、7 个自由运算符（`+ - *`、`Time-Time`、`Time±Duration`、`int*Duration`）              | 11              |
| `clock_type.hpp`       | `ClockType`（3 枚举值）                    | 无                                                                                                                                         | 0               |
| `clock.hpp`            | `Clock`                               | `~Clock`、`type`、`now`、`sleep_for`、`sleep_until`、`is_steady`（全部内联/纯虚）                                                                      | 0               |
| `system_clock.hpp`     | `SystemClock`                         | `now`、`sleep_for`、`sleep_until`（`type`/`is_steady` 内联）                                                                                    | 3               |
| `steady_clock.hpp`     | `SteadyClock`                         | `now`、`sleep_for`、`sleep_until`（`type`/`is_steady` 内联）                                                                                    | 3               |
| `clock_event.hpp`      | `TimeJump`、`JumpHandler`、`ClockEvent` | `add_jump_handler`、`remove_jump_handler`、`trigger`、`failed_callback_count`                                                                | 4               |
| `simulation_clock.hpp` | `SimulationClock`                     | `~SimulationClock`、`now`、`sleep_for`、`sleep_until`、`set_time`、`add_jump_handler`、`remove_jump_handler`、`failed_callback_count`、`shutdown` | 9               |
| `time_source.hpp`      | `TimeSource`                          | `~TimeSource`、`attach`、`detach`                                                                                                           | 3               |
| **合计**                 | 8 个公开类型 + 3 个公开结构/枚举                  | —                                                                                                                                         | **33**          |

结构体字段（`TimeJump` 4 个、`JumpHandler` 4 个）与枚举值均为纯数据，无 out-of-line 符号，
但字段名与顺序同属冻结契约（见 §3.3/§3.6 的声明块）。§8.2 给出用 `nm` 交叉核对该表的命令。

### 3.10 线程安全声明

| 类型                  | 可从多线程并发调用                                           | 说明                                                                               |
|---------------------|-----------------------------------------------------|----------------------------------------------------------------------------------|
| `Duration` / `Time` | 是                                                   | 纯值类型，无共享状态                                                                       |
| `Clock` 派生（全部）      | 是                                                   | `now` / `sleep_*` / `set_time` / `shutdown` 任意线程；`SystemClock`/`SteadyClock` 无状态 |
| `ClockEvent`        | 是（`add`/`remove`/`trigger`/`failed_callback_count`） | 内部 mutex 保护注册表；回调始终在锁外                                                           |
| `SimulationClock`   | 是                                                   | 单个 mutex 保护时间与停止标志；`ClockEvent` 自带锁，不嵌套持有状态锁调用                                   |
| `TimeSource`        | **否**（基类）                                           | 只保存一个指针；派生类自行串行化 `attach`/`detach`                                               |

## 4. 内部结构

### 4.1 文件划分

| 文件                                                                     | 职责                                                                |
|------------------------------------------------------------------------|-------------------------------------------------------------------|
| `include/astra/clock/time.hpp`                                         | `Duration`/`Time` 的声明、`constexpr` 访问器与比较运算符                       |
| `src/time.cc`                                                          | 工厂与自由运算符；溢出检查（`__builtin_*_overflow`）与异常消息                        |
| `include/astra/clock/clock_type.hpp`                                   | `ClockType`                                                       |
| `include/astra/clock/clock.hpp`                                        | `Clock` 抽象基类（无状态、无 `.cc`）                                         |
| `include/astra/clock/system_clock.hpp` + `src/system_clock.cc`         | `CLOCK_REALTIME` 时钟                                               |
| `include/astra/clock/steady_clock.hpp` + `src/steady_clock.cc`         | `CLOCK_MONOTONIC` 时钟                                              |
| `include/astra/clock/detail/posix_clock.hpp` + `src/posix_clock.cc`    | **私有**：经 `astra_rcutils` 读取两个时钟、`nanosleep` 循环、`sleep_for` 截止时间换算 |
| `include/astra/clock/clock_event.hpp` + `src/clock_event.cc`           | 注册表、阈值判定、快照分发、异常计数                                                |
| `include/astra/clock/simulation_clock.hpp` + `src/simulation_clock.cc` | mutex + condition_variable + `ClockEvent` 成员                      |
| `include/astra/clock/time_source.hpp` + `src/time_source.cc`           | `TimeSource` 基类的指针管理与幂等规则                                         |
| `test/test_time.cc`                                                    | `Duration`/`Time` 单测（10 例）                                        |
| `test/test_clock_event.cc`                                             | 事件分发单测（10 例）                                                      |
| `test/test_simulation_clock.cc`                                        | 仿真时钟与并发/等待单测（16 例）                                                |
| `test/test_system_steady_clock.cc`                                     | 真实时钟单测（10 例）                                                      |
| `test/test_time_source.cc`                                             | 时间源扩展点单测（4 例）                                                     |
| `CMakeLists.txt`                                                       | `astra_add_module` / `astra_add_header_check` / `astra_add_test`  |

私有头 `include/astra/clock/detail/posix_clock.hpp` 放在 `detail/` 下（不安装、不被 `astra_add_header_check` 遍历），因此
公开头也不暴露 `clockid_t`/`timespec` 等平台类型。

### 4.2 关键算法

**换算与溢出**：所有算术都走三个检查函数，用 GCC/Clang 内建完成（无符号溢出 UB 不会发生）：

```cpp
int64_t add_nanoseconds(int64_t lhs, int64_t rhs, const char* op) {
  int64_t result;
  if (__builtin_add_overflow(lhs, rhs, &result)) throw_overflow(op);
  return result;
}
```

`from_seconds(double)`：

```text
if (!isfinite(seconds))                      -> invalid_argument
if (|seconds| > 9223372036.0)                -> overflow_error
return llround(seconds * 1e9)
```

`from_seconds(seconds, nanoseconds)`：

```text
if (nanoseconds >= 1e9)                      -> invalid_argument
base  = seconds * 1e9                        // __builtin_mul_overflow 检查
total = base + nanoseconds                   // __builtin_add_overflow 检查
```

**真实时钟等待**（`internal::sleep_until`）：不信任一次 `nanosleep` 的结果，每次醒来都重读时钟重新计算：

```text
loop:
  now = reader()                             // CLOCK_REALTIME 或 CLOCK_MONOTONIC
  if now >= deadline: return
  remaining = deadline - now                 // now < deadline，不会溢出
  nanosleep(remaining)
  // 正常返回（可能提前）或被 EINTR 打断：都回到 loop 顶部重算
```

`sleep_for` 先在调用时刻把相对时长换算成绝对截止时间（`reader() + duration`，溢出抛 `overflow_error`），
再复用同一个循环。系统时钟在睡眠期间前跳会立刻满足 `now >= deadline`，后跳则继续睡到新的截止时间——
这正是 `is_steady() == false` 的可观察后果。

**跳变分发**（`ClockEvent::trigger`）：

```text
1. lock; copy handlers -> vector; unlock              // 快照，避免回调期间持锁
2. for each handler:
     if (after == before)              -> skip          // 无变化不是跳变
     if (threshold <= 0)               -> select
     if (|after-before| in uint64 >= threshold) -> select
3. for each selected: call pre_callback(jump)  in try/catch(...)
4. for each selected: call post_callback(jump) in try/catch(...)  // 两阶段：所有 pre 先于所有 post
   catch: ++failed_callback_count_ (relaxed)
```

**仿真时钟等待**（`sleep_until`）：

```text
lock(mutex_)
cv.wait(lock, [&]{ return shutdown_ || nanoseconds_since_epoch_ >= target; })
unlock
```

`set_time` 在锁内只更新值，出锁后再 `notify_all()` 并调用 `ClockEvent::trigger`：
因此等待者与跳变回调都不会在状态锁内被唤醒/调用。

### 4.3 生命周期与状态机

```text
SimulationClock:
  Running --shutdown()--> Shutdown --shutdown()--> Shutdown      （幂等）
  ~SimulationClock() = shutdown()
  Shutdown 下：sleep_* 立即返回；set_time 仍更新 now()，但不会唤醒（无等待者）

ClockEvent:
  构造（handler 表空） --add--> 已注册 --remove--> 已移除
  trigger() 可随时调用；无内部线程，无启动/停止过程

TimeSource:
  Detached --attach(非空, 未挂载)--> Attached --detach()--> Detached
  Detached --attach(nullptr)--> Detached(false)
  Attached --attach(同一 clock)--> Attached(true)（幂等）
  Attached --attach(另一 clock)--> Attached(false)（拒绝）
```

系统时钟与稳态时钟没有状态，也不需要 init/fini。

## 5. 失败与边界

| 场景                                                    | 行为                                                                                           |
|-------------------------------------------------------|----------------------------------------------------------------------------------------------|
| 算术溢出（`+ - *`、`Time-Time`、`from_seconds` 超范围）          | `std::overflow_error`，绝不回绕；消息含 `astra_clock: <函数>: result does not fit in int64 nanoseconds` |
| `from_seconds(NaN/±Inf)`、`nanoseconds >= 1e9`         | `std::invalid_argument`                                                                      |
| `clock_gettime` 失败（rcutils 返回非 OK）                    | `std::runtime_error`，消息 = `"astra_clock: " + rcutils 错误状态消息`                                 |
| `nanosleep` 失败（非 EINTR）                               | `std::runtime_error`，消息含时钟名与 `strerror(errno)`                                               |
| `nanosleep` 被信号打断（EINTR）或提前返回                         | 不抛：重新读时钟、重算剩余时间后继续等待（不丢时间、不忙等）                                                               |
| `sleep_for(d)` 目标超出 int64（仅真实时钟的大时长 / 仿真时钟从大值起跳）      | `std::overflow_error`；不会把截止时间回绕成过去                                                           |
| 跳变回调抛异常（`std::exception` 或任意类型）                       | 吞掉并计入 `failed_callback_count()`；`set_time` 不抛                                                |
| 回调内 `add_jump_handler` / `remove_jump_handler`（含移除自身） | 不死锁（回调在锁外）；本次 trigger 的 post 仍按快照执行                                                          |
| 注册/移除未知 id                                            | `remove_jump_handler` 返回 `false`，不抛                                                          |
| 仿真时间从未推进                                              | `sleep_*` 永久阻塞——**预期行为**（仿真停滞的暴露方式），解除只能靠 `set_time` 或 `shutdown()`                          |
| `shutdown()` 之后 `sleep_*`                             | 立即返回：语义是「取消等待」，不保证目标时间到达                                                                     |
| `shutdown()` 重复调用、`detach()` 重复调用                     | 幂等，返回 `false` / 无副作用                                                                         |
| 并发 `set_time`                                         | 每次调用在自己的临界区内观测 before/after，事件可能交错出现（不保证全局全序），但每次变化都恰好产生一个事件；`now()` 永远读到某个完整写入值             |
| 未注册任何 handler                                         | `trigger` 只做一次加锁 + 空拷贝，无分配、无回调                                                               |
| 容器分配失败（`map`/`vector`）                                | `std::bad_alloc` 向上抛；`ClockEvent` 不回滚已注册项（注册要么整体成功，要么抛出且表不变）                                 |
| 析构时仍有线程阻塞在 `sleep_*`                                  | 析构函数会 `shutdown()` 解除阻塞；但随后访问已析构对象是 UB——调用方必须先让使用该时钟的线程退出                                    |
| 被 `TimeSource` 驱动的时钟先析构                               | UB：`TimeSource` 持裸指针，调用方必须先 `detach()`（派生源的析构函数负责）                                           |

清理顺序与幂等性：`shutdown()`、`detach()`、`remove_jump_handler()` 都幂等；`SimulationClock` 析构等价于
`shutdown()`；`ClockEvent` 析构不调用任何用户回调（handler 随 `std::function` 一起销毁，可能触发用户 lambda 的析构，
但模块自身不主动回调）。

## 6. 扩展点

### 6.1 新增一种时钟（例如 PTP 硬件钟、DDS `/clock` 直读钟）

实现 `Clock` 的新的 `final` 子类即可：**不需要修改** `Clock`、`ClockType`、`ClockEvent`、`SimulationClock`
的任何代码，也不需要改 `CMakeLists.txt` 的公开依赖。不变量「`Clock*` 是多态替换点」由
`test/test_system_steady_clock.cc` 的 `ClockTest.BaseClassDispatch` 守住（通过基类指针断言 `type()`/`is_steady()`/
`now()` 的分发结果）。

### 6.2 新增一个时间源：接入 DDS `/clock` topic（本期不实现）

扩展点是 `TimeSource`；后面的接入方式如下（本期只交付基类与单测中的最小派生实现）：

```cpp
// 伪代码：未来 astra_clock 之外的模块（或本模块新增 dds_clock_source.{hpp,cc}）
class ClockTopicSource final : public astra::clock::TimeSource {
 public:
  explicit ClockTopicSource(/* reader 句柄 */);
  ~ClockTopicSource() override { detach(); }                 // 必须：先停止订阅再销毁

  const char* name() const override { return "dds_clock_topic"; }

  bool attach(astra::clock::SimulationClock* target) override {
    if (!TimeSource::attach(target)) return false;            // 校验 + 记录指针
    // 订阅 /clock；每条消息到来时（监听线程）：
    //   clock()->set_time(astra::clock::Time::from_nanoseconds(stamp));
    return true;
  }

  bool detach() override {
    // 停止订阅、等监听线程退出，再清指针：
    return TimeSource::detach();
  }
};
```

约束（写入契约）：

1. 监听线程调用 `SimulationClock::set_time`，于是跳变检测与 `sleep_*` 唤醒自动生效，无需新增事件通路。
2. 源必须保证 `detach()` 返回后不会再调用 `set_time`；被驱动的 `SimulationClock` 必须先于源析构。
3. 新增源不需要修改 `astra_clock` 已有代码；`test/test_time_source.cc` 的 `DrivingSource` 是最小可替代实现，
   用于守住「`TimeSource*` 的虚表可替换」这条契约。
4. gPTP/PTP 的接入点同样是 `TimeSource`（把硬件时钟换算成 `Time` 后 `set_time`），不需要新扩展点。

### 6.3 明确不做、留给谁

| 需求                                           | 归属                                               |
|----------------------------------------------|--------------------------------------------------|
| 定时器、周期回调、deadline 调度                         | `astra_rcl` / `astra_rclcpp`（`Timer`、`Executor`） |
| 把时钟注入 `Node`、`Node::now()`、`use_sim_time` 语义 | `astra_rclcpp`                                   |
| 时钟跳变的日志上报                                    | `astra_logging`（本模块只计数，不打印）                      |
| 时间的日历/时区/格式化                                 | 上层或未来的 `astra_tools`                             |

## 7. 测试策略

### 7.1 单元测试清单（gtest，5 个可执行文件 / 50 个用例）

| CTest 名                           | 文件                                 | 用例数 | 断言的不变量                                                                                                                                                                                                                                                                                                                                |
|-----------------------------------|------------------------------------|-----|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `astra_clock.time`                | `test/test_time.cc`                | 10  | 工厂与访问器（含负值、秒/纳秒分段）、`std::chrono` 往返、`+ - *`、6 个比较、`Duration`/**`Time` 的溢出抛 `overflow_error`**、`NaN/Inf/纳秒>=1e9` 抛 `invalid_argument`、`Time-Duration` 往返（4 组偏移）                                                                                                                                                                        |
| `astra_clock.clock_event`         | `test/test_clock_event.cc`         | 10  | pre 全部先于 post、handler 收到 before/after/is_forward、阈值抑制（`delta<threshold` 不触发、`delta==threshold` 触发、正反方向）、零变化不触发、默认阈值任何变化都触发、负阈值等价 0、移除后不再触发且重复移除返回 false、**回调内移除自身不死锁**、回调内注册新 handler、回调抛异常被吞并计数（含非 std 异常）                                                                                                                           |
| `astra_clock.simulation_clock`    | `test/test_simulation_clock.cc`    | 16  | 初始 0、`set_time` 后 `now()` 可见（含负值）、`kSimulation`/`is_steady()==false`、正向跳变 `is_forward==true`、反向跳变 `is_forward==false`、时间不变不产生事件、阈值抑制、移除后不再触发、回调内移除不死锁、`set_time` 不因回调异常抛出且计数、非正时长立即返回、`sleep_for` 由另一线程推进后返回、`sleep_until` 到目标返回、无推进时保持阻塞、`shutdown` 解除阻塞、shutdown 后 sleep 立即返回、**4 线程 `set_time` + 4 线程 `now()` 各 2 万次，5 s 内必须全部完成** |
| `astra_clock.system_steady_clock` | `test/test_system_steady_clock.cc` | 10  | 系统时钟 `now()` 落在 2024-01-01 与 2100-01-01 之间、`kSystem`/`!is_steady`、`sleep_for`/`sleep_until` 至少睡够 2 ms、非正时长立即返回；稳态时钟 **10000 次采样单调不减**、`kSteady`/`is_steady`、同样两条 sleep 断言；基类指针分发 `type`/`is_steady`/`now`                                                                                                                             |
| `astra_clock.time_source`         | `test/test_time_source.cc`         | 4   | 基类 attach/detach 与幂等、`attach(nullptr)` 拒绝、已挂载时拒绝第二个时钟、派生类可拒绝 attach、派生源可通过 `clock()` 驱动被挂载的仿真时钟、detach 后可重新挂载                                                                                                                                                                                                                         |

### 7.2 契约测试

1. **头文件自包含**：`astra_add_header_check` 把 8 个公开头各编译成一个 TU，缺 include 立即构建失败。
2. **多态替换**：`ClockTest.BaseClassDispatch` + `SimulationClock` 的 `Clock*` 用法，保证新增 `Clock` 子类不改调用方。
3. **扩展点可替换**：`TimeSourceTest.SourceCanDriveAttachedClock` 用派生源驱动时钟，保证新增源不改 `astra_clock`。
4. **符号契约**：§8.2 的 `nm` 计数与 §3.9 的 33 个 out-of-line 符号一致。

### 7.3 外部依赖与 mock

本模块不依赖任何外部服务，也不需要 mock：`SystemClock`/`SteadyClock` 直接读内核时钟（测试用「下界断言」而非精确值），
`SimulationClock` 本身就是测试用的可控时钟。并发用例用「5 s 内完成」的软超时判定，配 CTest `TIMEOUT 60` 兜底死锁，
不使用 `sleep` 以外的墙钟依赖。

## 8. 验收标准

### 8.1 硬性判据

1. `cmake -S . -B build-clock -G Ninja -DASTRA_ONLY="astra_rcutils;astra_clock"` 配置成功（顶层文件未修改）。
2. `cmake --build build-clock -j` 构建成功，`-Wall -Wextra -Wpedantic` 下 `warning:` 计数为 **0**。
3. `ctest --test-dir build-clock -R astra_clock --output-on-failure` 5 个测试全绿（共 50 个用例），
   重复 10 次不出现 flaky（`--repeat until-fail:10`）。
4. 8 个公开头文件全部被 `astra_add_header_check` 独立编译（`header_self_containment/0..7.cc`）。
5. 本文 §3 列出的每一个公开类型/成员/字段都在实现中存在；`nm` 中 33 个公开 out-of-line 符号与 §3.9 一一对应。
6. 唯一 Astra 依赖是 `astra::rcutils`：未定义符号中只允许出现 `astra_rcutils_*`。

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 只构建依赖链（其它模块目录可能正在被并行开发，不要用全量配置）
cmake -S . -B build-clock -G Ninja -DASTRA_ONLY="astra_rcutils;astra_clock"

# 2) 构建 + 零警告
cmake --build build-clock -j
cmake --build build-clock --clean-first -j 2>&1 | grep -c "warning:" || true   # 期望 0

# 3) 单测（5 个测试、50 个用例）
ctest --test-dir build-clock -R astra_clock --output-on-failure
ctest --test-dir build-clock -R astra_clock --repeat until-fail:10             # 期望 10 轮全绿

# 4) 头文件自包含：8 个 TU 全部编译出 .o
ls build-clock/astra_clock/CMakeFiles/astra_clock_header_check.dir/header_self_containment/*.o | wc -l

# 5) 公开符号与 §3.9 交叉核对（去重后期望 33；`internal::` 是私有实现）
nm -C -g --defined-only build-clock/astra_clock/libastra_clock.a \
  | grep ' T astra::clock' | grep -v 'internal::' \
  | sed 's/^[0-9a-f]* T //' | sort -u | wc -l

# 6) 只依赖 astra::rcutils（期望只列出 astra_rcutils_*）
nm -u build-clock/astra_clock/libastra_clock.a | awk '{print $NF}' | grep '^astra_' | sort -u

# 7) 生命周期：交付后删除私有构建目录，不留在仓库
rm -rf build-clock
```

### 8.3 完成定义（DoD）

- 设计文档 8 节齐全，§3 与实现逐符号对应（§3.9 表 + §8.2 的 `nm` 命令）。
- 构建零警告；50 个用例全绿且不 flaky；8 个公开头自包含。
- 除 `astra_clock/**` 与本文档外，仓库中无其它文件被修改（`git status` 只显示本模块与 `docs/design/astra_clock.md`）。
