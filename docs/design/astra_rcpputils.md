# astra_rcpputils 模块详细设计

> 状态：M1 实现稿（与代码同步）。上游契约见 `docs/00-system-architecture.md`（§3 依赖矩阵、§5 错误模型、
> §4 代码规范），模板见 `docs/01-module-design-template.md`，决策见 `docs/03-decisions.md`（D4 头文件 .hpp、
> D5 超级构建、D6 契约先于实现）。
> 本文与实现不一致时，先改本文再改代码；§3 的每个符号都能在实现中找到，实现导出的每个符号都在 §3 中出现。

## 1. 定位与边界

### 1.1 一句话定位

`astra_rcpputils` 是 astra 的 **C++ 工具层**：把 `astra_rcutils` 的 C 返回值世界包成 C++ 的 RAII 与异常世界，
并提供与业务无关的字符串、文件、动态库、线程名与断言工具。

### 1.2 做什么（不超过 5 条）

1. **作用域清理**：`ScopeGuard` / `make_scope_guard`，离开作用域执行一次可调用对象，支持 `dismiss()` 与移动转移。
2. **字符串工具**：`split` / `join` / `trim` / `ltrim` / `rtrim` / `find_and_replace` / `starts_with` / `ends_with`。
3. **文件与路径**：存在性/类型查询、整文件读写（失败抛异常并带 errno 文本）、`path_join`（复用 rcutils 语义）。
4. **动态库**：`SharedLibrary`（构造即 dlopen、析构即 dlclose、模板 `get_symbol<T>`）。
5. **错误与断言**：`throw_from_rcutils_ret` / `ensure_ok` 把错误码转成 `std::runtime_error`；`ASTRA_CHECK` /
   `ASTRA_CHECK_OK` 用于不可恢复的编程错误；`set_thread_name` / `get_thread_name`。

### 1.3 不做什么（至少 3 条）

1. **不做日志**：没有 sink、没有级别、不打印任何东西（`asserts.hpp` 的 stderr 输出是进程终止前的最后诊断，
   不是日志）。日志属于 `astra_logging`。
2. **不做时间**：不读时钟、不做秒/纳秒换算（`astra_rcutils/time.hpp` 与 `astra_clock` 负责）。
3. **不做通信**：没有 topic/service/executor/线程池/回调组概念，不依赖 RCL/RMW/DDS。
4. **不引入第三方库**：禁止 `fmt`/`spdlog`/`absl`；只用 C++17 标准库、POSIX（`open/read/write/pthread`）与
   `astra_rcutils`。
5. **不做 JSON/YAML、不做容器工具、不做类型擦除**：这些不属于本模块边界，需要时另立模块。

### 1.4 依赖规则

本模块是「基础设施层」的 C++ 半边：只能向下依赖 `astra_rcutils`，不得依赖任何上层模块。

## 2. 依赖

| 依赖                                | 用途                                                                                             | 形态                                     |
|-----------------------------------|------------------------------------------------------------------------------------------------|----------------------------------------|
| `astra::rcutils`（`astra_rcutils`） | 错误码/错误状态、`exists`/`is_directory`/`is_file`、`join_path`、`shared_library` C 句柄、默认分配器             | PUBLIC 链接（头文件暴露 `astra_rcutils_ret_t`） |
| C++17 标准库                         | `std::string`/`std::vector`/`std::string_view`/`std::runtime_error`/`std::ostringstream`       | 编译期                                    |
| POSIX `libc`                      | `open`/`read`/`write`/`close`（整文件读写，为拿到 errno 原文）                                              | 系统 API                                 |
| POSIX `libpthread`                | `pthread_setname_np`/`pthread_getname_np`/`pthread_self`                                       | 系统 API，`Threads::Threads`              |
| `libdl`                           | 仅被 `astra_rcutils` 的 `shared_library` 使用；本模块不直接调用 `dl*`，也不自己声明链接项（由 rcutils 的 `PRIVATE` 链接项传播） | 系统 API，间接                              |

依赖方向：

```text
astra_rclcpp / astra_components / astra_tools   (未来的调用方)
            |
      astra_rcpputils   (本模块: C++ 工具)
            |
       astra_rcutils    (C 基础设施: 错误码/错误状态/文件/动态库 C 句柄)
```

- 与 `docs/00-system-architecture.md` §3 对齐：表中 `astra_rcpputils` 的「允许依赖」是 `astra_rcutils`，
  「禁止依赖」是 RCL/RMW/DDS/日志。本模块的 `CMakeLists.txt` 只有 `PUBLIC_DEPS astra::rcutils`，
  没有任何 `astra::rcl` / `astra::rmw` / `astra::logging` / `astra::clock` 链接项。
- 允许被谁依赖：`astra_rclcpp`、`astra_components`、`astra_tools`（见 §3 之外的上游模块）。
- 明确不允许：本模块**不得**依赖 `astra_logging`（否则把「日志实现」绑到了工具层）、不得依赖任何
  DDS 后端（否则工具层被厂商锁死）。

## 3. 对外接口契约

### 3.0 通用约定（对全部头文件生效）

- 头文件位于 `astra_rcpputils/include/astra/rcpputils/`，全部自包含，由 `astra_add_header_check` 逐个单独编译成 TU 强制。
- 命名空间 `astra::rcpputils`；类 `PascalCase`、函数 `snake_case`、私有成员 `snake_case_`、宏 `ASTRA_*`。
- **异常策略**：C++ 接口在「可恢复的参数/资源/系统调用失败」时抛 `std::runtime_error`（或其派生）；
  参数语义非法且属于调用方 bug 的（空线程名）抛 `std::invalid_argument`。**绝不**抛裸 `int`/`const char*`、
  也绝不返回「错误码 + 别忘了检查」的组合。每个抛异常的接口都在 §3.x 与 §5 写明异常类型与消息格式。
