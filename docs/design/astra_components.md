# astra_components 模块详细设计（组件化与动态加载）

> 状态：M6 交付稿。本文与 `astra_components/include/astra/components/*.hpp`、
> `astra_components/src/*`、`astra_components/test/*` 一一对应；文档与实现不一致时，
> 先改本文再改代码（docs/01 的约定）。依赖矩阵见 docs/00 §3，进程级单例与共享库见
> docs/03 D12，测试夹具包名见 D9，进程内直投语义见 D14，DDS 测试 domain 见 D15，
> 安装可用性见 D16。下层契约见 docs/design/astra_rclcpp.md（Node/Publisher/Executor）、
> docs/design/astra_rcutils.md（shared library C API）。

## 1. 定位与边界

### 1.1 一句话定位

把 **Node 封装成可注册、可动态加载、有显式生命周期的组件**：插件以三个 C 符号暴露
ABI，进程级注册表把「组件名 → 工厂」集中起来，ComponentContainer 负责加载、创建、
生命周期推进与**安全卸载**；组件层是**可选层**，普通节点程序不依赖它也能运行。

### 1.2 做什么（6 条）

| # | 职责                                                                                    | 落点                                                                          |
|---|---------------------------------------------------------------------------------------|-----------------------------------------------------------------------------|
| 1 | 生命周期状态机：kUnconfigured → kInactive → kActive，任意非终态 → kFinalized；非法迁移抛错而不是 assert/abort | include/astra/components/component.hpp、src/component.cc                     |
| 2 | 进程级组件注册表：name → factory(shared_ptr<Node>)，同名拒绝，线程安全，ASTRA_REGISTER_COMPONENT 静态注册     | include/astra/components/component_registry.hpp、src/component_registry.cc   |
| 3 | 动态库加载：dlopen/符号解析/ABI 校验/注册钩子调用，失败不泄漏句柄                                               | include/astra/components/component_loader.hpp、src/component_loader.cc       |
| 4 | 实例与库的寿命绑定：实例活着的期间插件代码不会被解除映射                                                          | src/component_registry.cc（keepalive deleter）                                |
| 5 | 容器：context + node + executor + 已加载组件；Load/Unload/ActivateAll/Shutdown/spin_once       | include/astra/components/component_container.hpp、src/component_container.cc |
| 6 | 卸载顺序：先销毁实例（含 node 对插件实体的弱引用）再 dlclose；卸载后 Create 报错而非崩溃                               | src/component_container.cc、本文 §4.6                                          |

### 1.3 不做什么（防职责膨胀）

1. **不做进程编排/节点发现**：不启动进程、不做 launch，也不做跨进程注册表。注册表是
   **进程级**的（D12），跨进程发现属于 astra_tools 的能力边界（D11）。
2. **不做参数传递**：组件的配置参数属于 astra_parameters；组件只拿到容器注入的 Node。
3. **不定义消息类型**：测试夹具的消息来自 astra_idl 生成（模块
   `astra.test.components.v1`，定义在 `test/idl/components_test.idl`，D9），本模块不含产品消息定义。
4. **不替代 rclcpp 的 executor**：容器持有一个 SingleThreadedExecutor，不实现新的执行策略，
   也不把 executor 暴露成第二套 API。
5. **不提供 C 用户 API**：三个 `astra_component_*` 符号是**插件 ABI**，不是给用户程序调用的
   运行期 API；用户 API 只有 C++ 的四类对象。
6. **不修改 astra_rclcpp**：组件层单向依赖 rclcpp；rclcpp 不 include、不 link 本模块。

### 1.4 与相邻模块的接线

- 向下：astra_rclcpp（Node、Publisher<T>、Subscription<T>、Executor、Context）、
  astra_rcutils（`astra_rcutils_shared_library_*` 的 dlopen/dlclose 封装、error state）。
- 向上：`examples/` 目前不使用组件（组件是可选能力）；本模块的消费者是它自己的测试夹具，
  以及将来的工具/进程编排层。
- **不依赖** astra_rmw / astra_rcl / 任何 DDS SDK；头文件里不出现 `dds/`、`rmw/` 符号。
- 反向检查（验收命令 §8）：`grep -rn "components" astra_rclcpp/{include,src,CMakeLists.txt}` 为空。

## 2. 依赖

| 依赖              | 用途                                             | 进入哪个接口                 |
|-----------------|------------------------------------------------|------------------------|
| astra::rclcpp   | Node / Publisher / Executor / Context，组件与容器的宿主 | 公开                     |
| astra::rcutils  | shared library C API、线程局部 error state；加载失败消息   | 公开（loader.hpp 直接用句柄类型） |
| Threads         | registry 的 mutex、测试线程                          | 私有                     |
| GTest / 生成的测试消息 | 仅测试                                            | 仅测试                    |

```text
astra_components -> astra_rclcpp -> astra_rcl -> astra_rmw -> astra_rmw_cyclonedds_cpp
        |                |             |             (仅运行期)
        |                +-> astra_typesupport -> astra_idl(构建期)
        |                +-> astra_clock
        +-> astra_rcutils
```

**必须编译成共享库（D12）**：注册表、已加载库表、注册作用域都是进程级单例。若组件模块被
静态链接进每个插件，每个 .so 各有一份注册表，主程序注册的组件在插件里不可见——编译链接全过，
行为却错。CMake 里 `astra_add_module` 默认 SHARED，本模块依赖这一默认值，测试
（container.ProgramRegistrationIsVisibleInsideThePlugin）守住它。

