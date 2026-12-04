# astra_rcutils 模块详细设计

> 状态：契约冻结稿（M1）
> 上游契约：`docs/00-system-architecture.md` §3/§4/§5/§6、`docs/01-module-design-template.md`
> 实现语言：C++17（对外为 C ABI），源文件 `.cc`，头文件 `.hpp`

## 1. 定位与边界

**一句话定位**：Astra 全仓库最底层的 C ABI 基础设施库——内存分配器、线程局部错误状态、字符串与字符串数组、时间换算、环境变量、路径查询与拼接、进程/线程标识、动态库加载。

### 1.1 做什么

1. **内存**：定义全仓库唯一的分配器结构 `astra_rcutils_allocator_t`，提供默认 libc 实现、全局默认分配器的设置/读取，以及四个
   inline 便利包装。所有需要堆内存的公开 API 都显式接收分配器，便于车载场景替换为内存池。
2. **错误**：定义错误码枚举与**线程局部**错误状态，提供格式化写入、读取、复位、错误码转字符串，以及带 `__FILE__`/`__LINE__`
   的宏。任何可失败的 C API 都通过「返回码 + 错误状态」报告故障。
3. **字符串**：`strdup` / `strndup` / 有界 `snprintf` / 格式化分配新串，全部使用显式分配器。
4. **字符串数组**：`char**` 动态数组的 init/fini/resize/append/eq，元素所有权归数组，缩容必须释放元素。
5. **操作系统抽象**：单调/系统时钟读取与秒-纳秒换算、环境变量读取、`stat` 存在性/类型查询、路径拼接、pid/tid、`dlopen`/
   `dlsym`/`dlclose` 封装。

### 1.2 不做什么

1. **不做日志、计数、诊断输出**：本模块不向 `stderr`/`stdout` 打印任何内容（`astra_logging` 负责日志；错误只进线程局部错误状态）。
2. **不做通信与 DDS 抽象**：不出现 socket、topic、participant 等任何通信概念（`astra_rmw` 及后端负责）。
3. **不做时间源/时钟抽象**：只提供「读一次系统时钟」与整数换算；可仿真时间源、跳变检测属于 `astra_clock`。
4. **不做通用容器库**：只交付字符串数组这一种被上游实际需要的结构，不引入 map/list/ringbuffer 等通用容器。
5. **不做文件 I/O 与目录遍历**：只做路径拼接、`stat` 存在性与类型查询；打开/读写/递归删除不在本期。
6. **不做线程、同步原语、进程管理的封装**：只回答「当前 pid/tid 是多少」。

### 1.3 依赖规则

- 允许依赖：C/C++ 标准库、POSIX（`clock_gettime`/`stat`/`getenv`/`getpid`/`syscall`）、`libdl`（`dlopen` 族）。
- **禁止依赖任何 Astra 模块**（含 `astra_rcpputils`、`astra_logging`），本模块必须能被单独编译、单独测试。
- 不链接任何第三方库。
- 反向：任何 Astra 模块都可以依赖本模块；本模块不得反向引用其它 Astra 模块的符号。

## 2. 依赖

| 依赖                                                                   | 用途                                                |
|----------------------------------------------------------------------|---------------------------------------------------|
| `<cstddef>`、`<cstdint>`、`<cstring>`、`<cstdlib>`                      | 基础类型、`size_t`、`memcpy`/`strlen`/`strcmp`/`malloc` |
| `<cstdarg>`、`<cstdio>`                                               | `va_list` 与 `vsnprintf`                           |
| `<ctime>` + `clock_gettime(2)`（`CLOCK_REALTIME` / `CLOCK_MONOTONIC`） | `time.hpp`                                        |
| `<sys/stat.h>` (+ `stat(2)`)                                         | `filesystem.hpp`                                  |
| `<unistd.h>`、`<sys/syscall.h>`、`SYS_gettid`                          | `process.hpp`                                     |
| `<dlfcn.h>` + `libdl`                                                | `shared_library.hpp`                              |
| `pthread_mutex_t`（`libpthread` / glibc ≥2.34 内置）                     | 保护全局默认分配器的读写                                      |
| `<new>` + `std::nothrow`                                             | 动态库句柄对象的分配（不抛异常）                                  |

依赖方向图：

```text
POSIX 运行库（libc / libdl / libpthread）
        ^
        |
  astra_rcutils          （本模块，叶子节点，不依赖任何 Astra 模块）
        ^
        |
  astra_rcpputils / astra_logging / astra_clock / astra_typesupport / astra_rmw / astra_rcl / ...
```

与 `docs/00-system-architecture.md` §3 的对齐：表中 `astra_rcutils` 的「允许依赖」为 C/C++ 标准库、「禁止依赖」为一切 Astra
模块。本设计不引入任何额外依赖；`libdl`/`libpthread` 属于 POSIX 运行库，由 CMake 的 `${CMAKE_DL_LIBS}` 与
`Threads::Threads` 提供，不构成第三方库依赖。

## 3. 对外接口契约

### 3.0 通用约定（对全部头文件生效）

- 头文件统一放在 `astra_rcutils/include/astra/rcutils/`，全部自包含（每个头文件被单独编译成 TU 必须零错误，由
  `astra_add_header_check` 强制）。
- 所有函数在 `extern "C"` 中声明与定义；不抛异常（`extern "C"` 边界内只调用 `noexcept` 的 C 函数、`new (std::nothrow)`、
  `pthread_mutex_*`）。
- 不用 STL 类型作为参数或返回值；结构体字段只用 `void*`、标量、函数指针、`char*`。
- 命名：函数 `astra_rcutils_` 前缀 + `snake_case`；类型 `astra_rcutils_*_t`；错误码 `ASTRA_RCUTILS_RET_*`；宏
  `ASTRA_RCUTILS_*`。
- **错误状态规则**：除声明为「不设置错误状态」的纯函数/便利函数外，每个返回 `astra_rcutils_ret_t` 的函数在返回非 OK
  前必须设置错误状态；成功时不得写错误状态。返回 `bool` 的判定函数与内联便利函数不写错误状态。
- **内存所有权**：所有 `char** out` 返回的新串由调用方用**同一个分配器**释放；失败时保证 `*out == nullptr`（`snprintf`
  的调用方缓冲区除外）。
- **线程安全**：默认「同一对象不可并发访问」。逐函数声明见 §3.3–§3.11。

### 3.1 头文件清单