- **错误状态不被吞掉**：本模块在抛异常前不清空 `astra_rcutils` 的线程局部错误状态，调用方 `catch` 后仍可读取原文。
- **内存所有权**：所有返回 `std::string`/`std::vector` 的接口返回自持有对象；`path_join` 内部用
  `astra_rcutils_get_default_allocator()` 申请、返回前用同一分配器释放，调用方看不到 C 内存。
- **线程安全**：默认「同一对象不可并发访问」。无状态函数（`strings.hpp` 全部、`scope_guard`、
  `asserts`、`exceptions`、`path_*`、`read/write_text_file`）可并发调用；`thread_name` 只作用于调用线程；
  `SharedLibrary` 实例的非 const 成员由调用方串行化。
- **header-only / .cc 划分**：纯标准库逻辑（`scope_guard`、`strings`、`asserts`）全部 inline 在头文件；
  需要 rcutils 符号、POSIX 系统调用或异常消息拼装的（`exceptions`、`filesystem`、`shared_library`、
  `thread_name`）放在 `.cc`，保证库目标有真实编译单元（4 个）。

### 3.1 头文件清单

| 头文件                                  | 提供的公开内容                                                                               | 实现位置                                     | 自包含 include                                                                                    |
|--------------------------------------|---------------------------------------------------------------------------------------|------------------------------------------|------------------------------------------------------------------------------------------------|
| `astra/rcpputils/scope_guard.hpp`    | `ScopeGuard<Callable>`、`make_scope_guard`                                             | header-only                              | `<type_traits>`、`<utility>`                                                                    |
| `astra/rcpputils/strings.hpp`        | `split`/`join`/`trim`/`ltrim`/`rtrim`/`find_and_replace`/`starts_with`/`ends_with`    | header-only                              | `<cctype>`、`<cstddef>`、`<string>`、`<string_view>`、`<vector>`                                   |
| `astra/rcpputils/filesystem.hpp`     | `path_exists`/`is_directory`/`is_file`/`read_text_file`/`write_text_file`/`path_join` | `src/filesystem.cc`                      | `<string>`                                                                                     |
| `astra/rcpputils/shared_library.hpp` | `SharedLibrary`（含模板 `get_symbol<T>`）                                                  | 构造/析构/移动在 `src/shared_library.cc`，模板在头文件 | `rcutils/shared_library.hpp`、`rcutils/types.hpp`、`exceptions.hpp`、`<string>`                   |
| `astra/rcpputils/exceptions.hpp`     | `throw_from_rcutils_ret`、`ensure_ok`                                                  | `src/exceptions.cc`                      | `rcutils/error_handling.hpp`、`rcutils/types.hpp`                                               |
| `astra/rcpputils/thread_name.hpp`    | `set_thread_name`、`get_thread_name`                                                   | `src/thread_name.cc`                     | `<string>`                                                                                     |
| `astra/rcpputils/asserts.hpp`        | `ASTRA_CHECK`、`ASTRA_CHECK_OK`（+ `detail::CheckFailure`、`detail::error_state_text`）   | header-only                              | `<cstdio>`、`<cstdlib>`、`<sstream>`、`<string>`、`rcutils/error_handling.hpp`、`rcutils/types.hpp` |

### 3.2 scope_guard.hpp

```cpp
template <typename Callable>
class ScopeGuard {
 public:
  explicit ScopeGuard(Callable callable);
  ScopeGuard(ScopeGuard&& other) noexcept(std::is_nothrow_move_constructible<Callable>::value);
  ScopeGuard& operator=(ScopeGuard&&) = delete;
  ScopeGuard(const ScopeGuard&) = delete;
  ScopeGuard& operator=(const ScopeGuard&) = delete;
  ~ScopeGuard();
  void dismiss() noexcept;
 private:
  Callable callable_;
  bool dismissed_;
};

template <typename Callable>
ScopeGuard<std::decay_t<Callable>> make_scope_guard(Callable&& callable);
```

**不变量**：可调用对象在守卫生命周期内**最多被执行一次**，且只在「未 dismiss 且未被移走」的析构路径执行。

| 操作                 | 前置条件             | 后置条件 / 错误路径                                                                                    |
|--------------------|------------------|------------------------------------------------------------------------------------------------|
| 构造                 | `Callable` 可移动构造 | `dismissed_ == false`；构造本身可抛（异常原样传播，未接管任何资源）                                                   |
| 移动构造               | `other` 可移动      | 接管 `other.callable_`，把 `other.dismissed_` 置 true，因此 `other` 析构**不执行**；`noexcept` 条件见上          |
| 析构                 | 无                | 未 dismiss 时调用 `callable_()`；析构按 C++ 规则隐式 `noexcept`，若 `callable()` 抛异常则 `std::terminate()`（§5） |
| `dismiss()`        | 无                | `noexcept`，之后析构不再执行 callable；可重复调用                                                             |
| 拷贝                 | 不允许              | 拷贝构造/拷贝赋值 `= delete`（否则同一清理动作会执行两次）                                                            |
| 移动赋值               | 不允许              | `= delete`：赋给一个仍活跃的守卫需要「先执行还是先丢弃」的产品决策，本模块不提供                                                  |
| `make_scope_guard` | 无                | 返回 `ScopeGuard<std::decay_t<Callable>>`，按值捕获（引用语义用 lambda 的 `[&]` 表达）                          |

### 3.3 strings.hpp（全部 `inline`）

```cpp
std::vector<std::string> split(const std::string& input, char delimiter);
std::string join(const std::vector<std::string>& parts, const std::string& delimiter);
std::string trim(const std::string& text);
std::string ltrim(const std::string& text);
std::string rtrim(const std::string& text);
void find_and_replace(std::string& text, const std::string& from, const std::string& to);
bool starts_with(std::string_view text, std::string_view prefix);
bool ends_with(std::string_view text, std::string_view suffix);
```