## 3. 对外接口契约

### 3.1 头文件清单

| 头文件                                        | 内容                                                          | 自包含 |
|--------------------------------------------|-------------------------------------------------------------|-----|
| `astra/components/exceptions.hpp`          | ComponentErrorCode、ComponentError                           | 是   |
| `astra/components/component.hpp`           | LifecycleState、Component                                    | 是   |
| `astra/components/component_registry.hpp`  | ComponentFactory、ComponentRegistry、ASTRA_REGISTER_COMPONENT | 是   |
| `astra/components/component_loader.hpp`    | 三个插件 ABI 声明、ComponentLibrary、ComponentLoader                | 是   |
| `astra/components/component_container.hpp` | ComponentContainer                                          | 是   |
| `astra/components/components.hpp`          | 汇总包含 + astra 命名空间 using 门面                                  | 是   |

`astra_add_header_check(MODULE astra_components)` 为每个公开头文件生成独立 TU 编译，
缺少 include 或前置声明会在构建期失败。

### 3.2 Component 与生命周期

```cpp
enum class LifecycleState : std::uint8_t {
  kUnconfigured = 0, kInactive = 1, kActive = 2, kFinalized = 3,
};

class Component : public std::enable_shared_from_this<Component> {
 public:
  explicit Component(rclcpp::Node::SharedPtr node);
  rclcpp::Node::SharedPtr node() const;      // 容器注入的 Node
  LifecycleState state() const noexcept;
  void configure(); void activate(); void deactivate(); void cleanup(); void shutdown();
 protected:
  virtual void on_configure() = 0;  virtual void on_activate() = 0;
  virtual void on_deactivate() = 0; virtual void on_cleanup() = 0;
  virtual void on_shutdown() = 0;
};
```

状态迁移表（每一条都有测试，含全部非法组合）：

| 迁移           | 源状态            | 目标状态          | 非法时                     |
|--------------|----------------|---------------|-------------------------|
| configure()  | kUnconfigured  | kInactive     | kInvalidTransition      |
| activate()   | kInactive      | kActive       | kInvalidTransition      |
| deactivate() | kActive        | kInactive     | kInvalidTransition      |
| cleanup()    | kInactive      | kUnconfigured | kInvalidTransition      |
| shutdown()   | 任意非 kFinalized | kFinalized    | —（kFinalized 上幂等 no-op） |

**不变量**：

1. 先校验状态，再调用回调；非法迁移**不调用**回调（测试断言回调计数不变），抛
   `ComponentError(kInvalidTransition)`，消息含操作名、期望状态和当前状态。
2. 状态**只在回调成功返回后**改变。回调抛异常 → 包装成
   `ComponentError(kCallbackFailed)`，状态保持原值：configure 失败后仍是 kUnconfigured，
   可以重试（这是“configure 失败不污染状态”的可执行定义）。
3. shutdown 是唯一幂等迁移：容器在析构时会对“用户已经 finalize 的组件”再调一次。
4. 回调是纯虚的五个（on_configure/on_activate/on_deactivate/on_cleanup/on_shutdown），
   派生类必须实现。
5. `node()` 返回的永远是**容器传给工厂的**那个 Node；ComponentRegistry::create 在工厂返回后
   无条件覆盖，插件即使忽略工厂参数也拿不到别的 Node。
6. 组件由 shared_ptr 拥有，`shared_from_this()` 可用；在 shared_ptr 之外栈上构造的组件
   调用它会抛 `std::bad_weak_ptr`（测试用例覆盖，不 abort）。

线程安全：**无**。组件由容器拥有，迁移由调用容器/组件的线程串行执行。

### 3.3 ComponentRegistry

```cpp
using ComponentFactory = std::function<std::shared_ptr<Component>(rclcpp::Node::SharedPtr)>;

class ComponentRegistry {
 public:
  static ComponentRegistry& instance();
  void register_component(const std::string& name, ComponentFactory factory);   // 同名 -> kAlreadyRegistered
  bool try_register_component(const std::string& name, ComponentFactory factory); // 静态注册用，不抛
  std::shared_ptr<Component> create(const std::string& name, rclcpp::Node::SharedPtr node);
  std::vector<std::string> names() const;  // 已排序
  bool contains(const std::string& name) const;
  std::size_t size() const;

  // 装载器/容器内部使用（见 §4.2），不是组件作者 API
  void set_library_keepalive(const std::string& library, std::shared_ptr<void> keepalive);
  bool unregister_component(const std::string& name, const std::string& library) noexcept;
  std::size_t unregister_library(const std::string& library) noexcept;
  std::size_t library_component_count(const std::string& library) const;
  std::vector<std::string> take_registration_failures(const std::string& library);
};
```

- **单例**：`instance()` 的函数局部 static 位于 libastra_components.so，进程内唯一（D12）。
- **线程安全**：全部方法可从任意线程调用；`create()` 在锁外调用工厂，工厂里再查注册表不会死锁。
  并发注册/读取与“同名并发注册恰好一个成功”都有测试。
- **同名拒绝**：保留第一个工厂（测试断言第二个工厂创建次数为 0），抛 kAlreadyRegistered。
- **空参数**：空名字、空工厂 → kInvalidArgument；工厂返回空 shared_ptr → kNullComponent；
  未知名字 → kNotFound（消息列出已注册名字）。