| 头文件                                | 引入的公开内容                                                                                   | 自包含 include                         |
|------------------------------------|-------------------------------------------------------------------------------------------|-------------------------------------|
| `astra/rcutils/types.hpp`          | `astra_rcutils_ret_t`、`astra_rcutils_time_point_value_t`、`astra_rcutils_duration_value_t` | `<cstddef>`、`<cstdint>`             |
| `astra/rcutils/allocator.hpp`      | `astra_rcutils_allocator_t` 与分配器 API                                                      | `types.hpp`、`<cstddef>`             |
| `astra/rcutils/error_handling.hpp` | `astra_rcutils_error_state_t`、错误状态 API、两个宏                                                | `types.hpp`、`<cstddef>`、`<cstdint>` |
| `astra/rcutils/string.hpp`         | `strdup`/`strndup`/`snprintf`/`format_string`                                             | `allocator.hpp`、`<cstddef>`         |
| `astra/rcutils/string_array.hpp`   | `astra_rcutils_string_array_t` 与数组 API                                                    | `allocator.hpp`、`<cstddef>`         |
| `astra/rcutils/time.hpp`           | 时钟读取与秒纳秒换算                                                                                | `types.hpp`、`<cstdint>`             |
| `astra/rcutils/env.hpp`            | `get_env`                                                                                 | `allocator.hpp`                     |
| `astra/rcutils/filesystem.hpp`     | `exists`/`is_directory`/`is_file`/`join_path`                                             | `allocator.hpp`、`<cstddef>`         |
| `astra/rcutils/process.hpp`        | `get_pid`/`get_tid`                                                                       | `<cstdint>`                         |
| `astra/rcutils/shared_library.hpp` | `astra_rcutils_shared_library_t` 与加载 API                                                  | `types.hpp`                         |

### 3.2 types.hpp

```cpp
enum astra_rcutils_ret_t {
  ASTRA_RCUTILS_RET_OK = 0,
  ASTRA_RCUTILS_RET_ERROR,
  ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
  ASTRA_RCUTILS_RET_BAD_ALLOC,
  ASTRA_RCUTILS_RET_UNSUPPORTED,
  ASTRA_RCUTILS_RET_NULL_ARGUMENT,
  ASTRA_RCUTILS_RET_BUFFER_TOO_SMALL,
  ASTRA_RCUTILS_RET_NOT_FOUND,
  ASTRA_RCUTILS_RET_ALREADY_EXISTS,
  ASTRA_RCUTILS_RET_INVALID_STATE,
  ASTRA_RCUTILS_RET_TIMEOUT,
  ASTRA_RCUTILS_RET_INTERNAL_ERROR,
  ASTRA_RCUTILS_RET_COUNT,
};
typedef int64_t astra_rcutils_time_point_value_t;
typedef int64_t astra_rcutils_duration_value_t;
```

- 不变量：`ASTRA_RCUTILS_RET_OK == 0`（成功可被零初始化表示）；`ASTRA_RCUTILS_RET_COUNT` 不是有效返回码，只用于字符串表长度自检。
  `types.hpp` 使用 C++ 无作用域枚举，枚举名注入外层作用域。
- `time_point_value_t`/`duration_value_t` 单位均为**纳秒**。
- ABI：枚举按 C `int` 大小传递；不在枚举中间插入/删除值，只允许在 `ASTRA_RCUTILS_RET_COUNT` 前追加。

### 3.3 allocator.hpp

```cpp
struct astra_rcutils_allocator_t {
  void* state;
  void* (*allocate)(void* state, size_t size);
  void (*deallocate)(void* state, void* pointer);
  void* (*reallocate)(void* state, void* pointer, size_t size);
  void* (*zero_allocate)(void* state, size_t number_of_elements, size_t size_of_element);
};

astra_rcutils_allocator_t astra_rcutils_get_zero_initialized_allocator(void);
astra_rcutils_allocator_t astra_rcutils_get_default_allocator(void);
bool astra_rcutils_allocator_is_valid(const astra_rcutils_allocator_t* allocator);
astra_rcutils_ret_t astra_rcutils_set_default_allocator(const astra_rcutils_allocator_t* allocator);
const astra_rcutils_allocator_t* astra_rcutils_get_default_allocator_handle(void);

static inline void* astra_rcutils_allocate(size_t size, const astra_rcutils_allocator_t* allocator);
static inline void  astra_rcutils_deallocate(void* pointer, const astra_rcutils_allocator_t* allocator);
static inline void* astra_rcutils_reallocate(void* pointer, size_t size,
                                             const astra_rcutils_allocator_t* allocator);
static inline void* astra_rcutils_zero_allocate(size_t number_of_elements, size_t size_of_element,
                                                const astra_rcutils_allocator_t* allocator);
```

函数契约：

| 函数                               | 前置                                        | 后置                                                                          | 错误路径                                                    |
|----------------------------------|-------------------------------------------|-----------------------------------------------------------------------------|---------------------------------------------------------|
| `get_zero_initialized_allocator` | 无                                         | 返回 4 个函数指针与 `state` 全为 `nullptr` 的结构体                                       | 无（不设置错误状态）                                              |
| `get_default_allocator`          | 无                                         | 返回当前全局默认分配器的一份**拷贝**（默认实现为 `malloc/free/realloc/calloc`，`state == nullptr`） | 无（不设置错误状态；内部临界区不会失败）                                    |
| `allocator_is_valid`             | 无                                         | 4 个函数指针全部非空则 `true`，否则 `false`；`nullptr` 入参返回 `false`                       | 无（不设置错误状态）                                              |
| `set_default_allocator`          | `allocator` 非空且 `allocator_is_valid`      | 全局默认分配器被替换，后续所有未显式传分配器的 API 立即使用新实现                                         | `NULL_ARGUMENT`（空指针）、`INVALID_ARGUMENT`（结构体不完整）；均设置错误状态 |
| `get_default_allocator_handle`   | 无                                         | 返回指向全局默认分配器存储的只读指针；**地址在进程生命周期内不变**，内容为当前默认分配器                              | 无                                                       |
| `allocate`                       | `allocator` 非空且 `allocate != nullptr`     | 返回 `allocator->allocate(state, size)` 的结果                                   | 入参非法返回 `nullptr`；**不设置错误状态**                            |
| `deallocate`                     | `allocator`/`deallocate` 非空；`pointer` 可为空 | `pointer` 非空时调用 `deallocate(state, pointer)`；`pointer == nullptr` 时为 no-op  | 入参非法为 no-op；不设置错误状态                                     |
| `reallocate`                     | 同 `allocate`                              | 语义与 `realloc` 一致（`pointer == nullptr` 表示新分配，`size == 0` 由实现决定）              | 入参非法返回 `nullptr`；不设置错误状态                                |
| `zero_allocate`                  | 同 `allocate`                              | 返回 `count*size` 字节且全零的块；乘积溢出由具体实现负责（默认实现用 `calloc`，溢出返回 `nullptr`）          | 入参非法返回 `nullptr`；不设置错误状态                                |

ABI/所有权：结构体按值传参与返回，字段顺序即 ABI，只允许在末尾追加字段；`state` 原样回传给同一结构体里的回调。回调必须与 libc
语义一致、不得抛异常。内联包装器是「便利层」：它们**不写错误状态**，调用方以「是否返回 `nullptr`
」判定失败（这是错误规则的显式例外，因为它们位于头文件内且无返回值承载错误码）。