| 函数                        | 语义                                                                | 边界与错误路径                                                                                                                                         |
|---------------------------|-------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------|
| `split`                   | 在**每个** `delimiter` 处切分，**保留空段**                                  | 空串 → `{""}`（1 个空段）；`","` → `{"",""}`；`"a,,b,"` → `{"a","","b",""}`；不抛（除 `bad_alloc`）。与 `join` 构成不变量：`join(split(s, d), std::string(1, d)) == s` |
| `join`                    | 在相邻元素间插入 `delimiter`                                              | 空列表 → `""`；单元素原样返回；不抛（除 `bad_alloc`）                                                                                                            |
| `trim`/`ltrim`/`rtrim`    | 删除两侧/左侧/右侧空白（`std::isspace`，C locale：空格、`\t`、`\n`、`\v`、`\f`、`\r`） | 返回新串，不修改入参；全空白 → `""`；内部空白保留                                                                                                                    |
| `find_and_replace`        | 从左到右替换**全部不重叠**出现                                                 | `from` 为空 → 立即返回，`text` 不变；`to` 含 `from` 时不会死循环（替换后游标跳过 `to.size()`）；原地修改 `text`                                                                |
| `starts_with`/`ends_with` | `string_view` 语义前缀/后缀判断                                           | 空前后缀恒真；前后缀长于本体恒假；不分配内存；不抛                                                                                                                       |

说明：`std::string_view` 参数让 `const char*`、`std::string`、`std::string_view` 都能直接传入，且不产生临时
`std::string` 拷贝（§6 的 `static_assert`/单测守住「不改签名仍支持三者」）。

### 3.4 filesystem.hpp

```cpp
bool path_exists(const std::string& path);
bool is_directory(const std::string& path);
bool is_file(const std::string& path);
void read_text_file(const std::string& path, std::string* out);
void write_text_file(const std::string& path, const std::string& content);
std::string path_join(const std::string& left, const std::string& right);
```

| 函数                | 前置条件             | 后置条件                                                                                               | 错误路径（异常类型 + 消息格式）                                                                                                                                                                                                                                                           |
|-------------------|------------------|----------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `path_exists`     | 任意路径             | 返回是否可 `stat`                                                                                       | 路径不存在 → 返回 `false`（**不是错误**）；`stat` 因 EACCES 等失败 → `std::runtime_error`，消息 = rcutils 错误状态原文，形如 `filesystem.cc:61: astra_rcutils_exists: stat('/x') failed: Permission denied`                                                                                               |
| `is_directory`    | 同上               | 存在且是目录 → `true`                                                                                    | 同上；不存在或类型不符 → `false`                                                                                                                                                                                                                                                       |
| `is_file`         | 同上               | 存在且是普通文件 → `true`                                                                                  | 同上；不存在或类型不符 → `false`                                                                                                                                                                                                                                                       |
| `read_text_file`  | `out != nullptr` | `*out` = 文件全部字节（二进制安全，无文本模式转换）；成功时 `*out` 覆盖旧值                                                     | `out == nullptr` → `std::runtime_error("read_text_file: 'out' must not be null")`；`open`/`read` 失败 → `std::runtime_error("read_text_file: open('<path>') failed: <strerror> (errno=<n>)")`；失败时 `*out` 已被清空，不留半截内容                                                           |
| `write_text_file` | 任意内容（可含 `'\\0'`） | 文件被创建或截断，内容逐字节写入，权限 0644；`close` 的错误也会检查                                                           | `open`/`write`/`close` 失败 → `std::runtime_error("write_text_file: <operation> failed: <strerror> (errno=<n>)")`，`<operation>` 形如 `open('<path>')`、`write('<path>')`、`close('<path>')`；`write` 返回 0 → `std::runtime_error("write_text_file: write('<path>') wrote 0 bytes")` |
| `path_join`       | 任意两个路径           | 复用 `astra_rcutils_join_path` 语义：任一侧为空则原样返回另一侧（两侧都空 → `""`）；只有一侧带 `/` 则复用之；两侧都带则丢弃右侧的前导 `/`；其余字符不规整 | 默认分配器失败或长度溢出 → `std::runtime_error`，消息 = rcutils 错误状态原文，形如 `ASTRA_RCUTILS_RET_BAD_ALLOC: filesystem.cc:183: astra_rcutils_join_path: failed to allocate 11 bytes`                                                                                                           |

`path_join` 的 rcutils 语义表（与 `astra_rcutils` 单测一致，本模块 §7 再测一遍）：

```text
("a", "b")   -> "a/b"      ("a/", "b")  -> "a/b"
("a", "/b")  -> "a/b"      ("a/", "/b") -> "a/b"
("", "b")    -> "b"        ("a", "")    -> "a"
("", "")     -> ""
```

### 3.5 shared_library.hpp

```cpp
class SharedLibrary {
 public:
  explicit SharedLibrary(const std::string& library_path);
  SharedLibrary(SharedLibrary&& other) noexcept;
  SharedLibrary& operator=(SharedLibrary&& other) noexcept;
  ~SharedLibrary();
  SharedLibrary(const SharedLibrary&) = delete;
  SharedLibrary& operator=(const SharedLibrary&) = delete;

  template <typename T>
  T get_symbol(const std::string& symbol_name);
 private:
  astra_rcutils_shared_library_t library_;  // 私有，不暴露
};
```

**状态机**（`library_.impl == nullptr` 表示「空」，否则内部 `handle == nullptr` 表示「已初始化未加载」）：

```text
[空] --构造成功--> [已加载] --析构/移动赋值--> [空]
  |                    ^
  +--构造失败(throw)---+
```