- **注册归属**：注册时把当前线程的“库令牌”记在条目上（`ScopedRegistrationOwner`）。
  没有装载器作用域时令牌为空 = 主程序注册，永不被容器删除。
- **静态注册宏**：

```cpp
ASTRA_REGISTER_COMPONENT(Talker, "demo.talker")
```

在命名空间作用域实例化一个 `ComponentRegistration`；它的构造函数调用
`try_register_component`，对同名与非法参数**不抛异常**（.so 的静态初始化器抛异常会 terminate
进程；致命 OOM 不在可恢复范围内）。
同名冲突被记录到注册表，由 ComponentLoader::load() 转成 kRegistrationFailed。

**命名映射**：任务书写作 `Register/Create/Names/Contains`，仓库规范（docs/00 §4）要求函数
snake_case，因此实现为 `register_component/create/names/contains`，语义一一对应；容器同理
（`LoadComponent → load_component` 等）。

### 3.4 ComponentLoader / ComponentLibrary 与插件 ABI

插件 = 一个共享库，导出三个 **C linkage** 符号（ABI 版本 1，冻结）：

```cpp
extern "C" const char* astra_component_name(void);        // 插件自身标识，诊断用
extern "C" void astra_component_register(void);           // 注册钩子，每次 load 都调用
extern "C" std::uint32_t astra_component_abi_version(void); // 必须等于 ComponentLoader::kAbiVersion (1)
```

```cpp
class ComponentLoader {
 public:
  static constexpr std::uint32_t kAbiVersion = 1;
  std::shared_ptr<ComponentLibrary> load(const std::string& library_path);
  bool is_mapped(const std::string& library_path) const;   // 代码是否还在进程里
  std::size_t mapped_count() const;
};
```

load 的检查顺序与错误码：

| 步骤                             | 失败         | 错误码                             | 句柄          |
|--------------------------------|------------|---------------------------------|-------------|
| 空路径                            | —          | kInvalidArgument                | 未打开         |
| dlopen                         | 文件不存在/不可加载 | kLibraryLoadFailed（含 loader 原文） | fini，无泄漏    |
| 解析 astra_component_name        | 缺符号        | kMissingSymbol（点名符号与路径）         | fini，无泄漏    |
| 解析 astra_component_register    | 缺符号        | kMissingSymbol                  | fini，无泄漏    |
| 解析 astra_component_abi_version | 缺符号        | kMissingSymbol                  | fini，无泄漏    |
| 版本比较                           | 版本不符       | kAbiMismatch（报出双方版本）            | 回滚注册 → fini |
| astra_component_name()         | 空串         | kInvalidPlugin                  | 回滚 → fini   |
| 调用注册钩子                         | 抛异常/同名冲突   | kRegistrationFailed             | 回滚 → fini   |

**ABI 检查先于注册钩子**：不兼容的插件代码不会因为钩子而被执行；其静态初始化器已做的注册
用库令牌整体回滚（`unregister_library`）后再 dlclose。

**重复加载同一路径**（定义并测试）：路径字符串逐字比较；只要还有存活的
ComponentLibrary 句柄，load 返回**同一个对象**（不重复 dlopen），并**再跑一次注册钩子**，
因此被容器“退役”的库可以重新注册（钩子必须幂等，见 §5.7）。最后一个句柄销毁时析构：
先 `unregister_library`（销毁代码在插件里的 std::function），再
`astra_rcutils_shared_library_fini`（dlclose）。因此“卸载后 Create 报错而不是跳进已解映射
的工厂”。

**实例延长库寿命**：从带库令牌的工厂创建出的实例，其 shared_ptr 携带一个 deleter
（§4.4）；实例活着的期间库不会被 dlclose。测试直接验证：drop 库句柄后
`is_mapped()==true`，实例销毁后变 false 且注册消失。

### 3.5 ComponentContainer

```cpp
class ComponentContainer {
 public:
  explicit ComponentContainer(rclcpp::Context::SharedPtr context,
                              const std::string& node_name = "component_container",
                              const std::string& namespace_ = "/");
  ~ComponentContainer();                       // == shutdown()，不抛

  std::shared_ptr<Component> load_component(const std::string& library_path,
                                            const std::string& component_name);
  void unload_component(const std::string& component_name);
  std::size_t activate_all();
  void shutdown();                              // 幂等
  std::size_t spin_once(std::chrono::nanoseconds timeout);
  const rclcpp::Node::SharedPtr& node() const noexcept;
  std::shared_ptr<Component> component(const std::string& name) const;
  bool is_component_loaded(const std::string& name) const;
  std::size_t component_count() const noexcept;
  const ComponentLoader& loader() const noexcept;
};
```