线程安全：`get_default_allocator`/`get_default_allocator_handle` 可并发调用；`set_default_allocator` 必须在单线程初始化阶段调用，
**不得与任何读取默认分配器的调用并发**（全局存储只在锁内写入，`handle` 返回的地址稳定但内容会随 set 改变）。

### 3.4 error_handling.hpp

```cpp
struct astra_rcutils_error_state_t {
  int32_t version;
  const char* message;
  size_t message_capacity;
};

void astra_rcutils_initialize_error_handling(astra_rcutils_ret_t success_ret);
void astra_rcutils_set_error_state(const char* format, ...);
void astra_rcutils_set_error_state_with_ret(astra_rcutils_ret_t ret, const char* file, size_t line,
                                            const char* format, ...);
const astra_rcutils_error_state_t* astra_rcutils_get_error_state(void);
void astra_rcutils_reset_error_state(void);
const char* astra_rcutils_ret_to_string(astra_rcutils_ret_t ret);

#define ASTRA_RCUTILS_SET_ERROR(...) \
  astra_rcutils_set_error_state_with_ret( \
    ASTRA_RCUTILS_RET_ERROR, __FILE__, __LINE__, __VA_ARGS__)
#define ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ret, ...) \
  do { \
    astra_rcutils_set_error_state_with_ret((ret), __FILE__, __LINE__, __VA_ARGS__); \
    return (ret); \
  } while (0)
```

函数契约：

| 函数                          | 前置                         | 后置                                                                                                                                              | 错误路径                                                         |
|-----------------------------|----------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------------|
| `initialize_error_handling` | 无                          | 复位**当前线程**的错误状态（`message == nullptr`、`message_capacity == 0`、`version == 1`），并把 `success_ret` 记为「成功哨兵」；重复调用安全                                   | 无返回值、不设置错误状态                                                 |
| `set_error_state`           | `format` 语义等同 `printf` 格式串 | 当前线程错误状态被置为不带文件名前缀的格式化消息；`message_capacity == 1024`                                                                                             | `format == nullptr` 时写入固定兜底消息而不是崩溃；消息超过 1023 字节时截断并保证 NUL 结尾 |
| `set_error_state_with_ret`  | 同上                         | `ret == success_ret` 时等价于 `reset_error_state()`（成功不产生错误）；否则写入 `"<file-basename>:<line>: <formatted>"`，`version == 1`、`message_capacity == 1024` | `file == nullptr` 时退化为纯格式化消息；任何入参都不崩溃                        |
| `get_error_state`           | 无                          | 返回当前线程错误状态指针（`message` 指向线程局部缓冲区或 `nullptr`）；未初始化时惰性初始化并返回「无错误」                                                                                 | 无；不崩溃                                                        |
| `reset_error_state`         | 无                          | 当前线程错误状态清空（`message == nullptr`、`message_capacity == 0`）                                                                                        | 无                                                            |
| `ret_to_string`             | 无                          | 返回错误码的稳定字符串名（如 `"ASTRA_RCUTILS_RET_BAD_ALLOC"`）；`ASTRA_RCUTILS_RET_COUNT` 与越界值返回 `"ASTRA_RCUTILS_RET_UNKNOWN"`                                  | 永不返回 `nullptr`                                               |

不变量（硬性）：

1. 错误状态是 `thread_local` 的；线程 A 的 set 不可能被线程 B 的 get 观察到，反之亦然。`initialize_error_handling` 只影响调用线程。
2. 消息缓冲上限 **1024 字节**（含结尾 NUL），任何长度的格式化输入都不得越界；截断后仍是合法 C 字符串。
3. 未调用 `initialize_error_handling` 直接 `set/get/reset` 不得崩溃（惰性初始化，`success_ret` 默认
   `ASTRA_RCUTILS_RET_OK`）。
4. `get_error_state` 返回的指针与 `message` 在下一次本线程修改错误状态（set/reset/initialize）前有效。

ABI：`astra_rcutils_error_state_t` 字段顺序冻结；`version` 当前固定为 `1`，是结构体/语义版本，升级必须递增。宏依赖
`__FILE__`/`__LINE__`，只能在 C/C++ 源文件里使用。

### 3.5 string.hpp

```cpp
astra_rcutils_ret_t astra_rcutils_strdup(const char* string,
                                         const astra_rcutils_allocator_t* allocator, char** out);
astra_rcutils_ret_t astra_rcutils_strndup(const char* string, size_t n,
                                          const astra_rcutils_allocator_t* allocator, char** out);
astra_rcutils_ret_t astra_rcutils_snprintf(char* buffer, size_t buffer_size,
                                           const char* format, ...);
astra_rcutils_ret_t astra_rcutils_format_string(const astra_rcutils_allocator_t* allocator,
                                                char** out, const char* format, ...);
```

| 函数              | 前置                                                 | 后置                                                 | 错误路径                                                                                                                                                         |
|-----------------|----------------------------------------------------|----------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `strdup`        | `string`/`allocator`/`out` 非空；`allocator_is_valid` | `*out` 指向新分配的 `strlen(string)+1` 字节副本              | `NULL_ARGUMENT`（任一指针为空）、`INVALID_ARGUMENT`（分配器不完整）、`BAD_ALLOC`（分配失败）；失败时 `*out == nullptr`                                                                   |
| `strndup`       | 同上，`n` 为最多拷贝的字节数                                   | 拷贝 `min(strlen(string), n)` 字节并补 NUL；`n == 0` 得到空串 | 同 `strdup`                                                                                                                                                   |
| `snprintf`      | `buffer`/`format` 非空，`buffer_size >= 1`            | 成功时 `buffer` 为完整格式化结果 + NUL；写入长度为 `strlen(buffer)` | `NULL_ARGUMENT`、`INVALID_ARGUMENT`（`buffer_size == 0`）、`BUFFER_TOO_SMALL`（格式化结果长度 ≥ `buffer_size`，`buffer` 仍是被截断的合法 NUL 串）、`ERROR`（`vsnprintf` 编码失败）；均设置错误状态 |
| `format_string` | `allocator`/`out`/`format` 非空且分配器有效                | `*out` 指向新分配的格式化结果，长度精确                            | 指针/分配器错误同 `strdup`，另有 `BAD_ALLOC`（分配失败）与 `ERROR`（格式化失败）；失败时 `*out == nullptr`                                                                                |

说明：`snprintf` 的返回值是错误码而不是长度——契约要求「失败/截断返回错误并设置错误状态」，成功时长度可由 `strlen(buffer)`
得到（本项目不使用 libc `snprintf` 的「返回所需长度」约定，避免调用方忽略截断）。所有 `*out` 在入口先被置为 `nullptr`
，调用方负责原有指针的所有权。

### 3.6 string_array.hpp