| 成员              | 行为                                                                | 错误路径（异常类型 + 消息格式）                                                                                                                                                                                                                                                                          |
|-----------------|-------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| 构造              | `init` 后 `load(path)`（`dlopen(RTLD_NOW \| RTLD_LOCAL)`），成功即「已加载」  | `init` 或 `load` 失败 → 先 `fini` 释放内部句柄再 `throw std::runtime_error`，消息 = `"<RET 名>: <错误状态原文>"`，即 `ASTRA_RCUTILS_RET_ERROR: shared_library.cc:87: astra_rcutils_shared_library_load: dlopen('/x/libnope.so') failed: /x/libnope.so: cannot open shared object file: No such file or directory` |
| 移动构造            | 接管句柄，源对象复位为 `{nullptr}`                                           | `noexcept`；源对象析构不会 `dlclose` 已转移的句柄                                                                                                                                                                                                                                                        |
| 移动赋值            | 先 `fini` 目标已有句柄，再接管                                               | `noexcept`；自赋值是 no-op；`dlclose` 失败被丢弃（句柄泄漏但不重复释放）                                                                                                                                                                                                                                          |
| 析构              | `astra_rcutils_shared_library_fini`（内部先 unload 再释放句柄），对空对象是 no-op | 析构不抛；`dlclose` 失败无法上报，被丢弃（§5）                                                                                                                                                                                                                                                              |
| `get_symbol<T>` | 在已加载库中 `dlsym`，`reinterpret_cast` 成 `T` 返回（`T` 通常是函数指针）           | 已被移走/未初始化的对象 → `std::runtime_error("ASTRA_RCUTILS_RET_INVALID_STATE: ... library is not initialized")`；已初始化未加载 → 同码但文本为 `library is not loaded`；符号不存在 → `std::runtime_error("ASTRA_RCUTILS_RET_NOT_FOUND: ... dlsym('<name>') failed: <undefined symbol: <name>>")`；消息恒含符号名                |

线程安全：同一实例的 `get_symbol` 与析构不得并发；不同实例互不影响（`dl*` 本身线程安全）。

### 3.6 exceptions.hpp

```cpp
[[noreturn]] void throw_from_rcutils_ret(astra_rcutils_ret_t ret);
void ensure_ok(astra_rcutils_ret_t ret);
```

| 函数                       | 行为                                   | 异常与消息格式                                                                                                                                                                                                                                                                                      |
|--------------------------|--------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `throw_from_rcutils_ret` | 无条件抛 `std::runtime_error`            | `"<astra_rcutils_ret_to_string(ret)>: <当前线程错误状态原文>"`；错误状态为空时第二段是固定文本 `<no error state set>`。示例：`ASTRA_RCUTILS_RET_NULL_ARGUMENT: string.cc:37: astra_rcutils_strdup: 'string' must not be null`。传 `ASTRA_RCUTILS_RET_OK` 属于调用方 bug，仍会抛（消息以 `ASTRA_RCUTILS_RET_OK: ` 开头），保证 `[[noreturn]]` 语义 |
| `ensure_ok`              | `ret == ASTRA_RCUTILS_RET_OK` 时什么都不做 | 否则等价于 `throw_from_rcutils_ret(ret)`                                                                                                                                                                                                                                                          |

错误状态在抛出前后**不被清空**，`catch` 之后仍可读取原文（由 `test_exceptions.cc` 的
`ErrorStateSurvivesTheThrow` 守住）。

### 3.7 thread_name.hpp

```cpp
void set_thread_name(const std::string& name);
std::string get_thread_name();
```

| 函数                | 前置条件      | 后置条件                                                                 | 错误路径（异常类型 + 消息格式）                                                                                                                                                                                            |
|-------------------|-----------|----------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `set_thread_name` | `name` 非空 | 给**调用线程**命名；按**字节**截断到前 15 字节（Linux 上限 16 字节含 `NUL`）；多字节 UTF-8 可能被截断 | 空串 → `std::invalid_argument("set_thread_name: 'name' must not be empty")`；`pthread_setname_np` 返回非 0 → `std::runtime_error("set_thread_name: pthread_setname_np('<截断后名字>') failed: <strerror> (error=<n>)")` |
| `get_thread_name` | 无         | 返回调用线程当前名字（最多 15 字节；从未命名的线程返回平台默认名）                                  | `pthread_getname_np` 返回非 0 → `std::runtime_error("get_thread_name: pthread_getname_np failed: <strerror> (error=<n>)")`                                                                                      |

说明：`pthread_*` 返回错误号而非设置 `errno`，因此消息里写 `(error=<n>)`。

### 3.8 asserts.hpp

```cpp
namespace astra::rcpputils::detail {
  std::string error_state_text();                 // inline，错误状态原文或 <no error state set>
  class CheckFailure {                            // inline，析构时打印并 std::abort()
   public:
    CheckFailure(const char* file, int line, const char* condition);
    template <typename Value> CheckFailure& operator<<(const Value& value);
  };
}
#define ASTRA_CHECK(condition, message)  /* message 是流表达式 */
#define ASTRA_CHECK_OK(ret)
```

| 宏                                 | 触发条件                          | 失败动作                                            | 输出格式（stderr）                                                                                                             |
|-----------------------------------|-------------------------------|-------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------|
| `ASTRA_CHECK(condition, message)` | `!(condition)`                | `std::fprintf` + `std::fflush` + `std::abort()` | `"<file>:<line>: ASTRA_CHECK failed: <#condition>: <message>\n"`；`message` 可为字符串字面量（`"x must be > 0"`）或流表达式（`"x=" << x`） |
| `ASTRA_CHECK_OK(ret)`             | `ret != ASTRA_RCUTILS_RET_OK` | 同上                                              | `"<file>:<line>: ASTRA_CHECK failed: <#ret>: <RET 名>: <错误状态原文或 <no error state set>>\n"`                                 |

- **Release 不编译掉**：两个宏都不依赖 `NDEBUG`（`test_asserts.cc` 在文件顶部用 `#error` 守住宏存在）。
- **不抛异常**：这是进程级终止，不做栈展开，所以「可恢复错误必须用返回码/异常」；宏只用于违反不变量、
  不可能为空的指针、越界枚举这类编程错误。
- `condition` 只求值一次，且包含在 `do { } while (0)` 里，可安全用于 `if` 分支而不产生悬垂 `else`。

## 4. 内部结构

### 4.1 文件划分