| 操作                  | 契约                                                                              | 错误                                                                                             |
|---------------------|---------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------|
| 构造                  | 建 Node + SingleThreadedExecutor 并 add_node；Node 失败抛 RCLError                    | 空 context → kInvalidArgument                                                                   |
| load_component      | 加载库（若未映射）、create、注入 node；**不自动 configure/activate**                             | 关闭后 kInvalidState；同名 kComponentAlreadyLoaded；空参 kInvalidArgument；库错误透传；未注册 kNotFound（消息列出可用名字） |
| load_component 中途失败 | 本次新打开的库句柄被释放，不留下半加载状态                                                           | 同上                                                                                             |
| activate_all        | 按名字序遍历：kUnconfigured→configure，kInactive→activate，kActive 跳过；返回本次激活数            | 回调失败 kCallbackFailed（之前成功的保持新状态）；已 finalize 的组件 kInvalidState                                  |
| unload_component    | 先 deactivate→cleanup→shutdown（按当前状态），销毁实例，删除该名字的注册；若是库的最后一个组件则退休库（见 §4.6）       | 未加载 kNotFound；回调失败 kCallbackFailed 且条目保持原样                                                     |
| shutdown            | cancel executor、remove_node、逐组件 finalize 并销毁、退休全部库；幂等；回调失败时**先把整个容器拆完**再重抛第一个异常 | kCallbackFailed                                                                                |
| spin_once           | 调 executor 的一轮；关闭后返回 0                                                          | —                                                                                              |

**卸载后 Create 的语义**：`unload_component` 调用
`ComponentRegistry::unregister_component(name, library_token)`，因此即使同库还有别的组件在
装载，该名字也不再可创建（kNotFound）。重新装载会再次调用注册钩子，把名字补回来。

**析构顺序**（成员声明顺序保证，见 §4.5）：停 executor → 销毁组件实例 → 销毁 executor/node
（node 内的弱引用随之销毁）→ 释放被退休的库（dlclose）→ 释放 context。

线程安全：容器与它的组件**都不是**线程安全的；同一容器上的调用必须串行。executor 的回调只在
调用 `spin_once` 的线程上执行（rclcpp 的契约）。

### 3.6 错误模型

```cpp
enum class ComponentErrorCode {
  kInvalidArgument, kInvalidTransition, kInvalidState, kAlreadyRegistered, kNotFound,
  kNullComponent, kComponentAlreadyLoaded, kLibraryLoadFailed, kMissingSymbol,
  kAbiMismatch, kRegistrationFailed, kInvalidPlugin, kCallbackFailed,
};
class ComponentError : public std::runtime_error { ComponentErrorCode code() const noexcept; };
```

- 所有错误消息以 `"astra_components: "` 开头并点名操作/对象/原因（docs/00 §5 的“来源模块可读”）。
- C++ 层用异常；没有 assert/abort/exit。`to_string(ComponentErrorCode)` 与
  `to_string(LifecycleState)` 给测试和日志稳定字符串。
- 回调异常统一包装为 kCallbackFailed，保留原 what() 文本；状态不变。

### 3.7 线程安全总表

| 对象/方法                                        | 多线程                   |
|----------------------------------------------|-----------------------|
| ComponentRegistry 全部方法                       | 安全                    |
| ComponentLoader::load/is_mapped/mapped_count | 安全（进程级表 + mutex）      |
| ComponentLibrary 访问器                         | 只读安全；最后一个句柄的销毁必须与创建串行 |
| Component 的迁移                                | 不安全（容器串行）             |
| ComponentContainer 全部方法                      | 不安全（调用方串行）            |
| 不同容器/不同 context                              | 彼此独立；但共享同一张进程级注册表与库表  |

## 4. 内部结构

### 4.1 文件划分

| 文件                                               | 职责                                   |
|--------------------------------------------------|--------------------------------------|
| include/astra/components/exceptions.hpp          | 错误码、异常                               |
| include/astra/components/component.hpp           | 生命周期公开契约                             |
| include/astra/components/component_registry.hpp  | 注册表、注册作用域、静态注册宏                      |
| include/astra/components/component_loader.hpp    | 插件 ABI、库句柄、加载器                       |
| include/astra/components/component_container.hpp | 容器契约、成员声明顺序（析构顺序的一部分）                |
| src/exceptions.cc                                | 错误码字符串表                              |
| src/component.cc                                 | 状态机：先校验、再回调、最后改状态                    |
| src/component_registry.cc                        | 表、锁、库令牌（thread_local）、keepalive、失败记录 |
| src/component_loader.cc                          | dlopen/符号/ABI/钩子/进程级库表               |
| src/component_container.cc                       | 加载/卸载/激活/关闭/退休库                      |

### 4.2 数据结构

```text
ComponentRegistry
  mutex
  entries_:      map<name, {factory, library_token}>      // 有序 -> names() 稳定
  keepalives_:   map<library_token, weak_ptr<void>>       // 指向 ComponentLibrary
  failures_:     vector<{library_token, name}>            // 静态注册被同名拒绝

ComponentLoader (进程级)
  table_:        mutex + map<path, weak_ptr<ComponentLibrary>>

ComponentLibrary
  path_, owner_(令牌), name_, abi_version_, register_fn_
  handle_: astra_rcutils_shared_library_t

ComponentContainer
  context_, deferred_libraries_, node_, executor_, loader_, components_: map<name,{component,library}>, shut_down_
```

`library_token` 由 loader 每次真正打开库时生成（`astra_components:plugin#N`），
`ScopedRegistrationOwner` 把它放到线程局部变量里：插件的静态注册器和
`astra_component_register()` 都在这个作用域内运行，因此注册条目天然带归属。作用域可嵌套，
析构恢复上一个令牌。

### 4.3 load 算法