```cpp
struct astra_rcutils_string_array_t {
  char** data;
  size_t size;
  size_t capacity;
  astra_rcutils_allocator_t allocator;
};

astra_rcutils_string_array_t astra_rcutils_get_zero_initialized_string_array(void);
astra_rcutils_ret_t astra_rcutils_string_array_init(astra_rcutils_string_array_t* array,
                                                    const astra_rcutils_allocator_t* allocator);
astra_rcutils_ret_t astra_rcutils_string_array_fini(astra_rcutils_string_array_t* array);
astra_rcutils_ret_t astra_rcutils_string_array_resize(astra_rcutils_string_array_t* array,
                                                      size_t new_size);
astra_rcutils_ret_t astra_rcutils_string_array_append(astra_rcutils_string_array_t* array,
                                                      const char* string);
bool astra_rcutils_string_array_eq(const astra_rcutils_string_array_t* lhs,
                                   const astra_rcutils_string_array_t* rhs);
```

不变量：`0 <= size <= capacity`；`data[i] != nullptr` 当且仅当 `i < size`；`data == nullptr` 当且仅当 `capacity == 0`；
`size` 之后到 `capacity` 的槽位一律为 `nullptr`；每个元素与 `data` 都用结构体内的 `allocator` 分配。

| 函数                                  | 前置                                                                                                           | 后置                                                                                                                      | 错误路径                                                                                |
|-------------------------------------|--------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------|
| `get_zero_initialized_string_array` | 无                                                                                                            | `data=nullptr,size=0,capacity=0,allocator=zero`                                                                         | 无                                                                                   |
| `string_array_init`                 | `array` 非空且处于零初始化态（`data==nullptr && size==0 && capacity==0`，且 4 个 allocator 回调与 `state` 全为空）；`allocator` 有效 | 结构体保存分配器拷贝，size/capacity 为 0                                                                                            | `NULL_ARGUMENT`、`INVALID_ARGUMENT`（分配器无效）、`INVALID_STATE`（已初始化或非零态）；均设置错误状态         |
| `string_array_fini`                 | `array` 非空                                                                                                   | 释放全部 `size` 个元素与 `data`，结构体复位为全零（含 allocator）；对零初始化结构体调用是 no-op；**幂等**                                                  | `NULL_ARGUMENT`（数组指针为空）；已释放状态返回 OK                                                  |
| `string_array_resize`               | `array` 已 init；`new_size` 任意                                                                                 | 增长：必要时扩容（容量策略见 §4.4），新槽位全部为 `nullptr`；缩容：`[new_size, old_size)` 的每个元素立即 `deallocate`，对应槽位置 `nullptr`；`size == new_size` | `NULL_ARGUMENT`、`INVALID_STATE`（未 init）、`BAD_ALLOC`（扩容失败或字节数溢出）；均设置错误状态，失败时数组保持原状   |
| `string_array_append`               | `array` 已 init；`string` 非空                                                                                   | `string` 的副本追加为第 `size` 个元素（`strdup` 语义），`size += 1`                                                                    | `NULL_ARGUMENT`、`INVALID_STATE`、`BAD_ALLOC`/`INVALID_ARGUMENT`（副本分配失败，原数组不变）；设置错误状态 |
| `string_array_eq`                   | 无                                                                                                            | `size` 相等且逐元素 `strcmp == 0` 时 `true`；任一指针为 `nullptr` 时 `false`；从不修改数组                                                   | 无（不设置错误状态）                                                                          |

线程安全：同一数组对象不可并发修改；`eq` 在两侧数组不被并发修改时可并发调用。

### 3.7 time.hpp

```cpp
astra_rcutils_ret_t astra_rcutils_system_time_now(astra_rcutils_time_point_value_t* now);
astra_rcutils_ret_t astra_rcutils_steady_time_now(astra_rcutils_time_point_value_t* now);
astra_rcutils_ret_t astra_rcutils_nanoseconds_to_seconds(int64_t nanoseconds,
                                                         int32_t* seconds, uint32_t* nanoseconds_part);
astra_rcutils_ret_t astra_rcutils_seconds_to_nanoseconds(int32_t seconds, uint32_t nanoseconds,
                                                         int64_t* nanoseconds_out);
```

| 函数                       | 前置                      | 后置                                                                                                                   | 错误路径                                                                                   |
|--------------------------|-------------------------|----------------------------------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------|
| `system_time_now`        | `now` 非空                | `*now` = `CLOCK_REALTIME` 的纳秒值（Unix epoch 起）                                                                         | `NULL_ARGUMENT`、`ERROR`（`clock_gettime` 失败，消息含 `errno` 文本）、结果超出 int64 纳秒可表示范围时 `ERROR` |
| `steady_time_now`        | `now` 非空                | `*now` = `CLOCK_MONOTONIC` 纳秒值；**成功调用之间单调不减**（同一线程与跨线程均由内核保证，不保证严格递增）                                                | 同 `system_time_now`                                                                    |
| `nanoseconds_to_seconds` | 三个指针非空                  | 以**向下取整**拆分：`*seconds = floor(ns/1e9)`，`*nanoseconds_part = ns - seconds*1e9 ∈ [0, 1e9)`；例如 `-1` → `(-1, 999999999)` | `NULL_ARGUMENT`；秒值超出 `int32` 范围返回 `INVALID_ARGUMENT`（含范围文本）                            |
| `seconds_to_nanoseconds` | 三参数，`nanoseconds < 1e9` | `*nanoseconds_out = seconds*1e9 + nanoseconds`                                                                       | `NULL_ARGUMENT`、`INVALID_ARGUMENT`（`nanoseconds >= 1e9` 或结果溢出）；设置错误状态                  |

溢出分析（写入文档即契约）：`int32` 秒最大 `2147483647`，乘 `1e9` 约 `2.15e18 < INT64_MAX ≈ 9.22e18`，因此对合法
`(int32 seconds, uint32 nanoseconds < 1e9)` 的输入**不存在 int64 溢出**；实现仍保留显式乘积范围检查，以便未来放宽入参宽度时接口语义不变。
`nanoseconds_to_seconds` 的 `int64` 纳秒可覆盖约 ±292 年，超出 `int32` 秒时必须报错而不是静默截断。

### 3.8 env.hpp

```cpp
astra_rcutils_ret_t astra_rcutils_get_env(const char* name,
                                          const astra_rcutils_allocator_t* allocator, char** value);
```

| 条件                            | 返回                 | `*value`            |
|-------------------------------|--------------------|---------------------|
| 变量存在且非空                       | `OK`               | 新分配的副本（调用方用同一分配器释放） |
| 变量存在但为空串                      | `OK`               | 新分配的 `""`（长度 1）     |
| 变量不存在                         | `OK`               | `nullptr`（**不是错误**） |
| `name`/`allocator`/`value` 为空 | `NULL_ARGUMENT`    | `nullptr`           |
| `name` 为空串                    | `INVALID_ARGUMENT` | `nullptr`           |
| 分配器不完整                        | `INVALID_ARGUMENT` | `nullptr`           |
| 分配失败                          | `BAD_ALLOC`        | `nullptr`           |