| 文件                                           | 职责                                           | 提供的符号                                       |
|----------------------------------------------|----------------------------------------------|---------------------------------------------|
| `include/astra/rcpputils/scope_guard.hpp`    | 作用域守卫模板                                      | `ScopeGuard`、`make_scope_guard`             |
| `include/astra/rcpputils/strings.hpp`        | 字符串工具（inline）                                | §3.3 的 8 个函数                                |
| `include/astra/rcpputils/filesystem.hpp`     | 文件/路径声明                                      | §3.4 的 6 个函数                                |
| `include/astra/rcpputils/shared_library.hpp` | 动态库 RAII 声明 + 模板                             | `SharedLibrary`、`get_symbol<T>`             |
| `include/astra/rcpputils/exceptions.hpp`     | 错误码→异常声明                                     | §3.6 的 2 个函数                                |
| `include/astra/rcpputils/thread_name.hpp`    | 线程名声明                                        | §3.7 的 2 个函数                                |
| `include/astra/rcpputils/asserts.hpp`        | 断言宏与 stderr 诊断                               | §3.8 的 2 个宏                                 |
| `src/exceptions.cc`                          | 拼装 `"<RET>: <state>"` 消息                     | `throw_from_rcutils_ret`、`ensure_ok`        |
| `src/filesystem.cc`                          | rcutils 查询包装 + POSIX 整文件读写 + `path_join`     | §3.4 的 6 个函数                                |
| `src/shared_library.cc`                      | `SharedLibrary` 构造/移动/析构                     | `SharedLibrary` 的 4 个非模板成员                  |
| `src/thread_name.cc`                         | `pthread_setname_np`/`pthread_getname_np` 包装 | §3.7 的 2 个函数                                |
| `test/test_plugin.c`                         | 供 `SharedLibrary` 单测 dlopen 的真实 `.so`        | `astra_rcpputils_test_plugin_add`（测试专用，不安装） |

### 4.2 关键实现

**（1）`read_text_file` 的 fd 生命周期**：用本模块自己的 `make_scope_guard` 关闭 fd，因此
`std::string::append` 抛 `bad_alloc` 时 fd 不会泄漏：

```text
fd = open(path)                 // 失败 -> throw（含 errno）
guard = make_scope_guard(close(fd))
loop: read(4096)                // EINTR 重试；<0 -> throw；==0 -> 结束
*out = std::move(content)       // 只在完整读取后提交
return                          // guard 析构关闭 fd
```

**（2）`write_text_file` 的 close 顺序**：`close()` 可能是唯一报告 `ENOSPC` 的调用，所以
「`close` → 记录 errno → `guard.dismiss()` → 按结果抛」；先 dismiss 再抛会让 guard 二次 `close` 一个
可能已被复用的 fd 编号。

**（3）`path_join` 的 C 内存**：`astra_rcutils_join_path` 产出 `char*` 后，用
`try { result.assign(joined); } catch (...) { deallocate; throw; } deallocate;` 保证异常路径也释放。

**（4）`SharedLibrary` 的失败清理**：构造函数失败时先 `fini` 再抛，否则「已 init 未 load」的
`impl` 分配会随抛异常泄漏（构造函数抛异常时析构函数不会执行）。

**（5）`CheckFailure` 的「临时对象即终止」惯用法**：宏构造临时对象 → 流式写入消息 → 全表达式结束析构 →
打印并 `abort()`。这样既能保留调用点 `__FILE__`/`__LINE__`，又允许 `message` 是任意流表达式。

**（6）`split` 的实现保证**：单次线性扫描 + `find`/`substr`，空段来自「`find` 返回位置等于当前起点」，
不依赖 `std::stringstream`（后者会丢掉尾部空段，破坏 §3.3 的 `join∘split` 不变量）。

### 4.3 生命周期与状态机

- `ScopeGuard`：`活跃` →（析构/移动）→ `已消费`；`dismiss()` 走 `活跃` → `已抑制`，两条路径都不会二次执行。
- `SharedLibrary`：`空` / `已加载` 两个稳定状态（中间态 `已初始化未加载` 只存在于构造函数内部）；
  `get_symbol` 只在 `已加载` 合法。
- 其余接口是无状态函数调用。

## 5. 失败与边界

| 场景                                              | 处理                                                                                        |
|-------------------------------------------------|-------------------------------------------------------------------------------------------|
| `read_text_file(path, nullptr)`                 | `std::runtime_error("read_text_file: 'out' must not be null")`，不 deref                    |
| 文件不存在（读）                                        | `std::runtime_error`，消息含函数名、路径、`strerror(ENOENT)` 与 `errno=2`                             |
| 文件不存在（写，父目录缺失）                                  | `std::runtime_error`，消息含 `open('<path>') failed` 与 errno 文本                               |
| `read` 中途失败                                     | `*out` 保持已清空状态，不返回半截内容；fd 由 guard 关闭                                                      |
| `write` 返回 0（无进展）                               | 抛异常而不是死循环                                                                                 |
| `close()` 失败（写路径）                               | 抛异常；guard 已 dismiss，不会二次 close                                                            |
| `std::bad_alloc`（`split`/`join`/`path_join` 内部） | 原样传播 `std::bad_alloc`；`path_join` 已释放 C 内存；fd 由 guard 关闭                                  |
| `path_exists` 遇到 EACCES 等非 ENOENT 错误            | 抛 `std::runtime_error`（rcutils 错误状态原文），不把「无权限」伪装成「不存在」                                    |
| 对已被移走的 `SharedLibrary` 调 `get_symbol`           | `std::runtime_error`，消息 `ASTRA_RCUTILS_RET_INVALID_STATE: ... library is not initialized` |
| 构造 `SharedLibrary` 失败                           | 先 `fini` 再抛，无泄漏；对象不存在，不触发析构                                                               |
| `dlclose` 失败（析构/移动赋值）                           | 无异常可抛，丢弃错误；内部 `impl` 因 rcutils `fini` 的「先 unload 成功才释放」策略而保留，属已知小泄漏（仅当 `dlclose` 自身失败）    |
| `ScopeGuard` 的 callable 抛异常                     | 若在正常退出路径：异常传播（不 `abort`）；若在栈展开期间：`std::terminate()`。守卫不吞异常                                |
| `ScopeGuard` 移动赋值                               | 编译期不可用（`= delete`），不存在「已活跃守卫被覆盖」的歧义                                                       |
| 同一对象并发访问                                        | 不加锁；文档声明由调用方串行化（§3.0）。错误状态本身是线程局部的，跨线程互不干扰                                                |
| `set_thread_name("")`                           | `std::invalid_argument`，不调用 pthread                                                       |
| 名字超过 15 字节                                      | 截断到 15 字节后调用 pthread，不产生 `ERANGE`                                                         |
| `ASTRA_CHECK` 失败                                | 打印 `file:line` + 消息到 stderr，`std::abort()`（`SIGABRT`），不展开栈、不抛异常                           |
| 错误状态为空时抛异常                                      | 消息第二段为固定文本 `<no error state set>`，不会出现空尾巴                                                 |