```text
load(path):
  校验 path 非空
  lock(进程级表)
  若 path 有存活句柄:
      再跑注册钩子（幂等）+ 重设 keepalive；返回同一对象
  生成令牌 owner
  ScopedRegistrationOwner(owner)
  astra_rcutils_shared_library_init + load(path)        -> 失败: 回滚 owner, 抛
  解析 name/register/abi 三个符号                       -> 失败: 回滚 owner, 抛
  检查 abi == 1                                        -> 失败: 回滚 owner, 抛
  name() 非空                                          -> 失败: 回滚 owner, 抛
  InvokeRegistrationHook(owner)                        -> 失败: 回滚 owner, 抛
  构造 ComponentLibrary(handle 移交)
  registry.set_library_keepalive(owner, library)
  表中登记 weak_ptr; 返回
```

所有失败路径都经过 `SharedLibraryHandle` 的析构（fini → dlclose），并且先回滚注册，
满足“不泄漏句柄、不留半注册”。

### 4.4 实例寿命 = 库寿命（deleter 链）

`ComponentRegistry::create()` 在有 keepalive 时返回的不是工厂的 shared_ptr，而是一个
**带 deleter 的包装**：

```cpp
Component* const raw = component.get();          // 先取裸指针：函数实参求值顺序未指定
return std::shared_ptr<Component>(raw,
    [owned = std::move(component), keepalive](Component*) mutable {
      owned.reset();        // 先销毁插件对象（vtable 仍映射）
      keepalive.reset();    // 再释放库；最后一个引用才 dlclose
    });
```

顺序由 deleter 的语句顺序保证，而不是由调用方的约定保证：
**组件析构 → 库引用释放 → （可能）dlclose**。即使调用方在容器析构后还持有实例，
库也一直映射；实例销毁时才走上面的顺序。测试
`AnInstanceOutlivesItsContainerAndKeepsTheLibraryMapped` 与 ASAN 构建一起验证。

`Component* const raw` 这一行是修过的真实缺陷：`std::shared_ptr<Component>(component.get(),
[owned = std::move(component)] ...)` 的实参求值顺序未指定，GCC 先求值 lambda，把
component 移空后 `get()` 返回 nullptr，create 静默返回空指针。不要把它“简化”回去。

### 4.5 容器析构顺序

成员声明顺序（component_container.hpp）就是顺序契约：

| 声明顺序 | 成员                  | 反向析构时发生什么                                                    |
|------|---------------------|--------------------------------------------------------------|
| 1    | context_            | 最后释放（DDS participant 活到最后）                                   |
| 2    | deferred_libraries_ | 在 node/executor 之后 dlclose（关键）                               |
| 3    | node_               | 销毁 NodeImpl（含 publishers_/subscriptions_/timers_ 的 weak_ptr） |
| 4    | executor_           | 释放它持有的 Node 引用                                               |
| 5    | loader_             | 无状态表（进程级表在 .so 里）                                            |
| 6    | components_         | 已由 shutdown() 清空；残留也先于此销毁                                    |

析构函数体调用 shutdown()：cancel executor、remove_node、逐组件 finalize 并销毁、把库移入
deferred_libraries_。随后成员反向析构完成 dlclose。

### 4.6 为什么 dlclose 必须晚于 node：一次真实崩溃与修法

第一版在 unload_component() 里直接释放库句柄（dlclose），测试在容器析构时 SIGSEGV。根因不是
引用计数写错，而是**跨模块的对象图**：

1. 组件在插件里调用 `node()->create_publisher<T>()`；`Publisher<T>` 是头文件模板，
   其实例化代码与 shared_ptr 控制块的 `_M_dispose/_M_destroy` **在插件 .so 里**。
2. `NodeImpl` 用 `std::weak_ptr<PublisherBase>` 记住这个发布者（astra_rclcpp 的实体表）。
   组件 deactivate 后发布者对象销毁，但控制块因为 node 还持有 weak_ptr 而存活。
3. 此时 dlclose 卸载插件；容器析构时 NodeImpl 销毁 weak_ptr → `_M_weak_release` →
   虚调用进入已解除映射的地址 → SIGSEGV。

因此模块的规则是：**组件卸载 ≠ 立刻 dlclose**。

- unload_component()：销毁实例、删除注册、把库移入 deferred_libraries_；
- 容器析构：实例没了 → node/executor 没了（weak 引用随 NodeImpl 一起销毁）→ 才释放库句柄，
  最后一个引用触发 dlclose。

这仍然是任务要求的“先销毁实例 → 再 dlclose”，只是把“实例”扩展到**所有指向插件代码的
对象**。测试 `DestructionDestroysInstancesBeforeUnloadingTheLibrary` 断言容器销毁后库不再
映射、注册消失；ASAN 构建全绿证明没有悬垂访问。

补充事实（本机实测，2026-12，glibc 2.35）：`dlclose` 不保证解除映射。导出
`STB_GNU_UNIQUE` 符号的库会被标记 `NODELETE`（本模块的测试插件因
`std::make_shared` 的 tag 就是如此）；此时静态初始化器**不会**在重新 load 时再次运行。
所以注册钩子必须在**每次** load 时把组件补齐（幂等），不能依赖静态注册器重复执行。
`StaticMacroRegistersWithoutTheHook` 在一个全新进程里证明宏本身有效，
其余用例走钩子补齐路径。

### 4.7 生命周期实现（强状态保证）