入口即把 `*value` 置 `nullptr`。线程安全：函数本身只调用 `getenv`；POSIX 下 `getenv` 与并发 `setenv`
不同步，调用方必须保证查询期间没有并发修改环境变量。

### 3.9 filesystem.hpp

```cpp
astra_rcutils_ret_t astra_rcutils_exists(const char* path, bool* exists);
astra_rcutils_ret_t astra_rcutils_is_directory(const char* path, bool* is_directory);
astra_rcutils_ret_t astra_rcutils_is_file(const char* path, bool* is_file);
astra_rcutils_ret_t astra_rcutils_join_path(const char* left, const char* right,
                                            const astra_rcutils_allocator_t* allocator, char** out);
```

| 函数             | 语义                                                                  | 错误路径                                                                                |
|----------------|---------------------------------------------------------------------|-------------------------------------------------------------------------------------|
| `exists`       | `stat(path)` 成功 → `true`；`ENOENT`/`ENOTDIR` → `false` 且返回 `OK`      | `NULL_ARGUMENT`、`INVALID_ARGUMENT`（空路径）、`ERROR`（其它 `errno`，消息含 `strerror`）          |
| `is_directory` | 存在且 `S_ISDIR` → `true`；不存在 → `false` + `OK`；存在但非目录 → `false` + `OK` | 同上                                                                                  |
| `is_file`      | 存在且 `S_ISREG` → `true`；不存在/非普通文件 → `false` + `OK`                   | 同上                                                                                  |
| `join_path`    | 见下方规则                                                               | `NULL_ARGUMENT`、`INVALID_ARGUMENT`（分配器不完整）、`BAD_ALLOC`（含长度溢出）；失败时 `*out == nullptr` |

`join_path` 的拼接规则（逐条实现并用单测锁定）：

1. `left` 与 `right` 均为空串 → 结果 `""`。
2. `left` 为空 → 结果等于 `right`（原样，不添加分隔符）。
3. `right` 为空 → 结果等于 `left`（原样）。
4. `left` 末尾有 `/` 或 `right` 开头有 `/` 时，只保留一份分隔符：**若两侧都带分隔符，丢弃 `right` 的前导 `/`，保留 `left`
   的尾斜杠**；若只有一侧带，直接连接；两侧都没有时插入一个 `/`。
5. 不做路径规范化（不合并 `..`、不折叠 `left` 内部或 `right` 内部的重复斜杠），不把绝对路径 `right` 当成新的根——`right`
   始终被当作相对片段拼接。
6. 例：`("a","b")`→`"a/b"`；`("a/","b")`→`"a/b"`；`("a","/b")`→`"a/b"`；`("/","x")`→`"/x"`；`("a/","/b")`→`"a/b"`；`("","x")`→
   `"x"`；`("a","")`→`"a"`。

### 3.10 process.hpp

```cpp
int32_t astra_rcutils_get_pid(void);
int32_t astra_rcutils_get_tid(void);
```

- `get_pid`：返回 `getpid()` 的 `int32_t` 视图；Linux 下 `pid_t` 为 `int`，不会截断。永不失败（无错误状态）。
- `get_tid`：Linux 优先 `syscall(SYS_gettid)`（内核线程 ID，即 `gettid(2)`），返回值 > 0；`SYS_gettid` 不可用或调用失败时*
  *退化为 `get_pid()`**（此时返回值仍 > 0，但不再区分同进程内的不同线程）。退化路径的取舍：`pthread_self()` 是 `pthread_t`
  （不透明且可能是指针），哈希后可能与真实 tid 冲突且引入 `libpthread` 依赖，因此选择语义清晰、无额外依赖的 pid 退化。
- 线程安全：二者均为无副作用纯查询，可从任意线程并发调用。

### 3.11 shared_library.hpp

```cpp
struct astra_rcutils_shared_library_t { void* impl; };

astra_rcutils_shared_library_t astra_rcutils_get_zero_initialized_shared_library(void);
astra_rcutils_ret_t astra_rcutils_shared_library_init(astra_rcutils_shared_library_t* library);
astra_rcutils_ret_t astra_rcutils_shared_library_fini(astra_rcutils_shared_library_t* library);
astra_rcutils_ret_t astra_rcutils_shared_library_load(astra_rcutils_shared_library_t* library,
                                                      const char* library_path);
astra_rcutils_ret_t astra_rcutils_shared_library_unload(astra_rcutils_shared_library_t* library);
astra_rcutils_ret_t astra_rcutils_shared_library_get_symbol(astra_rcutils_shared_library_t* library,
                                                            const char* symbol_name, void** symbol);
```

`impl` 是模块私有的不透明指针（指向内部 `SharedLibraryImpl`），调用方不得解引用、拷贝后重复 fini。

| 函数                                    | 状态迁移 / 行为                                                          | 错误路径                                                                                                                                            |
|---------------------------------------|--------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------|
| `get_zero_initialized_shared_library` | 返回 `{nullptr}`                                                     | 无                                                                                                                                               |
| `init`                                | `impl == nullptr` → 分配句柄对象，进入「已初始化、未加载」态                           | `NULL_ARGUMENT`；已初始化 → `INVALID_STATE`；分配失败 → `BAD_ALLOC`                                                                                       |
| `load`                                | 「已初始化、未加载」→ `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` 成功 → 「已加载」并保存句柄 | `NULL_ARGUMENT`；未 init → `INVALID_STATE`；已加载 → `INVALID_STATE`（不重复 dlopen）；空路径 → `INVALID_ARGUMENT`；`dlopen` 失败 → `ERROR`，消息含 `dlerror()` 原文与路径 |
| `unload`                              | 「已加载」→ `dlclose` 成功 → 「未加载」；未加载时是 no-op 并返回 `OK`                   | `NULL_ARGUMENT`；未 init → `INVALID_STATE`；`dlclose` 失败 → `ERROR`，消息含 `dlerror()` 原文，句柄保持「已加载」以便重试                                                |
| `get_symbol`                          | 仅「已加载」态可用；`dlsym` 成功写入 `*symbol`                                   | `NULL_ARGUMENT`；未 init/未加载 → `INVALID_STATE`；符号不存在/地址为 `NULL` → `NOT_FOUND`，消息含 `dlerror()` 原文与符号名                                              |
| `fini`                                | 已加载则先 `unload`；成功后释放句柄对象并复位为 `{nullptr}`；对零初始化结构体调用返回 `OK`（幂等）     | `NULL_ARGUMENT`；`unload` 失败 → 返回该错误并保留状态供重试                                                                                                     |

错误信息格式（示例，必须包含 `dlerror` 文本）：

```text
shared_library.cc:118: astra_rcutils_shared_library_load: dlopen('/tmp/libnope.so') failed: /tmp/libnope.so: cannot open shared object file: No such file or directory
```