清理顺序与幂等性：

1. `read_text_file`：先清空输出 → 打开 fd → 读 → 提交 → guard 关闭 fd（任何退出路径都只关闭一次）。
2. `write_text_file`：写完后显式 close 并检查 → dismiss guard → 按 close 结果抛或不抛。
3. `SharedLibrary`：构造失败时 `fini`；移动后源对象复位为 `{nullptr}`，其析构是 no-op；`fini` 本身对空对象幂等。

## 6. 扩展点

| 扩展                              | 改动位置                                             | 不变量（守住方式）                                   |
|---------------------------------|--------------------------------------------------|---------------------------------------------|
| 新增字符串工具                         | `strings.hpp` 追加 `inline` 函数                     | 「新增工具不改已有工具行为」由既有 `strings` 单测锁定；且不引入新头文件依赖 |
| 新增文件操作（`file_size`/`exists` 变体） | `filesystem.{hpp,cc}` 追加函数                       | 不改 `path_join` 语义（`PathJoinTest` 锁定）        |
| 新增断言形式（如 `ASTRA_CHECK_NE`）      | `asserts.hpp` 追加宏，复用 `CheckFailure`              | 「断言失败必 abort」由 `EXPECT_DEATH` 用例锁定          |
| 移植线程名到 Windows/macOS            | `thread_name.cc` 内部 `#if` 分支                     | 公开签名与「截断 15 字节 / 失败抛」语义不变                   |
| 更换 dlopen flags（`RTLD_LAZY` 等）  | `astra_rcutils` 的 `shared_library.cc`（**不在本模块**） | 本模块只承诺「构造成功即可 `get_symbol`」                 |
| 更换默认分配器（内存池）                    | 调用 `astra_rcutils_set_default_allocator`，本模块不改   | `path_join` 始终「用当前默认分配器申请并释放」               |
| 新增可调用对象形式（`std::function`）      | 无需改 `ScopeGuard`：模板已接受任何可调用类型                    | —                                           |

明确写出的不变量：

1. **新增 X 不需要修改 Y**：新增字符串/文件工具不需要修改 `scope_guard`、`exceptions`、`asserts`、
   `thread_name`、`shared_library` 的任何代码。
2. **新增错误码不需要改本模块**：`throw_from_rcutils_ret` 用 `astra_rcutils_ret_to_string` 动态取名，
   追加枚举值后本模块代码零改动（消息自然带上新名字）。
3. **新增可调用类型不需要改 `ScopeGuard`**：模板化 `Callable`，不依赖 `std::function`，零堆分配。
4. 上述 1–3 由「既有单测不改仍全绿」+ `strings` 的 `string_view` 用例守住。

## 7. 测试策略

### 7.1 单元测试（gtest，`astra_rcpputils/test/`）

共 7 个可执行文件 / 43 个用例，CTest 名 `astra_rcpputils.<name>`。