```cpp
void Component::run_transition(expected, next, operation, callback) {
  if (state_ != expected) throw kInvalidTransition(...);   // 回调不执行
  try { (this->*callback)(); }                            // 虚分派到派生类
  catch (std::exception& e) { throw kCallbackFailed(...); } // state_ 不变
  state_ = next;                                          // 只有成功才改
}
```

shutdown() 独立实现：kFinalized 直接 return（幂等）；调用 on_shutdown 成功后才置
kFinalized。

## 5. 失败与边界

### 5.1 静态注册不能抛

`.so` 的静态初始化器抛异常会 terminate 进程，而“同名拒绝”又必须可见。做法：
`ComponentRegistration` 调用 `try_register_component`（不抛），同名时把
`{当前库令牌, name}` 记入注册表的失败列表；`ComponentLoader::load()` 在钩子返回后
`take_registration_failures(owner)`，非空即 kRegistrationFailed 并回滚卸载。
主程序里的同名重复仍然走 `register_component` 的 kAlreadyRegistered。

### 5.2 ABI 与符号失败

符号解析、ABI 检查、空插件名与注册钩子都在 dlopen 成功之后组成一个回滚单元：任一失败都先
`unregister_library(owner)`，再让 `SharedLibraryHandle` 析构（fini → dlclose）。
测试断言 `is_mapped()==false`、`mapped_count()==0`、注册表无残留，且随后加载正常插件成功
（失败没有污染装载器状态）。`MissingAbiSymbolRollsBackStaticRegistrations` 专门验证“静态注册已发生、
随后缺符号”的顺序：回滚后 Create 得到 kNotFound，而不是调用已卸载库里的工厂。

### 5.3 重名

| 场景                              | 行为                                |
|---------------------------------|-----------------------------------|
| 同一进程两次 register_component(name) | 第二次 kAlreadyRegistered，保留原工厂      |
| 插件静态注册与主程序重名                    | load 失败 kRegistrationFailed（回滚卸载） |
| 容器里两次 load_component(同名)        | kComponentAlreadyLoaded，不重复打开库    |
| 同一容器/不同容器重复 load 同一路径           | 返回同一 ComponentLibrary；钩子再跑一次（幂等）  |
| 同库两个组件                          | 各自条目；卸载一个不影响另一个的实例与注册             |

### 5.4 configure 失败

- 组件自身：kCallbackFailed，状态仍 kUnconfigured，可重试（生命周期用例）。
- 容器 activate_all：按名字序执行；失败的那个保持原状态，之前的保持新状态（行为已定义并测试），
  之后的组件不执行。库仍加载，可以 unload（unload 会对失败组件调用 shutdown，合法）。

### 5.5 回调异常

executor 不参与组件的生命周期回调；它们由调用线程直接执行。任何 `std::exception` 被包装为
kCallbackFailed；非 std 异常用固定文本包装。容器析构时吞掉（析构不能抛），但 shutdown() 本身
会把第一个异常重抛给显式调用者。

### 5.6 shutdown 的幂等与清理完整性

shutdown() 先置 shut_down_=true，再 cancel/remove_node（异常记录但继续），然后对**每个**组件
单独 try/catch finalize，最后统一销毁实例、退休库。即使某个 on_shutdown 抛异常，其余组件与库
仍然被拆完，函数末尾重抛第一个异常。第二次调用直接返回。

### 5.7 注册钩子的契约与 static-only 插件

- `astra_component_register()` 在**每次 load**（包括重新 load 一个仍映射的库）时被调用；
  它必须幂等：先 `contains(name)` 再注册，或用 try_register。
- 静态注册器每个进程只运行一次（NODELETE 时连 dlclose 都不重跑）。因此**可重复装载的插件
  必须以钩子为准**；只靠宏的插件在“卸载→再装载”后不可用（`static_registration_plugin.cc`
  是这种插件的一次性夹具，测试只 load 一次）。
- 钩子抛异常 → kRegistrationFailed；同名 → kRegistrationFailed（见 §5.1）。

### 5.8 已知边界

1. **容器必须拥有它的 Node 到最后**：不要在容器析构后继续持有 node() 得到的实体（发布者/
   订阅/定时器）。那些对象内部持有 NodeImpl，而 NodeImpl 的弱实体表可能指向已退休库的代码。
   实例本身是安全的（§4.4），但“实例 + 其它库的实体”组合不在保证内。
2. 库路径按字符串逐字比较：`libx.so` 与 `./libx.so` 视为两个路径。
3. 注册表是**进程级**：同一进程的多个容器共享组件名空间；一个容器退休库会清掉该库的注册，
   另一个容器下次 load 时通过钩子补回（文档化的行为，不是崩溃）。
4. 装载器在 dlopen/钩子期间持有进程级表锁；插件在注册钩子里再次 load 会死锁（不支持）。
5. 进程内没有跨进程发现：组件名不广播。
6. 容器不保证多线程安全。
7. `dlclose` 可能因 NODELETE 不解除映射（平台行为）；模块仍按顺序释放句柄与注册，
   “卸载后 Create 报错”不依赖映射是否真的解除。

### 5.9 内存与所有权

| 资源                   | 所有者                                           | 释放时机                                    |
|----------------------|-----------------------------------------------|-----------------------------------------|
| Component 实例         | 容器 + 调用方 shared_ptr（+ registry 包装）            | 容器 unload/析构或调用方释放；deleter 保证库后释放       |
| ComponentLibrary     | loader 表（weak）+ 容器 deferred 列表 + 实例 keepalive | 最后一个强引用                                 |
| dlopen 句柄            | ComponentLibrary                              | 其析构：先卸注册再 fini                          |
| 注册条目里的 std::function | ComponentRegistry                             | unregister_component/unregister_library |
| NodeImpl 的弱实体表       | NodeImpl                                      | NodeImpl 析构（早于 deferred 库）              |