线程安全：同一 `astra_rcutils_shared_library_t` 不可并发操作；不同对象可并发（`dl*` 家族本身线程安全）。

## 4. 内部结构

### 4.1 文件划分

| 文件                                         | 职责                                                                   |
|--------------------------------------------|----------------------------------------------------------------------|
| `include/astra/rcutils/types.hpp`          | 错误码枚举、时间/时长类型                                                        |
| `include/astra/rcutils/allocator.hpp`      | 分配器结构体、默认分配器 API、4 个 inline 包装                                       |
| `include/astra/rcutils/error_handling.hpp` | 错误状态结构体、错误 API、2 个宏                                                  |
| `include/astra/rcutils/string.hpp`         | 字符串复制/格式化 API                                                        |
| `include/astra/rcutils/string_array.hpp`   | 字符串数组结构体与 API                                                        |
| `include/astra/rcutils/time.hpp`           | 时钟与换算 API                                                            |
| `include/astra/rcutils/env.hpp`            | 环境变量 API                                                             |
| `include/astra/rcutils/filesystem.hpp`     | 路径查询/拼接 API                                                          |
| `include/astra/rcutils/process.hpp`        | pid/tid API                                                          |
| `include/astra/rcutils/shared_library.hpp` | 动态库 API                                                              |
| `src/allocator.cc`                         | 默认分配器回调、全局默认分配器 + mutex、4 个 API 定义                                   |
| `src/error_handling.cc`                    | 线程局部错误状态、格式化写入、错误码字符串表                                               |
| `src/string.cc`                            | `strdup`/`strndup`/`snprintf`/`format_string`                        |
| `src/string_array.cc`                      | 数组生命周期、扩容/缩容、append/eq                                               |
| `src/time.cc`                              | `clock_gettime` 封装、秒纳秒换算                                             |
| `src/env.cc`                               | `getenv` + 分配器副本                                                     |
| `src/filesystem.cc`                        | `stat` 封装、`join_path` 拼接算法                                           |
| `src/process.cc`                           | `getpid`/`syscall(SYS_gettid)`                                       |
| `src/shared_library.cc`                    | `dlopen`/`dlsym`/`dlclose` 封装、`dlerror` 采集                           |
| `CMakeLists.txt`                           | `astra_add_module` + `astra_add_header_check` + 9 个 `astra_add_test` |
| `test/*.cc`                                | 9 个 gtest 可执行文件（见 §7）                                                |
| `test/test_plugin.c`                       | 供 `shared_library` 测试加载的最小共享库源文件                                     |

### 4.2 关键数据结构

```cpp
// src/error_handling.cc
constexpr size_t kErrorMessageCapacity = 1024;
struct ErrorStorage {
  astra_rcutils_error_state_t state;
  char buffer[kErrorMessageCapacity];
  astra_rcutils_ret_t success_ret;
  bool initialized;
};
thread_local ErrorStorage g_storage = {{0, nullptr, 0}, {}, ASTRA_RCUTILS_RET_OK, false};
```

- 每个线程首次访问时惰性置 `version = 1`、`success_ret = ASTRA_RCUTILS_RET_OK`；线程退出时由 `thread_local` 自动释放（无堆分配）。
- `set_error_state_with_ret` 先判断 `ret == success_ret`：相等则复位并返回，不产生消息；否则写入
  `"<basename>:<line>: " + vsnprintf(...)`。
- `ret_to_string` 用 `static const char* const[]` 表，`static_assert` 断言表长 == `ASTRA_RCUTILS_RET_COUNT`。

```cpp
// src/allocator.cc
astra_rcutils_allocator_t g_default_allocator = {nullptr, default_allocate, default_deallocate,
                                                 default_reallocate, default_zero_allocate};
pthread_mutex_t g_default_allocator_mutex = PTHREAD_MUTEX_INITIALIZER;
```

- `get_default_allocator`/`set_default_allocator` 在 mutex 内完成结构体拷贝；`get_default_allocator_handle` 返回
  `&g_default_allocator`（地址稳定）。`set` 只允许在单线程初始化阶段调用（见 §3.3 线程安全声明）。

```cpp
// src/shared_library.cc
struct SharedLibraryImpl { void* handle; };  // handle == nullptr 表示「已初始化、未加载」
```

- 生命周期：`zero` →(`init`)→ `initialized` →(`load`)→ `loaded` →(`unload`)→ `initialized` →(`fini`)→ `zero`。
- 每次 `dlopen`/`dlsym`/`dlclose` 前调用一次 `dlerror()` 清空错误队列，失败时立刻采集 `dlerror()` 文本写入错误状态，避免读到过期错误。

### 4.3 join_path 算法

```text
输入 left, right（非空指针，长度 l_len/r_len）
若 l_len == 0: 结果 = right 的副本（含空串）
若 r_len == 0: 结果 = left 的副本
t = left 末尾连续 '/' 个数
h = right 开头连续 '/' 个数
r_start = (t > 0) ? h : 0          // 左侧已提供分隔符时丢弃右侧前导 '/'
need_sep = (t == 0 && h == 0)      // 两侧都没有分隔符时补一个 '/'
结果 = left[0..l_len) + (need_sep ? "/" : "") + right[r_start..r_len)
```

分配长度 = `l_len + (need_sep ? 1 : 0) + (r_len - r_start) + 1`，先做 `SIZE_MAX` 溢出检查，再用结构体里的 allocate 一次性分配并
`memcpy`；失败返回 `BAD_ALLOC` 且 `*out == nullptr`。

### 4.4 string_array 扩容策略

```text
resize(new_size):
  若 new_size < size: 逐个 deallocate(data[i]), i ∈ [new_size, size); 置 nullptr；size = new_size
  若 new_size > size:
    new_cap = capacity
    while new_cap < new_size: new_cap = (new_cap == 0 ? 8 : new_cap * 2)，溢出时取 new_size
    若 new_cap > capacity: reallocate(data, new_cap * sizeof(char*))，
                           失败 → BAD_ALLOC（保持原数组不变）
                           清零 [size, new_cap) 的所有槽位
    size = new_size
```

容量只增不减（缩容只释放元素、不缩小底层数组），避免车载路径上的反复分配；`fini` 释放全部。

## 5. 失败与边界