| CTest 名 / 文件                                                | 用例                                                          | 断言的不变量                                                                                             |
|-------------------------------------------------------------|-------------------------------------------------------------|----------------------------------------------------------------------------------------------------|
| `astra_rcpputils.scope_guard` / `test_scope_guard.cc`       | `RunsOnceOnNormalExit`                                      | 正常离开作用域执行 1 次（计数 0 → 1）                                                                            |
|                                                             | `RunsOnceOnEarlyReturn`                                     | 函数提前 `return` 时仍执行 1 次                                                                             |
|                                                             | `RunsOnceWhenAnExceptionEscapes`                            | 异常穿过作用域时执行 1 次，异常继续传播                                                                              |
|                                                             | `DismissSkipsTheCallable`                                   | `dismiss()` 后计数保持 0                                                                                |
|                                                             | `MoveTransfersTheObligation`                                | 移动后**只有**目标对象执行 1 次，源对象不执行                                                                         |
|                                                             | `CallableMayCaptureStateByReference`                        | 引用捕获可见（5 → 42）                                                                                     |
| `astra_rcpputils.strings` / `test_strings.cc`               | `SplitKeepsEveryEmptySegment`                               | 空串 → 1 个空段；`","` → 2 个空段；连续/尾部/首部分隔符全保留                                                            |
|                                                             | `SplitPreservesInnerWhitespaceAndOtherDelimiters`           | 只按给定字符切，不 trim                                                                                     |
|                                                             | `SplitAndJoinRoundTrip`                                     | `join(split(s,','), ",") == s`（6 组含空串）                                                             |
|                                                             | `JoinHandlesEmptyAndSingleElement`                          | 空列表 → `""`；单元素无分隔符                                                                                 |
|                                                             | `TrimVariants`                                              | `\t\n\r` 等全部算空白；全空白 → `""`；内部空格保留                                                                  |
|                                                             | `FindAndReplaceReplacesEveryOccurrence`                     | 全部替换；`to` 含 `from` 不重复展开；删除型替换                                                                     |
|                                                             | `FindAndReplaceEmptyFromIsANoOp`                            | 空 `from` 与「无匹配」都不改串                                                                                |
|                                                             | `StartsAndEndsWithUseStringViewSemantics`                   | 空前后缀为真；超长前后缀为假；`string_view` 入参可用                                                                  |
| `astra_rcpputils.filesystem` / `test_filesystem.cc`         | `PathJoinTest.ReusesRcutilsSemantics`                       | §3.4 的 7 组边界                                                                                       |
|                                                             | `FilesystemTest.ClassifiesPaths`                            | 目录/文件/不存在三态下三个查询的返回值                                                                               |
|                                                             | `FilesystemTest.WriteThenReadRoundTrip`                     | 含 `'\0'` 的内容逐字节往返；再写空串覆盖（截断）                                                                       |
|                                                             | `FilesystemTest.ReadMissingFileThrowsWithErrnoText`         | 不存在 → 抛；消息含 `read_text_file`、路径、`strerror(ENOENT)`、`errno=`                                        |
|                                                             | `FilesystemTest.FailedReadClearsTheOutput`                  | 失败后 `*out` 为空，不留半截                                                                                 |
|                                                             | `FilesystemTest.WriteToMissingDirectoryThrowsWithErrnoText` | 父目录缺失 → 抛；消息含 `write_text_file`、路径与 errno 文本                                                       |
|                                                             | `PathJoinTest.AllocationFailureThrows`                      | 注入失败默认分配器 → 抛 `BAD_ALLOC`（消息含 `astra_rcutils_join_path`），用例结束用 `ScopeGuard` 恢复原分配器                 |
|                                                             | `ReadTextFileTest.RejectsNullOutput`                        | `nullptr` 输出 → 抛 `std::runtime_error`                                                              |
| `astra_rcpputils.exceptions` / `test_exceptions.cc`         | `MessageContainsRetNameAndErrorStateText`                   | 消息以 `ASTRA_RCUTILS_RET_BAD_ALLOC: ` 开头，并含 `file:line` 与错误状态原文                                      |
|                                                             | `MissingErrorStateIsNamed`                                  | 无错误状态 → `"<RET>: <no error state set>"`                                                            |
|                                                             | `ThrowFromOkStillThrows`                                    | 传 `OK` 仍抛（`[[noreturn]]`）                                                                          |
|                                                             | `ErrorStateSurvivesTheThrow`                                | `catch` 后错误状态仍可读                                                                                   |
|                                                             | `EnsureOkIgnoresSuccess`                                    | `OK` 不抛                                                                                            |
|                                                             | `EnsureOkThrowsWithTheRealErrorState`                       | 真实 rcutils 失败（`strdup(nullptr)`）→ `NULL_ARGUMENT` 且消息含函数名                                          |
| `astra_rcpputils.thread_name` / `test_thread_name.cc`       | `SetAndGetRoundTrip`                                        | 短名字往返一致                                                                                            |
|                                                             | `FifteenByteNameIsPreserved`                                | 恰好 15 字节不被截断                                                                                       |
|                                                             | `LongNameIsTruncatedToFifteenBytes`                         | 20 字节 → `get` 返回前 15 字节（长度 15，末字符 `'e'`）                                                           |
|                                                             | `EmptyNameIsRejected`                                       | 空串 → `std::invalid_argument`                                                                       |
|                                                             | `NameIsPerThread`                                           | 子线程名字独立，主线程名字不受影响                                                                                  |
| `astra_rcpputils.asserts` / `test_asserts.cc`               | `CheckPassesWhenTheConditionHolds`                          | 条件成立不终止                                                                                            |
|                                                             | `FailureAbortsWithFileLineConditionAndMessage`              | `EXPECT_DEATH`：stderr 含 `test_asserts.cc:<line>: ASTRA_CHECK failed: 1 == 2: arithmetic is broken` |
|                                                             | `MessageMayBeAStreamExpression`                             | `"value=" << 42` 被拼进消息                                                                             |
|                                                             | `CheckOkAbortsWithRetNameAndErrorState`                     | `EXPECT_DEATH`：消息同时含 RET 名与错误状态原文                                                                  |
|                                                             | `CheckOkPassesForEverySuccessValue`                         | `OK` 不终止                                                                                           |
| `astra_rcpputils.shared_library` / `test_shared_library.cc` | `LoadsAndResolvesSymbol`                                    | 真实 `.so` 载入，符号可调用（2+3==5）                                                                          |
|                                                             | `LoadFailureThrowsWithTheLoaderText`                        | 不存在的路径 → 抛；消息含 `ASTRA_RCUTILS_RET_ERROR`、`dlopen`、路径                                               |
|                                                             | `MissingSymbolThrowsWithTheSymbolName`                      | 缺符号 → 抛；消息含 `NOT_FOUND`、符号名、`dlsym`                                                                |
|                                                             | `MoveConstructionTransfersOwnership`                        | 移动后目标可解析符号；源对象 `get_symbol` 抛 `INVALID_STATE`                                                      |
|                                                             | `MoveAssignmentFinalizesThePreviousLibrary`                 | 移动赋值后目标可用、源对象为空                                                                                    |

### 7.2 契约测试

- **头文件自包含**：`astra_add_header_check(MODULE astra_rcpputils)` 把 `include/` 下 7 个头文件各编译成一个
  TU（`header_self_containment/0..6.cc`），缺 `#include` 或漏前置声明立即编译失败。
- **§3 与实现一一对应**：`nm` 导出的 14 个非模板符号全部在 §3 中出现，§3 中的每个非模板、非 inline
  符号都能在库里找到（§8.2 给出命令）。
- **零警告**：`astra_target_defaults` 带 `-Wall -Wextra -Wpedantic`，全量重建日志的 `warning:` 计数必须为 0。
- **依赖方向**：库里未定义的 `astra_*` 符号只能来自 `astra_rcutils`（§8.2 的 `comm` 检查）。
- **断言不被 NDEBUG 编译掉**：`test_asserts.cc` 顶部 `#if !defined(ASTRA_CHECK) || !defined(ASTRA_CHECK_OK) #error`，
  并且死亡用例在 `RelWithDebInfo`（`-DNDEBUG`）下同样通过。

### 7.3 外部依赖 mock