## 6. 扩展点

1. **新增一个组件**：写一个 Component 子类（构造接 Node::SharedPtr），在插件里用
   `ASTRA_REGISTER_COMPONENT` 注册，并在 `astra_component_register()` 里幂等补齐。
   **不需要修改** component/registry/loader/container 的任何文件。不变量测试：
   registry 只认识 name 与 factory，不认识具体类型（编译期无类型列表）。
2. **新增一个插件**：实现三个 C 符号即可；ABI 版本 1 冻结，装载器不认识具体插件。
   **不需要修改** loader，除非升级 ABI（那时 kAbiVersion+1，旧插件被明确拒绝）。
3. **换执行策略**（多线程容器）：容器只持有 Executor 抽象；新增一个 Container 子类或构造函数
   参数即可，不改本模块的其余部分。本期不实现（YAGNI）。
4. **新增消息类型**：走 astra_idl，与本模块无关；组件只是 Node 的使用者。

## 7. 测试策略

测试注册名（docs/00 §10）：`astra_components.component`、`astra_components.container`。
夹具：模块私有 package `astra.test.components.v1`（D9），共享库
`astra_components_test_messages`（D12），五个插件 .so：

| 插件目标                                             | 内容                                                                  | 用途                         |
|--------------------------------------------------|---------------------------------------------------------------------|----------------------------|
| astra_components_test_plugin                     | 3 个组件：talker（activate 时发布）、failing（configure 抛）、hook 条件注册；三个 ABI 符号 | 主路径、configure 失败、D12       |
| astra_components_test_static_registration_plugin | 仅 ASTRA_REGISTER_COMPONENT，钩子 no-op                                 | 证明宏真的注册                    |
| astra_components_test_bad_abi_plugin             | 三符号齐全，ABI=999                                                       | kAbiMismatch + 句柄回收        |
| astra_components_test_missing_symbols_plugin     | 无任何 ABI 符号                                                          | kMissingSymbol + 点名符号      |
| astra_components_test_missing_abi_symbol_plugin  | 静态注册一个组件，但缺 abi 符号                                                  | 失败的加载回滚已做的注册，不留下指向已卸载代码的工厂 |

### 7.1 生命周期（9 个用例，test_component.cc）

| 用例                                                     | 断言的不变量                                  |
|--------------------------------------------------------|-----------------------------------------|
| FollowsTheDefinedPath                                  | 五条合法迁移的完整链 + 五个回调计数                     |
| EveryIllegalTransitionThrowsAndKeepsTheState           | 12 种非法组合：kInvalidTransition、状态不变、回调计数不变 |
| ShutdownFromAFinalizedComponentIsANoOp                 | 终态幂等，on_shutdown 只 1 次                  |
| ConfigureFailureLeavesTheStateUnconfigured             | kCallbackFailed、仍 kUnconfigured、可重试     |
| ActivateFailureLeavesTheStateInactive                  | 同上                                      |
| DeactivateAndCleanupFailuresLeaveTheState              | 同上                                      |
| ShutdownFailureLeavesTheStateAndCanBeRetried           | 状态不变、重试成功                               |
| ErrorMessagesNameTheOperationAndTheStates              | 消息含操作名与两个状态名                            |
| ComponentWithoutSharedOwnershipCannotUseSharedFromThis | std::bad_weak_ptr，不 abort               |

### 7.2 注册表（8 个用例，test_registry.cc）

| 用例                                                     | 断言                                            |
|--------------------------------------------------------|-----------------------------------------------|
| RegistersCreatesAndLists                               | contains/names 有序/create 状态与 shared_from_this |
| DuplicateRegistrationIsRejectedAndKeepsTheFirstFactory | 第二次 kAlreadyRegistered，第二工厂 0 次调用             |
| UnknownNamesAndEmptyArgumentsAreRejected               | kNotFound / kInvalidArgument（3 种）             |
| FactoryReturningNullIsRejected                         | kNullComponent                                |
| ConcurrentRegistrationsAndReadsAreSafe                 | 4 线程 × 25 名字并发注册 + 读，全部可见                     |
| ConcurrentDuplicateRegistrationHasExactlyOneWinner     | 成功 1、冲突 3                                     |
| LibraryScopeOwnsExactlyItsRegistrations                | 作用域外注册不受影响；unregister_library 只删该库            |
| DuplicateDuringALibraryLoadIsRecordedNotThrown         | try_register 不抛、失败记录可取出                       |

### 7.3 装载器与容器（8 + 12 个用例）