| 场景                                                    | 处理                                                                                                                                 |
|-------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------|
| `malloc`/`reallocate` 返回 `nullptr`                    | 返回 `BAD_ALLOC` 并设置错误状态；所有 `*out` 保持 `nullptr`；不修改调用方输入；`string_array` 保持原状                                                         |
| 参数为 `nullptr`                                         | 返回 `NULL_ARGUMENT`；不崩溃、不写任何输出参数（`*out` 只在指针本身有效时才被清零）                                                                              |
| 参数合法但语义非法（空路径、`buffer_size == 0`、`nsec >= 1e9`、无效分配器） | `INVALID_ARGUMENT`                                                                                                                 |
| 重复 `init` / 对已加载库再 `load`                             | `INVALID_STATE`（不泄漏、不重复 dlopen）                                                                                                    |
| 重复 `fini` / `unload` 未加载库 / `fini` 零初始化结构体            | `OK`，幂等（不二次释放）                                                                                                                     |
| 消息超长                                                  | `vsnprintf` 有界写入，截断到 1023 字节 + NUL；`message_capacity` 恒为 1024                                                                      |
| 未初始化错误状态就 set/get/reset                               | 惰性初始化，不崩溃；`message == nullptr`                                                                                                     |
| 分配器回调返回 `nullptr`                                     | 视为分配失败，返回 `BAD_ALLOC`，不重试                                                                                                          |
| `clock_gettime`/`stat`/`dlopen` 系统调用失败                | 返回 `ERROR`，消息包含函数名 + `errno`/`dlerror` 文本                                                                                          |
| 并发                                                    | 错误状态线程局部；默认分配器读写加锁；同一 `string_array`/`shared_library` 对象由调用方串行化（文档声明，不加锁）                                                          |
| 整数溢出                                                  | `nanoseconds_to_seconds` 检查 int32 秒范围；`seconds_to_nanoseconds` 检查 nsec 范围与乘积；`string_array_resize` 与 `join_path` 检查字节数溢出；均返回错误而非回绕 |

清理顺序与幂等性：

1. `string_array_fini`：先释放 `size` 个元素，再释放 `data`，最后整体清零（含 allocator）；因此对已 fini 的结构体二次调用是
   no-op。
2. `shared_library_fini`：先 `unload`（失败则保留状态并返回错误），成功后才释放句柄对象并置 `impl = nullptr`。
3. 所有 `*out` 参数在函数入口清零（指针本身有效时），失败路径不会留下悬垂指针。

## 6. 扩展点

| 扩展                           | 改动位置                                                      | 不变量（守住方式）                                                                                                         |
|------------------------------|-----------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------|
| 新增自定义分配器（内存池/统计分配器）          | 无需改本模块：`set_default_allocator` 或显式传参                      | 「新增 allocator 实现不改 astra_rcutils 代码」由 `test_allocator.cc` 的计数分配器用例守住                                              |
| 新增错误码                        | `types.hpp` 枚举末尾（`RET_COUNT` 前）+ `error_handling.cc` 字符串表 | 表长自检由 `static_assert(sizeof(table)/sizeof(table[0]) == ASTRA_RCUTILS_RET_COUNT)` 编译期守住；`ret_to_string` 全枚举覆盖由单测守住 |
| 新增字符串/数组操作                   | 新建 `.cc` 或在既有文件追加函数，不改旧函数                                 | 旧函数行为由既有单测锁定                                                                                                      |
| 新增文件系统查询（如 `file_size`）      | `filesystem.cc` + `filesystem.hpp` 追加，不改 `join_path`      | `join_path` 规则由单测锁定                                                                                               |
| 平台化 `get_tid`（Windows/macOS） | `process.cc` 内部 `#if` 分支                                  | 公开签名与「> 0」语义不变                                                                                                    |
| 更换动态库加载 flags（`RTLD_LAZY` 等） | `shared_library.cc` 内部常量                                  | 公开 API 与错误路径语义不变                                                                                                  |
| 新增结构体字段（向后兼容）                | 结构体末尾追加                                                   | 字段顺序即 ABI，已有字段不得移动；`version` 字段升级                                                                                 |

明确写出：**新增 X 不需要修改 Y** —— 新增分配器实现不需要修改本模块任何文件；新增错误码不需要修改任何调用方代码（字符串表编译期自检）；新增文件系统查询不需要修改
`astra_rcutils` 的其它文件。

## 7. 测试策略

### 7.1 单元测试（gtest，`astra_rcutils/test/`）