| 依赖      | 手段                                                                                                                                               |
|---------|--------------------------------------------------------------------------------------------------------------------------------------------------|
| 动态库     | 构建期生成真实共享库 `astra_rcpputils_test_plugin`（`test/test_plugin.c`），测真 `dlopen`/`dlsym`；**不 mock** `libdl`                                            |
| 文件系统    | `::testing::TempDir()` + `mkdtemp` 建真实临时目录，用例结束 `rmdir`；不 mock `open/read/write`                                                                 |
| 错误状态    | 直接调用 rcutils 的 `set_error_state_with_ret` / 真实失败调用（`strdup(nullptr)`），不伪造状态结构体                                                                   |
| pthread | 真实线程（`std::thread`）验证名字的线程局部性；不 mock                                                                                                             |
| 分配失败    | 测试内实现「全部失败」的 `astra_rcutils_allocator_t`，经 `astra_rcutils_set_default_allocator` 注入，并用 `ScopeGuard` 保证恢复（`PathJoinTest.AllocationFailureThrows`） |

## 8. 验收标准

### 8.1 硬性判据

1. `cmake -S . -B build-rcpputils -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rcpputils"` 配置成功，
   无需修改顶层 `CMakeLists.txt`（D5：目录含 `CMakeLists.txt` 即被发现）。
2. `cmake --build build-rcpputils -j` 成功，且日志中 `warning:` 计数为 0。
3. `ctest --test-dir build-rcpputils -R astra_rcpputils --output-on-failure` 7/7 通过。
4. 7 个公开头文件各自被 `astra_add_header_check` 独立编译（`header_self_containment/0..6.cc` 全部进入构建）。
5. §3 与实现逐符号对应：库里 14 个导出符号（见 §8.2 输出）全部出现在 §3；§3 的 inline/模板符号
   （`split`…`ends_with`、`make_scope_guard`、`get_symbol<T>`、`ASTRA_CHECK`、`ASTRA_CHECK_OK`）由 §7 的用例覆盖。
6. 依赖方向正确：`CMakeLists.txt` 只有 `PUBLIC_DEPS astra::rcutils`；库的未定义 `astra_*` 符号全部由
   `astra_rcutils` 提供（无 `rcl`/`rmw`/`logging`/`clock` 符号）。
7. 本模块之外的文件零修改：`git status` 只显示 `astra_rcpputils/` 与 `docs/design/astra_rcpputils.md`。

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 只配置依赖链（并行开发时其它模块可能是半成品）
cmake -S . -B build-rcpputils -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rcpputils"

# 2) 全量构建 + 零警告
cmake --build build-rcpputils -j 2>&1 | tee /tmp/rcpputils_build.log
grep -c "warning:" /tmp/rcpputils_build.log     # 期望 0

# 3) 测试
ctest --test-dir build-rcpputils -R astra_rcpputils --output-on-failure

# 4) 头文件自包含（7 个 TU 必须全部编译）
ls build-rcpputils/astra_rcpputils/header_self_containment/ | wc -l   # 期望 7

# 5) 导出符号与本文 §3 对照（期望 14 行）
nm -g --defined-only build-rcpputils/astra_rcpputils/libastra_rcpputils.a \
  | grep ' T ' | awk '{print $3}' | c++filt | sort -u

# 6) 依赖方向：未定义的 astra_* 必须全部由 astra_rcutils 提供（输出里不应出现 rcl/rmw/logging/clock）
nm -u build-rcpputils/astra_rcpputils/libastra_rcpputils.a \
  | awk '{print $NF}' | grep '^astra_' | sort -u

# 7) 边界：只应有本模块与设计文档的改动
git status --porcelain | grep -v -E '^(\?\?| M) (astra_rcpputils/|docs/design/astra_rcpputils\.md)' || true
```

§8.2 第 5 步的期望输出（14 个唯一符号，与 §3 一一对应）：

```text
astra::rcpputils::ensure_ok(astra_rcutils_ret_t)                                      §3.6
astra::rcpputils::get_thread_name[abi:cxx11]()                                        §3.7
astra::rcpputils::is_directory(std::string const&)                                    §3.4
astra::rcpputils::is_file(std::string const&)                                         §3.4
astra::rcpputils::path_exists(std::string const&)                                     §3.4
astra::rcpputils::path_join(std::string const&, std::string const&)                   §3.4
astra::rcpputils::read_text_file(std::string const&, std::string*)                    §3.4
astra::rcpputils::set_thread_name(std::string const&)                                 §3.7
astra::rcpputils::SharedLibrary::operator=(astra::rcpputils::SharedLibrary&&)         §3.5
astra::rcpputils::SharedLibrary::~SharedLibrary()                                     §3.5
astra::rcpputils::SharedLibrary::SharedLibrary(astra::rcpputils::SharedLibrary&&)     §3.5
astra::rcpputils::SharedLibrary::SharedLibrary(std::string const&)                    §3.5
astra::rcpputils::throw_from_rcutils_ret(astra_rcutils_ret_t)                         §3.6
astra::rcpputils::write_text_file(std::string const&, std::string const&)             §3.4
```

注：本机 `c++filt` 会把 `std::string` 展开成 `std::__cxx11::basic_string<char, ...>`，上表按可读形式书写；
符号数量与名字以命令实际输出为准。

其余公开符号不产生静态库符号，按 §3 与 §7.1 的用例覆盖：
`ScopeGuard` 的模板成员与 `make_scope_guard`（§3.2，`scope_guard` 用例）、`get_symbol<T>`（§3.5，
`shared_library` 用例）、§3.3 的 8 个 `inline` 函数（`strings` 用例）、§3.8 的 2 个宏（`asserts` 用例）。

### 8.3 完成定义（DoD）

- 设计文档 8 节齐全，§3 与实现逐符号对应（§8.2 第 5 步可复核）。
- 7 个公开头文件全部自包含；构建零警告；7 个单测可执行文件全绿（43 个用例）。
- 模块只依赖 `astra_rcutils`；不引入第三方库；`build-rcpputils/` 用完即删。
- 本模块之外的文件未发生任何修改（`git status` 只显示 `astra_rcpputils/` 与 `docs/design/astra_rcpputils.md`）。