| 用例                                                     | 断言                                                                                                                         |
|--------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------|
| StaticMacroRegistersWithoutTheHook                     | 全新进程首次 load 只靠宏即注册；卸载后消失                                                                                                   |
| LoadsAPluginAndRegistersItsComponents                  | name/abi/path/is_mapped/两组件可见/条件组件不可见                                                                                      |
| DuplicateLoadReturnsTheSameLibraryObject               | 两个 loader 同一对象；drop 一个仍映射；全 drop 后注册消失                                                                                     |
| MissingLibraryFailsAndLeavesNoHandle                   | kLibraryLoadFailed、mapped_count 0                                                                                          |
| MissingSymbolIsNamedAndReleasesTheHandle               | kMissingSymbol、消息含符号与路径、后续 load 正常                                                                                         |
| MissingAbiSymbolRollsBackStaticRegistrations           | 缺 abi 符号时静态注册被回滚；未映射；Create kNotFound（不是崩溃）                                                                                |
| AbiMismatchIsRefusedBeforeTheHook                      | kAbiMismatch、消息含 999 与 1、无注册、未映射                                                                                           |
| AnInstanceKeepsTheLibraryLoadedUntilItIsDestroyed      | drop 库句柄后仍映射；实例销毁后注销 + Create kNotFound                                                                                    |
| LoadConfigureActivatePublishDeactivateCleanupUnload    | 端到端：Node 注入相等 → configure → activate → **intra 直投收到 1 条 Heartbeat** → deactivate → cleanup → unload（注册消失、Create kNotFound） |
| OneLibraryServesSeveralComponents                      | 同库两组件；卸载一个另一个仍可用；最后一个卸载后整库退休                                                                                               |
| DuplicateComponentNameIsRejected                       | kComponentAlreadyLoaded，计数不变                                                                                               |
| UnknownComponentReleasesTheFreshlyLoadedLibrary        | kNotFound，本次打开的句柄释放                                                                                                        |
| AConfigureFailureDoesNotBreakTheOtherComponents        | activate_all 抛 kCallbackFailed；失败者仍 unconfigured，先前的仍 active                                                               |
| DestructionDestroysInstancesBeforeUnloadingTheLibrary  | weak_ptr 过期、注册消失、容器死后库不映射                                                                                                  |
| LoadAfterShutdownIsRejectedAndShutdownIsIdempotent     | kInvalidState、二次 shutdown 无异常、spin_once 0                                                                                  |
| ActivateAllRejectsAFinalizedComponent                  | kInvalidState                                                                                                              |
| NullContextIsRejected                                  | kInvalidArgument                                                                                                           |
| UnloadingAnUnknownComponentIsAnError                   | kNotFound                                                                                                                  |
| AnInstanceOutlivesItsContainerAndKeepsTheLibraryMapped | 容器死后实例仍持库；实例销毁 → 库释放                                                                                                       |
| ProgramRegistrationIsVisibleInsideThePlugin（D12）       | 主程序注册 test.main_only → 插件钩子可见并注册 test.plugin_sees_main → 容器 load 成功；反向证明共享单例                                               |

### 7.4 D12 与 ASAN 的两个重点

- **D12**：普通 load 本身已经证明“插件注册对主程序可见”；D12 用例进一步证明“主程序注册对
  插件可见”。若模块是静态库，两者都会失败（插件内 contains 为假 → load sees_main 抛 kNotFound）。
- **ASAN/UBSAN**：重点看三类行为——(a) 失败加载后句柄不泄漏（LSAN）；(b) 实例先于库销毁
  （use-after-unload）；(c) 容器销毁顺序（node 弱引用先于 dlclose）。全量 72 个测试在
  `-fsanitize=address,undefined` 下通过，组件测试连跑 3 次通过。

## 8. 验收命令

以下命令在仓库根目录执行，输出为本轮实际结果。

```bash
# 1) 配置（本模块 + 全部依赖链）
cmake -S . -B build-comp -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;astra_components"

# 2) 全量重建 + 警告计数（模块与测试都带 -Wall -Wextra -Wpedantic）
cmake --build build-comp --clean-first 2>&1 | tee /tmp/astra-comp-build.log
grep -c 'warning:' /tmp/astra-comp-build.log     # -> 0

# 3) 全量测试
cd build-comp && ctest --output-on-failure
# -> 100% tests passed, 0 tests failed out of 72

# 4) 本模块测试连跑 5 次（DDS 端口/时序稳定性）
for i in 1 2 3 4 5; do ctest -R astra_components; done
# -> 每次 2/2 通过

# 5) ASAN + UBSAN 全量
cmake -S . -B build-comp-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined' \
  -DCMAKE_SHARED_LINKER_FLAGS='-fsanitize=address,undefined' \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;astra_components"
cmake --build build-comp-asan
cd build-comp-asan && ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1 \
  ctest --output-on-failure
# -> 100% tests passed, 0 tests failed out of 72

# 6) 边界与依赖方向自查
git status --short astra_components docs/design/astra_components.md
grep -rn "components" astra_rclcpp/include astra_rclcpp/src astra_rclcpp/CMakeLists.txt
# -> 无输出：rclcpp 不依赖组件层

# 7) 清理自己的构建目录
rm -rf build-comp build-comp-asan
```

本轮实测记录：

- 全量重建：379 个目标，`warning:` 0 个。
- `ctest`：72/72 通过（含本模块 `astra_components.component` 17 个用例、
  `astra_components.container` 20 个用例）。
- 本模块连跑 5 次、全量连跑 3 次：全绿。
- ASAN+UBSAN 全量：72/72 通过；组件测试连跑 3 次全绿，无 LSAN/UBSAN 报告。
- 插件 `.so` 均随测试二进制构建（`add_dependencies`，不 link 测试可执行文件），
  `$<TARGET_FILE:...>` 注入路径，因此测试只通过 dlopen 看到插件。