| 可执行文件 / CTest 名                                           | 用例                                  | 断言的不变量                                                                                                                                 |
|-----------------------------------------------------------|-------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------|
| `test_allocator.cc` / `astra_rcutils.allocator`           | `ZeroInitializedIsInvalid`          | 零初始化结构体 `is_valid == false`，4 指针为空                                                                                                     |
|                                                           | `DefaultAllocatorRoundtrip`         | 默认分配器有效；allocate/zero_allocate 内容正确、deallocate/reallocate 可用                                                                           |
|                                                           | `CustomAllocatorIsUsed`             | `set_default_allocator` 后 `get_default_allocator`/`get_default_allocator_handle` 一致；自定义回调的 allocate/deallocate 计数被真实调用；`strdup` 使用该分配器 |
|                                                           | `RejectsInvalidAllocator`           | 不完整结构体 `set_default_allocator` → `INVALID_ARGUMENT`；`nullptr` → `NULL_ARGUMENT`                                                        |
| `test_error_handling.cc` / `astra_rcutils.error_handling` | `LazyInitialization`                | 未 initialize 直接 get → 指针非空、`message == nullptr`、不崩溃                                                                                    |
|                                                           | `SetGetReset`                       | set 后 message 含内容、capacity == 1024、version == 1；reset 后为空                                                                              |
|                                                           | `ThreadIsolation`                   | 两个线程各自 set/get 互不干扰，主线程状态也不受影响                                                                                                         |
|                                                           | `MessageTruncation`                 | 超长消息被截断到 < 1024 且 NUL 结尾，无越界                                                                                                           |
|                                                           | `SuccessRetClearsState`             | `initialize_error_handling(ASTRA_RCUTILS_RET_OK)` 后以 OK 调用 `set_error_state_with_ret` 清空错误                                             |
|                                                           | `RetToStringCoversAllValues`        | 遍历 `[0, RET_COUNT)`：字符串非空、非 UNKNOWN、互不相同；越界/COUNT → UNKNOWN                                                                            |
| `test_string.cc` / `astra_rcutils.string`                 | `StrdupAndStrndup`                  | 内容/长度正确；`n` 截断；空串；失败路径 `*out == nullptr`                                                                                               |
|                                                           | `SnprintfSuccessAndTruncation`      | 成功内容正确；`buffer_size` 不足 → `BUFFER_TOO_SMALL` + 错误状态 + 合法截断串                                                                            |
|                                                           | `FormatString`                      | 精确长度、内容正确；分配失败注入 → `BAD_ALLOC` 且 `*out == nullptr`                                                                                     |
|                                                           | `StrdupNullArguments`               | 各函数的空指针/空分配器 → 对应错误码                                                                                                                   |
| `test_string_array.cc` / `astra_rcutils.string_array`     | `InitFiniIdempotent`                | init 后 size/capacity 为 0；fini 两次 `OK`；重复 init → `INVALID_STATE`                                                                        |
|                                                           | `AppendAndCompare`                  | 追加 3 个元素后 size/内容正确，`eq` 为真；不同内容/长度 `eq` 为假                                                                                            |
|                                                           | `ShrinkReleasesElements`            | 计数分配器：3 → 1 缩容后元素释放计数 +2，size == 1，残留内容正确；fini 释放剩余元素与 data                                                                            |
|                                                           | `GrowKeepsElementsAndNullsNewSlots` | 增长后旧元素仍有效、新槽位为 `nullptr`                                                                                                               |
| `test_time.cc` / `astra_rcutils.time`                     | `SystemTimeMatchesWallClock`        | `system_time_now` 与 `time(nullptr)` 偏差 < 60 s                                                                                          |
|                                                           | `SteadyTimeIsMonotonic`             | 连续 10000 次读取单调不减                                                                                                                       |
|                                                           | `SecondsNanosecondsRoundtrip`       | 正/负/边界值往返一致；`-1` → `(-1, 999999999)`                                                                                                   |
|                                                           | `OverflowIsRejected`                | `nsec >= 1e9` → `INVALID_ARGUMENT`；超 int32 秒的纳秒 → `INVALID_ARGUMENT`                                                                   |
| `test_env.cc` / `astra_rcutils.env`                       | `MissingVariableReturnsOkAndNull`   | 不存在的变量 → `OK` 且 `*value == nullptr`                                                                                                    |
|                                                           | `PresentAndEmptyValues`             | setenv 后内容一致、为空串、用分配器分配；释放                                                                                                             |
|                                                           | `InvalidArguments`                  | 空 name/value/allocator 的错误码                                                                                                            |
| `test_filesystem.cc` / `astra_rcutils.filesystem`         | `ExistsDirectoryAndFile`            | 临时文件/目录存在性、`is_directory`/`is_file` 互斥、不存在路径返回 `OK + false`                                                                            |
|                                                           | `JoinPathBoundaries`                | §3.9 规则 1–6 的 7 组边界全部断言                                                                                                                |
|                                                           | `JoinPathAllocationFailure`         | 计数分配器失败注入 → `BAD_ALLOC` 且 `*out == nullptr`                                                                                            |
| `test_process.cc` / `astra_rcutils.process`               | `PidAndTidArePositive`              | `get_pid() > 0` 且 == `getpid()`；`get_tid() > 0`；主线程 tid 在 Linux 上与 `syscall(SYS_gettid)` 一致                                            |
|                                                           | `ThreadIdsDiffer`                   | 子线程的 `get_tid()` 与主线程不同（Linux 下）                                                                                                       |
| `test_shared_library.cc` / `astra_rcutils.shared_library` | `InitAndFiniAreIdempotent`          | init 后 impl 非空；fini 后为零；二次 fini `OK`；重复 init `INVALID_STATE`                                                                           |
|                                                           | `LoadResolveAndUnload`              | 加载测试插件，符号可调用（2+3==5），unload 后 get_symbol → `INVALID_STATE`                                                                             |
|                                                           | `LoadFailureReportsDlError`         | 不存在的路径 → `ERROR`；错误状态消息含路径、`dlopen` 与 `dlerror` 文本                                                                                     |
|                                                           | `MissingSymbolReportsDlError`       | 已加载库查不存在符号 → `NOT_FOUND`；消息含符号名与 `dlsym`/`dlerror` 文本                                                                                  |
|                                                           | `StateMachineErrors`                | 未 init 的 load/get_symbol → `INVALID_STATE`；`nullptr` 入参 → `NULL_ARGUMENT`                                                              |

### 7.2 契约测试

- **头文件自包含**：`astra_add_header_check(MODULE astra_rcutils)` 把 `include/` 下每个 `.hpp` 单独编译，缺 include
  直接编译失败。
- **错误码表完整性**：编译期 `static_assert`；运行期 `ret_to_string_covers_all`。
- **零警告**：`astra_target_defaults` 已带 `-Wall -Wextra -Wpedantic`，构建日志不得出现 `warning:`。

### 7.3 外部依赖 mock

| 依赖   | 手段                                                                               |
|------|----------------------------------------------------------------------------------|
| 分配失败 | 计数/失败注入分配器（测试内实现），不 mock `malloc`                                                |
| 环境变量 | `setenv`/`unsetenv` 真实进程环境，用例内清理                                                 |
| 动态库  | 构建期生成 `astra_rcutils_test_plugin` 共享库（`test/test_plugin.c`），测真实 `dlopen`/`dlsym` |
| 时钟   | 不 mock 内核时钟；单调性用真实采样断言                                                           |
| 文件系统 | `mkdtemp` + 常规文件，用例结束清理                                                          |

## 8. 验收标准

### 8.1 硬性判据

1. `cmake -S . -B build -G Ninja` 配置成功（顶层自动发现 `astra_rcutils/CMakeLists.txt`，无需修改顶层文件）。
2. `cmake --build build -j` 全量构建成功；日志中 `warning:` 计数为 0（`-Wall -Wextra -Wpedantic`）。
3. `ctest --test-dir build -R astra_rcutils --output-on-failure` 全部通过（9 个测试可执行文件）。
4. 每个公开头文件都能单独编译（header check 目标构建通过）。
5. 本文 §3 列出的每一个公开函数/类型/宏/结构体字段都在实现中存在；实现中导出的每一个 `astra_rcutils_*` 符号都在 §3
   中出现，二者一一对应（用 `nm` 清单与 §3 交叉核对）。
6. 模块不依赖任何 Astra 模块：`CMakeLists.txt` 无 `PUBLIC_DEPS`/`PRIVATE_DEPS astra::*`；未定义符号中不出现 `astra_`（除自身）。

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra
cmake -S . -B build -G Ninja
cmake --build build -j
ctest --test-dir build -R astra_rcutils --output-on-failure

# 零警告（全量重建后检查）
cmake --build build --clean-first -j 2>&1 | grep -c "warning:" || true   # 期望 0

# 公开符号清单（与本文 §3 对照）
nm -g --defined-only build/astra_rcutils/libastra_rcutils.a \
  | grep ' T astra_rcutils_' | awk '{print $3}' | sort -u

# 不依赖其它 Astra 模块：未定义的 astra_* 必须全部由本模块自身定义（期望无输出）
comm -23 \
  <(nm -u build/astra_rcutils/libastra_rcutils.a | awk '{print $NF}' | grep '^astra_' | sort -u) \
  <(nm -g --defined-only build/astra_rcutils/libastra_rcutils.a | awk '{print $NF}' | grep '^astra_' | sort -u)

# 公开函数符号数量自检（与本文 §3 的 38 个函数逐一对应）
nm -g --defined-only build/astra_rcutils/libastra_rcutils.a | grep -c ' T astra_rcutils_'
```

### 8.3 完成定义（DoD）

- 设计文档 8 节齐全，第 3 节与实现逐符号对应。
- 构建零警告；9 个单测可执行文件全绿；header check 通过。
- 本模块之外的文件未发生任何修改（`git status` 只显示 `astra_rcutils/` 与 `docs/design/astra_rcutils.md`）。
