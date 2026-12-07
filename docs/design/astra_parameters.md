# astra_parameters 模块详细设计（节点参数系统）

> 状态：已实现并验收（M6）。本文与代码同时交付；文档与实现不一致时，先改本文再改代码。
> 依据：`docs/00-system-architecture.md` §3/§12、`docs/01-module-design-template.md`、
> `docs/03-decisions.md`（D9 测试包名、D12 共享库、D14 直投语义、D15 测试 domain、D16 安装包可用）。
> 文中所有 `file:line` 之外的结论都在 §7/§8 有可执行证据。

## 1. 定位与边界

### 1.1 一句话定位

给一个 `astra::rclcpp::Node` 提供**类型安全**的参数声明 / 读取 / 设置 / 校验 / 变更通知 / 文件加载；
模块是**可选扩展**，节点不挂它也能正常收发。

### 1.2 做什么（5 条）

1. **声明与读取**：8 种类型（bool / int64 / double / string 及四种数组），类型由模板实参决定；
   读取类型不符或未声明都抛带参数名的异常。
2. **设置与校验**：只读、类型、范围（标量或数组逐元素）；单条与批量设置；
   批量**全有或全无**，拒绝时值一个也不变。
3. **变更回调**：`OnSetCallback` 在应用前看到本批**将要改变**的值；任一回调否决整批不生效；
   回调抛异常等价于否决。
4. **参数事件**：自建 `.idl`（模块 `astra.parameters.v1`，新声明 / 已变更 / 已删除三组），
   用真实的 `astra::rclcpp::Publisher` 发布到 `/parameter_events`；**默认关闭**，关闭时不创建 publisher。
5. **配置文件**：严格 YAML 子集（顶层 key: value + 标量 + 注释 + 空行），
   只更新已声明参数，未声明名字汇总报错，所有不支持的构造都带行号报错、绝不静默忽略。

### 1.3 不做什么（防职责膨胀）

- **不修改 `astra_rcl` / `astra_rclcpp`，也不成为它们创建普通节点的硬依赖**：
  没有 `rcl_node_init` 时的参数钩子，没有全局注册表，Node 完全不认识本模块；
  `test_parameter_optional.cc` 在链接了本模块的进程里用一个普通节点完成真实 DDS 收发，作为该边界的证据。
- **不做参数服务**：不提供远程 `get_parameters` / `set_parameters` / `describe_parameters` 的 service，
  也不做参数客户端。本期事件只是单向广播，读回需要调用方自己发普通消息。
- **不做全量 YAML**：不支持嵌套映射、列表、流式集合、锚点/别名、标签、块标量、多文档、引号 key；
  这些不是"忽略"，而是带行号的错误（§3.8）。
- **不做持久化写回**：只读文件，不生成/更新参数文件；不做 `--params-file` 式的命令行注入。
- **不做跨进程参数一致性**：两个进程各自持有自己的 server；事件不是状态同步协议。
- **不做 Node 子类**：`ParameterServer` 组合一个 `Node::SharedPtr`，不继承、不侵入 `Node` 的接口。

### 1.4 与相邻模块的接线

```text
用户代码
   |
   +-- astra::rclcpp::Node ----(SharedPtr)----> astra::parameters::ParameterServer
   |                                                 |  |  |
   |                                                 |  |  +-- load_from_file()  (src/parameter_file.cc)
   |                                                 |  +----- on-set callbacks (内存)
   |                                                 +-------- Publisher<astra.parameters.v1.ParameterEvent>
   |                                                            (只在 enable_parameter_events() 后创建)
   +-- 普通 topic 收发（与参数无关，模块不在链路上）
```

事件发布走的就是普通 `rclcpp` publisher（D14 的 `kDefault` 策略），因此它既遵循 QoS/匹配语义，
也不需要 `astra_rcl` 提供任何参数专用接口；`parameter_server.cc` 中没有一行 DDS 代码。

## 2. 依赖

### 2.1 依赖清单

| 依赖                                       | 用途                                              | 备注                                                       |
|------------------------------------------|-------------------------------------------------|----------------------------------------------------------|
| `astra::rclcpp`                          | Node / Publisher / QoS / RCLError               | PUBLIC；公开头文件 `parameter_server.hpp` 需要 `Node::SharedPtr` |
| `astra::typesupport` + `astra::protobuf` | 事件消息的 TypeSupport 与序列化                          | 只经生成的 `.pb.h/.astra.*` 使用                                |
| `astra::logging`                         | 事件发布失败时的 WARN（失败不回滚，见 §5.3）                     | PRIVATE                                                  |
| C++17 标准库                                | `std::variant`（值存储）、`std::mutex`、`std::map`、文件流 | 无第三方解析库                                                  |
| 系统                                       | `stat(2)` 判断普通文件；`strtoll/strtod` 做带溢出检查的标量解析   | 仅解析器内部                                                   |

### 2.2 依赖方向

```text
astra_parameters
  -> astra_rclcpp -> astra_rcl -> astra_rmw -> astra_rmw_cyclonedds_cpp (运行期插件)
       |              |
       |              +-> astra_typesupport -> astra_idl (构建期)
       +-> astra_clock / astra_rcpputils
  -> astra_logging -> astra_rcutils
  -> astra_parameters_events (本模块自己的消息包) -> astra_typesupport / protobuf
```

### 2.3 明确禁止

- `astra_rcl`、`astra_rclcpp` **不得**依赖本模块（依赖矩阵 docs/00 §3 没有这条边）；
  反向依赖会让"参数"变成节点的硬前提，与 §1.3 冲突。
- 本模块**不得**出现任何 DDS SDK 符号或头文件（`dds/`、`eprosarima`、`cyclonedds` 等）；
  事件通过 `rclcpp` 发布，后端可替换。
- 本模块不引入 YAML/JSON 第三方库：解析器是自己实现的受限子集（§3.8），
  依赖越少，车载环境越可控。

### 2.4 为什么两个共享库（D12）

- `libastra_parameters.so`：`astra_rclcpp` 的发布/订阅/TypeRegistry 都是进程级单例；
  本模块作为共享库保证所有使用者看到同一份状态（虽然本模块自身没有全局注册表，
  但它持有的事件 publisher 与 `rclcpp` 的直投/类型注册表必须同源）。
- `libastra_parameters_events.so`：生成的 `.astra.cc` 通过**静态初始化**把消息 TypeSupport
  注册到进程级 `TypeRegistry`。静态归档只会被"被引用的符号"拉入，而注册对象没有可引用符号，
  所以必须是共享库（D12 的同一条推理）。它同时被导出（`astra::parameters_events`，D10 的短名规则），
  但**不安装生成头文件**：事件消息是实现细节。

## 3. 对外接口契约

### 3.1 头文件清单

| 头文件                                                 | 内容                                                              | 自包含      |
|-----------------------------------------------------|-----------------------------------------------------------------|----------|
| `include/astra/parameters/parameter_errors.hpp`     | 四个异常类型                                                          | 是（只含标准库） |
| `include/astra/parameters/parameter_value.hpp`      | `ParameterType`、`ParameterValue`、类型 trait                       | 是        |
| `include/astra/parameters/parameter_descriptor.hpp` | `ParameterDescriptor`                                           | 是        |
| `include/astra/parameters/parameter_server.hpp`     | `SetResult`、`ParameterUpdate`、`OnSetCallback`、`ParameterServer` | 是        |

自包含由 `astra_add_header_check` 在构建期强制：4 个头文件各自作为独立翻译单元编译
（`build-params/astra_parameters/header_self_containment/*.cc`）。
事件消息的生成头文件**不**出现在公开头文件里，因此安装后的消费者不需要 protoc 生成物。

### 3.2 ParameterType / ParameterValue

```cpp
enum class ParameterType {
  kBool, kInt64, kDouble, kString,
  kBoolArray, kInt64Array, kDoubleArray, kStringArray,
};
const char* to_string(ParameterType type) noexcept;   // 总函数，"unknown" 兜底
```

C++ 类型映射（`ParameterValueType<T>`，也是 `declare_parameter<T>` / `get_parameter<T>` 接受的**全部**类型）：

| ParameterType | C++ 类型                      | `to_string()` 例子               |
|---------------|-----------------------------|--------------------------------|
| kBool         | `bool`                      | `true`                         |
| kInt64        | `std::int64_t`              | `-42`                          |
| kDouble       | `double`                    | `30`、`3.5`、`1e-07`、`nan`、`inf` |
| kString       | `std::string`               | 内容原样（`hello world`）            |
| kBoolArray    | `std::vector<bool>`         | `[true, false]`                |
| kInt64Array   | `std::vector<std::int64_t>` | `[1, -2]`                      |
| kDoubleArray  | `std::vector<double>`       | `[0.5, 2]`                     |
| kStringArray  | `std::vector<std::string>`  | `["a b", "c\"d"]`              |

**构造**：每个类型一个 `explicit` 构造函数；另有 `ParameterValue()`（bool false，
便于容器默认构造）、`ParameterValue(int)`（存为 int64）和 `ParameterValue(const char*)`
（存为 string）。不提供隐式转换，避免 `true` / `42` / `"x"` 选错分支。
`int` 只是构造便利：**模板 API 不接受 `int`**，`declare_parameter("n", 42)` 会在
`ParameterValueType<int>` 的 `static_assert` 处编译失败并提示改用 `std::int64_t`。

**取值**：`as_bool()`、`as_int64()`、`as_double()`、`as_string()` 与四个
`as_*_array()`。类型不符抛 `ParameterTypeError`，消息同时给出**实际类型、请求类型、访问器名**：

```text
parameter value is double; as_int64() requires int64
parameter 'count': parameter value is int64; as_double() requires double   (get_parameter<T> 加上参数名)
```

**相等**：`operator==` 要求**类型相同且值相同**；double 用精确 `==`（无容差），
NaN 不等于 NaN，`int64 30 != double 30.0`。这是 server 判断"这次 set 是否改变了什么"的唯一规则。

**to_string**：类型确定的规范单行表示，用于日志与诊断（不承诺能被 YAML 解析器读回）。
double 采用"能最短往返的十进制精度"：整数型 double 无小数部分（`30.0 → "30"`），
非有限值输出 `nan` / `inf` / `-inf`；数组元素中的 string 加双引号并转义
`\\`、`"`、`\n`、`\t`、`\r`（否则逗号和空格无法分辨）。

### 3.3 ParameterDescriptor

```cpp
struct ParameterDescriptor {
  std::string name;
  ParameterType type = ParameterType::kBool;
  bool read_only = false;
  bool has_range = false;
  std::int64_t integer_min = 0;
  std::int64_t integer_max = 0;
  double double_min = 0.0;
  double double_max = 0.0;
  std::string description;
};
```

| 字段                | 语义与不变量                                                             |
|-------------------|--------------------------------------------------------------------|
| `name`            | `declare_parameter` 用实参 `name` 覆盖它（名字实参权威），存入后两者永远一致               |
| `type`            | 必须等于默认值的类型，否则 `ParameterTypeError`；声明后不可改                          |
| `read_only`       | 所有 set 都以 `"parameter 'x' is read-only"` 拒绝；初始值来自声明                |
| `has_range`       | 只允许 int64/double/int64_array/double_array；否则 `ParameterError`      |
| `integer_min/max` | int64/int64_array 的**闭区间**；数组逐元素检查；`min > max` 拒绝；double 声明忽略这两个字段 |
| `double_min/max`  | double/double_array 的闭区间；NaN 恒不满足（视为越界）；`min > max` 拒绝             |
| `description`     | 自由文本，server 只存储和返回，不解释                                             |

范围对**声明默认值**同样生效：默认值越界时声明失败，且不留下半声明状态。

### 3.4 ParameterServer

```cpp
struct SetResult { bool successful; std::string reason; };
struct ParameterUpdate { std::string name; ParameterValue value; };
using OnSetCallback = std::function<SetResult(const std::vector<ParameterValue>&)>;

class ParameterServer {
 public:
  explicit ParameterServer(rclcpp::Node::SharedPtr node = nullptr);
  ~ParameterServer();
  // 不可拷贝

  template <typename T> T declare_parameter(const std::string& name, T default_value);
  template <typename T> T declare_parameter(const std::string& name, T default_value,
                                            const ParameterDescriptor& descriptor);
  ParameterValue declare_parameter(const std::string& name, const ParameterValue& default_value);
  ParameterValue declare_parameter(const std::string& name, const ParameterValue& default_value,
                                   const ParameterDescriptor& descriptor);

  template <typename T> T get_parameter(const std::string& name) const;
  ParameterValue get_parameter_value(const std::string& name) const;

  std::vector<ParameterDescriptor> describe_parameters() const;
  std::vector<ParameterDescriptor> describe_parameters(const std::string& prefix) const;

  SetResult set_parameter(const std::string& name, const ParameterValue& value);
  SetResult set_parameters(const std::vector<ParameterUpdate>& updates);

  using CallbackHandle = std::uint64_t;
  CallbackHandle add_on_set_parameters_callback(OnSetCallback callback);
  bool remove_on_set_parameters_callback(CallbackHandle handle);

  bool undeclare_parameter(const std::string& name);

  void enable_parameter_events(const std::string& topic = "/parameter_events");
  bool has_event_publisher() const;
  std::size_t matched_event_subscriptions() const;

  bool load_from_file(const std::string& path, std::string* error);
};
```

**构造**：组合一个 `Node::SharedPtr`。`node == nullptr` 合法：声明/读取/设置/文件加载都能用，
只有 `enable_parameter_events()` 会抛 `ParameterError`（"parameter events need a node"）。
这个设计让纯逻辑测试不需要 DDS，也让"节点不挂参数"成为可测事实，而不是口头承诺。

**declare_parameter<T>**

- 前置：`T` 是 §3.2 的 8 种类型之一；名字非空。
- 后置：返回存储的默认值；之后 `get_parameter<T>` 返回同一值；`describe_parameters()` 多一条。
- 错误：重名 → `ParameterAlreadyDeclaredError`（消息含名字，`parameter_name()` 可取回）；
  descriptor.type 与 T 不符 → `ParameterTypeError`；空名 / has_range 用在非数值类型 /
  min>max / 默认值越界 → `ParameterError`。失败时**不写入、不发事件**。
- 两个模板重载：两参版本按 T 生成 descriptor（read_only=false, has_range=false），
  三参版本用调用方给的 descriptor。类型擦除的两个重载给"值在 `ParameterValue` 里"的泛型代码用。

**get_parameter<T> / get_parameter_value**

- 未声明 → `ParameterNotDeclaredError`（含名字，`parameter_name()`）。
- 类型不符 → `ParameterTypeError`，消息形如
  `parameter 'count': parameter value is int64; as_double() requires double`。
- 返回副本；调用方拿到后与 server 不再共享可变状态。

**describe_parameters**

- 无参：全部声明，按名字升序。
- `prefix`：名字的**字节前缀**（不是路径表达式），空串等价于全部；结果仍按名字升序。
- 返回的是 descriptor 的副本，含 `name/type/read_only/has_range/边界/description`。

**set_parameter / set_parameters**

- `set_parameter` 等价于单元素 `set_parameters`，走同一条校验/回调/事件路径。
- 拒绝（`successful == false`，值不变、不发事件）：
  未声明、只读、类型不符、越界、批内重名、空名、任一回调否决。
  `reason` 指明第一条失败的规则，例如
  `parameter 'speed' is read-only`、
  `parameter 'count' is declared as int64 but the proposed value is double`、
  `parameter 'count': value 11 is outside the declared range [0, 10]`、
  `parameter 'gears': element 1 (99) is outside the declared range [0, 10]`。
- **no-op 也是一次成功**：把参数设成它已有的值返回 `{true, ""}`，**不调用回调、不发事件**。
  （"有没有改变"由 `ParameterValue::operator==` 判断。）
- 批量：先全部校验，再调用回调，再在一个锁内一次性写入，最后为**所有变化**发**一条**事件。
  任何一步失败都一个值不改（§7.1 的 `BatchSetIsAtomic` / `OneVetoKeepsTheWholeBatchOut`）。
- 空批量：`{true, ""}`，无副作用。

**add_on_set_parameters_callback**

- 返回递增句柄；`remove` 用句柄删除，未知句柄返回 false；空 `std::function` 抛 `ParameterError`。
- 回调参数是**本批将要改变的值**，按请求顺序；值没变的 update 不传入（因为不会发生改变）。
  签名按任务契约只给值不给名字：回调负责校验"值的集合"本身（上限、互斥组合等）。
- 调用顺序 = 注册顺序；**第一个否决就返回**，后面的回调不再调用。
- 回调抛异常视为否决，`reason` 为 `an on-set callback threw: <what>`。
- 回调内可以 `get_parameter` / `get_parameter_value` / `describe_parameters`
  （此时看到的是**本批之前**的值，且不会被自己的写操作阻塞）；
  不可以 `declare/set/undeclare/load_from_file/enable_parameter_events`（会自锁，§3.7）。
- 声明与删除**不**触发 on-set 回调（它们不是 set）。

**undeclare_parameter**

- 删除后 `get` 抛未声明；再次删除返回 false；事件开启时发一条 deleted 事件。
- 删除是本期为事件三组完整性提供的最小生命周期操作；它不级联、不影响其它参数。

**enable_parameter_events**

- 默认关闭。**publisher 只由本调用创建**；关闭状态下的 declare/set/undeclare 只改内存、不创建 publisher、
  不产生 DDS 流量（`has_event_publisher() == false` 是可断言的结构事实）。
- 同 topic 重复调用是 no-op；启用后换 topic 抛 `ParameterError`。
- 无 node / 空 topic 抛 `ParameterError`；topic 非法由 `create_publisher` 抛 `RCLError`。
- QoS：`QoS(100)`（reliable、volatile、keep-last 100）。volatile 的含义是**迟到的订阅者收不到历史事件**，
  这是事件（"变化通知"）而不是状态快照的语义（§5.6）。

**has_event_publisher / matched_event_subscriptions**

- 前者是"是否真的持有 publisher"的结构查询（用于断言关闭状态不建 publisher）。
- 后者是 `Publisher::matched_subscriptions()` 的快照（0 表示没有 DDS 订阅者或事件未启用），
  给测试在"事件已匹配"之后再触发变化，避免 volatile 的发现期丢样本。

**load_from_file**：见 §3.8。

### 3.5 参数事件消息（IDL）

文件：`astra_parameters/idl/parameter_events.idl`，模块 `astra.parameters.v1`
（全限定名 `astra::parameters::v1::ParameterEvent`，DDS type_name `astra::parameters::v1::ParameterEvent`）。
用 `astra_generate_idl_types(... TYPE_SUPPORT_BRIDGE)` 生成 C++ 结构体、schema 表、类型注册表与
`parameter_events_type_support.cc`（唯一实例化 XCDR1 码器的 TU，docs/design/astra_typesupport.md §9.10）。

```idl
@appendable
struct ParameterValue {
  ParameterType type;
  sequence<boolean> bool_values;
  sequence<long long> int64_values;
  sequence<double> double_values;
  sequence<string> string_values;
};
@appendable struct NewParameter     { string name; ParameterValue value; };
@appendable struct ChangedParameter { string name; ParameterValue value; };
@appendable struct DeletedParameter { string name; };
@appendable struct ParameterEvent {
  sequence<NewParameter> new_parameters;
  sequence<ChangedParameter> changed_parameters;
  sequence<DeletedParameter> deleted_parameters;
};
```

不变量：

- 一条事件只描述**一次成功操作**：一次 declare 一个 new、一次批量 set 一条事件里的 N 个 changed、
  一次 undeclare 一个 deleted。三个组在一条消息里互斥使用，接收者不需要保存旧状态就能区分"新/变/删"。
- 标量与数组共用一个 `ParameterValue`：标量是**单元素** repeated 字段，`type` 同时说明
  载荷字段与是否数组；因此不存在"空 oneof"或类型与字段不一致的合法状态。
- 事件是**变化通知**：值没变不发；事件关闭不发；发布失败不回滚（§5.3）。

#### 3.5.1 从 protobuf 迁到 IDL（S6）

迁移只换 **schema 的来源与线格式**（.idl + XCDR1，而不是 .proto + protobuf），语义一个没动：

| 项目 | 迁移前 | 迁移后 |
| --- | --- | --- |
| 定义文件 | `proto/parameter_events.proto` | `idl/parameter_events.idl` |
| 生成方式 | `astra_generate_messages`（protoc + `.astra.*` 元数据 + 静态注册） | `astra_generate_idl_types(... TYPE_SUPPORT_BRIDGE)`（结构体 + schema 表 + ops 表） |
| 类型标识 | `astra.parameters.v1.ParameterEvent`（点号） | `astra::parameters::v1::ParameterEvent`（IDL 全限定名，即 DDS type_name） |
| topic / QoS | `/parameter_events`，`QoS(100)` | 不变 |
| 分组语义 | new / changed / deleted 三组，一条事件一次成功操作 | 不变 |
| 标量表示 | 单元素 repeated 字段 + `type` 标签 | 不变（`sequence` 单元素） |
| 值的 C++ 表示 | `ParameterValue`（`std::variant`，从来不是 protobuf 动态值） | 不变，公共 API 形状不变 |
| 枚举取值 | `astra::parameters::v1::PARAMETER_TYPE_BOOL`（非限定） | `...::ParameterType::PARAMETER_TYPE_BOOL`（IDL 生成的 scoped enum） |

**`bool_values` 的码器缺陷已修复（S6-2）**：迁移当时的写法是 `sequence<octet>`（0 / 1），
因为 astra_typesupport 的 IDL 码器（`idl_type_support.hpp`）无法解码 `std::vector<bool>`：
`decode_sequence()` 用 `for (Element& element : value)` 逐元素写入，而 `std::vector<bool>` 的引用是代理类型，
绑不到 `bool&`（实测编译错误）。这是**码器的缺陷，不是参数模块的私事**——任何 `sequence<boolean>` 字段都会撞上；
S6-2 把编解码两侧都改成按下标读写（`value.resize(n); value[i] = element;`），并在
`astra_typesupport/test/idl/type_support_probe.idl` 的 `Containers.bools` 上加了空/单元素/多元素的往返测试
和与 Cyclone idlc 生成 C 代码的逐字节差分测试，于是这一行改回 `sequence<boolean>`，`MakeEventValue()`
里的 0/1 映射（`WireBool()`）也随之删除。**线格式没变**：CDR 的 boolean 本来就是 1 个 octet（0 / 1），
所以这次改动只改了生成头的成员类型（`std::vector<std::uint8_t>` → `std::vector<bool>`），字节完全一致。

**为什么不需要新的参数值表示**：事件消息里的 `ParameterValue` 只是**线上一份投影**，
模块自己的值类型是 §3.2 的 `std::variant`；两者之间的映射只有 `MakeEventValue()` 一个函数，
所以这次迁移没有触碰 `ParameterValue` 的 API，也没有引入 `google::protobuf::Message` 动态值。

### 3.6 异常类型

| 异常                              | 触发                   | 消息内容                                                   |
|---------------------------------|----------------------|--------------------------------------------------------|
| `ParameterError`                | 其它所有库内错误（基类）         | 参数名 + 规则                                               |
| `ParameterTypeError`            | 值/descriptor/读取的类型不符 | 实际类型 + 请求类型（+ 访问器名）                                    |
| `ParameterNotDeclaredError`     | get/set 未声明名字        | `parameter 'x' is not declared`，`parameter_name()`     |
| `ParameterAlreadyDeclaredError` | 重复声明                 | `parameter 'x' is already declared`，`parameter_name()` |

`set_* / load_from_file / remove_on_set_parameters_callback / undeclare_parameter` 的"业务拒绝"
**不抛异常**，而是 `SetResult{false, reason}` / false：错误码与原因属于正常控制流，
异常只留给"调用方用错了 API"。

### 3.7 线程安全

| 操作                                                                                                  | 可并发     | 说明                                                              |
|-----------------------------------------------------------------------------------------------------|---------|-----------------------------------------------------------------|
| 构造/析构                                                                                               | 否       | 与其它成员操作并发是调用方的生命周期错误                                            |
| `get_parameter` / `get_parameter_value` / `describe_parameters`                                     | 是       | 只取 `store_mutex_`；可在回调内调用                                       |
| `declare_parameter` / `set_parameter` / `set_parameters` / `undeclare_parameter` / `load_from_file` | 是（彼此串行） | 整个操作在 `set_mutex_` 下；批量的校验—回调—写入—发事件是一个原子单元                     |
| `add_on_set_parameters_callback` / `remove_...`                                                     | 是       | 只取 `callbacks_mutex_`；与 set 并发时，"本次 set 看到哪一份回调快照"取决于快照时刻，语义仍安全 |
| `enable_parameter_events` / `has_event_publisher` / `matched_event_subscriptions`                   | 是       | 只取 `event_mutex_`                                               |
| 回调内调用 `declare/set/undeclare/load/enable`                                                           | **否**   | `set_mutex_` 不可重入，会自锁；这是文档化限制                                   |

锁顺序（唯一的获取方向）：`set_mutex_ -> store_mutex_ | callbacks_mutex_ | event_mutex_`。
回调在持有 `set_mutex_` 但**不持有** `store_mutex_` 时执行，因此：

- 回调里读参数不会死锁，
- 回调看到的是本批应用前的快照，
- 其它线程的写操作被 `set_mutex_` 挡住，不会出现"回调校验的是旧值、应用的是新值"。

### 3.8 配置文件（YAML 子集）

`bool load_from_file(const std::string& path, std::string* error)`

执行顺序：

1. 解析整个文件（不持锁），得到按文件顺序排列的 name/value 列表；
2. 取 `set_mutex_`，检查每个名字是否已声明，**未声明的名字一次性全部列出**；
3. 走与 `set_parameters` 相同的校验（类型/只读/范围/回调），整文件作为**一个原子批**应用；
4. 成功时若有变化，发一条 changed 事件。

**支持**（逐条）：

| #  | 构造                 | 规则                                                                    |
|----|--------------------|-----------------------------------------------------------------------|
| 1  | 顶层 `key: value` 映射 | 一行一条；key 可含 `.`、`/`、`_`、`-` 等非指示符字符                                   |
| 2  | 空行                 | 忽略                                                                    |
| 3  | 整行注释               | `#` 为第一个非空白字符；缩进的注释行也允许                                               |
| 4  | 行尾注释               | `#` 前必须有空白；`a#b` 是字符串 `a#b`，`a #b` 是 `a`                              |
| 5  | bool               | 恰好 `true` / `false`（小写）                                               |
| 6  | int64              | `[+-]?[0-9]+`，十进制；溢出（`strtoll` ERANGE）报错                              |
| 7  | double             | 十进制小数/科学计数（`.5`、`5.`、`1e-3`）；溢出/非有限报错                                 |
| 8  | string             | 其余裸标量；含空格、`.`、`/` 都可以                                                 |
| 9  | 单引号字符串             | `''` 表示一个 `'`，内容原样；总是 string                                          |
| 10 | 双引号字符串             | 支持 `\\`、`"`、`\n`、`\t`、`\r`；其它转义报错；总是 string                           |
| 11 | 文件编码               | UTF-8 BOM 跳过；CRLF 的 `\r` 去掉                                           |
| 12 | 空文件                | 合法的空映射，返回 true 且不改任何参数                                                |
| 13 | 只更新已声明参数           | 未声明名字汇总报错，且整文件不应用                                                     |
| 14 | 类型                 | 文件值类型必须等于声明类型，**无隐式转换**：`30` 是 int64，`30.0` 才是 double，`"30"` 是 string |

**不支持**（每一条都是带 `path:line:` 的错误，绝不跳过）：

| #  | 构造                                        | 错误片段                                                                                          |
|----|-------------------------------------------|-----------------------------------------------------------------------------------------------|
| 1  | 嵌套映射 / 缩进                                 | `unexpected indentation: nested mappings, sequences and multi-line scalars are not supported` |
| 2  | `key:` 后无值（含 `key: # comment`）            | `... has no value (nested mappings and null values are not supported)`                        |
| 3  | 列表 / 序列（`- item`、值是 `- ` 开头）              | `sequence entries are not supported` / `sequences are not supported`                          |
| 4  | 流式集合 `[1, 2]` / `{a: 1}`                  | `flow collections are not supported`                                                          |
| 5  | 锚点 `&x` / 别名 `*x`                         | `anchors and aliases (& and *) are not supported`                                             |
| 6  | 标签 `!tag`                                 | `tags (!) are not supported`                                                                  |
| 7  | 块标量 `                                     | ` / `>`                                                                                       | `block scalars (| and >) are not supported` |
| 8  | 多文档标记 `---` / `...`                       | `document markers are not supported`                                                          |
| 9  | 重复 key                                    | `duplicate key 'x' (first defined on line N)`                                                 |
| 10 | 引号 key / 指示符开头 key                        | `... starts with the YAML indicator ...`                                                      |
| 11 | 没有冒号的行                                    | `expected 'key: value' (a top-level line must be a mapping entry)`                            |
| 12 | 值里出现内联映射 `a: b`                           | `inline mappings are not supported (quote a value that contains ': ')`                        |
| 13 | 引号值后还有非注释字符                               | `unexpected characters after the quoted value`                                                |
| 14 | 未闭合引号 / 未知转义                              | `unterminated ...` / `unsupported escape '\q' ...`                                            |
| 15 | 整数/浮点溢出                                   | `integer '...' is outside the int64 range` / `double '...' is outside the double range`       |
| 16 | YAML 1.1 的 `yes/no/on/off/null/~/inf/nan` | `unsupported YAML scalar 'yes' ...`（要字符串请加引号）                                                 |
| 17 | 未声明参数                                     | `path: parameters are not declared: a, b (declare them before loading a file)`                |
| 18 | 只读 / 类型不符 / 越界 / 回调否决                     | `path: <与 set_parameters 相同的 reason>`                                                         |

**语义细节**：

- 错误格式：语法错误 `path:line: message`；语义/I/O 错误 `path: message`。`error` 可为 `nullptr`。
- 非普通文件（目录、设备）报 `not a regular file`；不存在报 `cannot open the file for reading`。
- 非十进制写法（`0x10`、`1_000`）按 string 处理；如果目标参数不是 string，会以**类型不符**报错
  （不会静默变成另一个整数）。
- 文件顺序保留在 update 列表里，因此错误信息与回调看到的顺序是文件顺序。
- 数组参数**不能**从文件加载（没有列表语法）：文件的 `gears: [1, 2]` 是流式集合错误，
  `gears: 1` 是类型不符；数组只能由程序声明/设置。

## 4. 内部结构

### 4.1 文件划分

| 文件                                                       | 职责                                                      |
|----------------------------------------------------------|---------------------------------------------------------|
| `include/astra/parameters/parameter_errors.hpp`          | 4 个异常类型（header-only，消息构造就在构造函数里）                        |
| `include/astra/parameters/parameter_value.hpp`           | 类型枚举、值类、`ParameterValueType<T>` trait（模板 API 的唯一定义处）    |
| `include/astra/parameters/parameter_descriptor.hpp`      | descriptor 的结构定义与字段语义                                   |
| `include/astra/parameters/parameter_server.hpp`          | 公开 API（模板函数在此内联，非模板转发到 `Impl`）                          |
| `src/parameter_value.cc`                                 | variant 访问、错误消息、`to_string` 的 double/数组/引号渲染            |
| `src/parameter_server.cc`                                | `ParameterServer::Impl`：存储、锁、校验、回调、proto 映射、事件发布、文件加载编排 |
| `include/astra/parameters/detail/parameter_file.hpp/.cc` | YAML 子集解析器（私有头，不安装）与文件读取                                |
| `idl/parameter_events.idl`                              | 事件消息定义（`astra.parameters.v1`）                           |
| `test/idl/parameter_test.idl`                           | 测试专用消息（`astra.test.parameters.v1`，D9）                     |

### 4.2 数据结构

```cpp
struct Entry { ParameterDescriptor descriptor; ParameterValue value; };

std::map<std::string, Entry> parameters_;   // 有序：describe 的稳定顺序
std::vector<std::pair<CallbackHandle, OnSetCallback>> callbacks_;
CallbackHandle next_callback_handle_ = 1;

std::shared_ptr<rclcpp::Publisher<v1::ParameterEvent>> publisher_;
std::string topic_;                          // 启用后记录，用于"同 topic 幂等/换 topic 报错"
```

| 锁                  | 保护                       | 谁取                                                    |
|--------------------|--------------------------|-------------------------------------------------------|
| `set_mutex_`       | 整个变更操作的串行化（校验—回调—写入—发事件） | declare / set / set_parameters / undeclare / load（根锁） |
| `store_mutex_`     | `parameters_` 的读写        | 上述写路径 + get / describe（可并发读）                          |
| `callbacks_mutex_` | 回调列表与句柄计数器               | add / remove / set 时的快照                               |
| `event_mutex_`     | `publisher_` / `topic_`  | enable / publish / has / matched                      |

`set_mutex_` 是根：所有会改变 store 的入口先取它，因此 `store_mutex_` 的短临界区之间不会插入另一个写者；
`get/describe` 只取 `store_mutex_`，所以既不会被回调阻塞，也永远不会看到"批量写了一半"的状态
（写入循环在同一个 `store_mutex_` 临界区内完成）。

### 4.3 声明流程

```text
declare_parameter_value(name, value, descriptor)
  1. ValidateName(name)                     // 空名 -> ParameterError
  2. ValidateDescriptor(name, descriptor, value)
       - descriptor.type == value.type()
       - has_range 只允许数值类型；min <= max
       - default 在范围内
  3. lock(set_mutex_)
       lock(store_mutex_)
         if parameters_.count(name) -> throw ParameterAlreadyDeclared(name)
         parameters_.emplace(name, {descriptor 且 name 覆盖, value})
       unlock(store_mutex_)                  // 事件发布不持有 store 锁
       publish(new_parameters = [{name, value}])   // 无 publisher 时直接返回
     unlock(set_mutex_)
  4. 返回存储的 value
```

失败路径在步骤 1/2/3 的写入之前返回，因此"失败不留半声明、不发事件"是结构性保证。

### 4.4 设置流程（原子性所在）

```text
set_parameters(updates)
  lock(set_mutex_)
    ApplyLocked(updates, &changed):
      lock(store_mutex_)
        for update:
          空名 / 批内重名            -> 整个请求失败
          未声明                    -> 失败
          read_only                 -> 失败
          type != declared type     -> 失败
          range 越界（标量或元素）  -> 失败
          value != current          -> changed.push({name, value})
      unlock(store_mutex_)          // 回调期间释放，回调可读 store
      if changed.empty(): return {true, ""}        // 没有变化：不回调、不发事件
      snapshot callbacks (callbacks_mutex_)
      for callback in 注册顺序:
        result = callback(changed 的值, 请求顺序)
        抛异常 / successful==false -> return {false, reason}   // 一个值也没写
      lock(store_mutex_)
        for item in changed: parameters_[item.name].value = item.value
      unlock(store_mutex_)
    if 失败或 changed.empty(): return result
    publish(changed_parameters = changed)
  unlock(set_mutex_)
  return {true, ""}
```

三个关键点：

1. **校验先于任何写入**，且校验与写入之间只有回调（一个受 `set_mutex_` 保护、不会改变 store 的步骤），
   所以"部分应用"不可能发生。
2. 回调在 `store_mutex_` 之外执行：回调读参数不会死锁，看到的是本批之前的值。
3. 事件在写入之后发布，且携带整批 changed；接收者看到的顺序与 apply 顺序一致。

### 4.5 事件映射与发布

- `MakeProtoValue`：标量写单元素 repeated 字段，数组写 N 个元素；`type` 与字段同源，
  不会出现类型与载荷不一致。
- `declare` → 一条 `new_parameters`；`set_parameters` → 一条 `changed_parameters`（整批）；
  `undeclare` → 一条 `deleted_parameters`。
- `Publish(event)`：在 `event_mutex_` 下复制 publisher 的 `shared_ptr`，释放锁后调用
  `Publisher::publish`。复制保证即使 enable 与 publish 交错也不会访问半构造对象；
  释放锁保证 DDS 写入不阻塞 `enable/has/matched`。
- 发布异常（节点已关闭、序列化失败）被捕获并记为 WARN（`astra::logging`，logger
  `astra.parameters`），**不影响返回值**：状态确实已改变，报告 set 失败会是假话（§5.3）。

### 4.6 YAML 解析器

逐行状态机，不做通用 YAML 解析：

```text
for each line (1-based):
  strip BOM (only line 1) / trailing \r
  blank or first non-space == '#'            -> skip
  starts with "---" or "..."                 -> document marker error
  leading space/tab on a content line        -> indentation error
  line starts with '-' + space/EOL           -> sequence error
  line starts with '[' or '{'                -> flow collection error
  找第一个后跟空白或 EOL 或 '#' 的 ':'        -> 没有 -> expected 'key: value'
  key = 冒号前文本（去尾部空白），校验指示符/控制字符
  重复 key                                   -> duplicate（带首次行号）
  value 去前导空白；空/仅注释                -> no value error
  按首字符分派：
    [ { | > & * ! - <space>                  -> 对应的不支持错误
    ' "                                      -> ParseQuoted（单/双引号、转义、尾随字符检查）
    其它                                      -> 去掉行尾注释（# 前必须有空白）
                                               拒绝内联映射（": "）
                                               InferValue
  InferValue: true/false -> bool
              YAML 1.1 保留词 -> 错误
              [+-]?digits -> int64（溢出检查）
              带小数点/指数 -> double（溢出/非有限检查）
              其它 -> string
```

解析结果按文件顺序保存为 `std::vector<ParameterUpdate>`，随后交给 `Impl::LoadFromFile` 完成
§3.8 第 2–4 步。解析阶段完全不接触 server 状态，因此语法错误不会产生任何副作用。

### 4.7 生命周期与状态机

```text
ParameterServer(node == nullptr)
  +-- 声明/读取/设置/文件     可用
  +-- enable_parameter_events -> ParameterError（无 node）

ParameterServer(node)
  events: OFF --enable_parameter_events(topic)--> ON(topic)
          ON --enable(same topic)--> ON（幂等）
          ON --enable(other)--> 抛错，仍 ON(原 topic)
          任何状态 --has_event_publisher()--> OFF:false / ON:true

~ParameterServer
  - publisher_ 先于 node_ 释放（成员析构逆序），DDS writer 随 publisher 关闭
  - 之后 node 若还有其它实体，仍可正常收发（模块没有留下任何 node 级状态）
```

没有 init/fini，没有进程级注册表；server 析构后其参数状态消失。
节点被 `Context::shutdown()` 强行关闭后，server 的 set 仍会改内存，但事件发布被 `publish` 的异常路径
转成 WARN，不影响返回值。

## 5. 失败与边界

### 5.1 参数操作

| 情况     | 行为                                                                                |
|--------|-----------------------------------------------------------------------------------|
| 空名字    | declare 抛 `ParameterError`；set 返回 `{false, "a parameter name must not be empty"}` |
| 重复声明   | `ParameterAlreadyDeclaredError`（含名字）                                              |
| 未声明读/写 | get 抛 `ParameterNotDeclaredError`；set 返回 false + reason（含名字）                      |
| 类型不符   | get 抛 `ParameterTypeError`；set 返回 false + 声明类型/提议类型                               |
| 只读     | set 返回 false + `read-only`                                                        |
| 越界     | set 返回 false + 值/区间；数组指出元素下标                                                      |
| 批内重名   | 整个批量失败，一个值不改                                                                      |
| 值未变    | 成功 no-op：不回调、不发事件                                                                 |
| 空批量    | 成功，无副作用                                                                           |

### 5.2 回调

- 任一回调 `successful == false`：整批不应用，reason 原样返回（空 reason 用默认文案）。
- 回调抛 `std::exception` / 非标准异常：视为否决，reason 含异常文本，整批不应用。
- 回调内再调 `set/declare/undeclare/load/enable`：`set_mutex_` 自锁（文档化限制，不做递归锁——
  递归锁会让"回调内嵌套 set"产生不可推理的半个批量）。回调内读参数是允许且被测试覆盖的。
- 回调列表在每次 set 的校验阶段取快照；并发 add/remove 不会让当前批次看到撕裂的列表。

### 5.3 事件

- 未启用：`publisher_` 为空，`Publish` 直接返回；不创建任何 publisher，不产生 DDS 流量。
- 启用后发布失败（节点已 shutdown、序列化失败）：捕获 → WARN → set 仍返回成功。
  理由：参数已经改变，把 set 报成失败会让调用方以为可以重试，而重试是 no-op。
- 发布是 `QoS(100)` volatile：匹配之前的样本不重放；需要"从当前状态开始"的消费者应自行拉取
  （本期不提供拉取协议，见 §5.6）。
- 一条事件只含一组（new/changed/deleted），三组同时非空不是本实现的产物（测试按此断言）。

### 5.4 文件

| 情况              | 行为                                                           |
|-----------------|--------------------------------------------------------------|
| 文件不存在 / 目录 / 设备 | false + `path: cannot open ...` / `path: not a regular file` |
| 空文件             | true，不改任何参数                                                  |
| 语法错误            | false + `path:line: message`；不改任何参数                          |
| 未声明名字           | false + 所有未声明名字（文件顺序）；不改任何参数                                 |
| 类型不符 / 只读 / 越界  | false + `path: reason`；整文件不应用                                |
| 回调否决            | false + `path: reason`；整文件不应用                                |
| 部分声明合法、部分非法     | 一个也不应用（整文件是一个原子批）                                            |

### 5.5 并发与析构

- 4 线程 × 1000 次的 get/set 无数据竞争（ASAN/UBSAN 下同样通过）；每个参数只有一个写者时，
  读回值等于该写者的最后一次写。
- `describe` 在并发写期间返回某一时刻的一致快照（`store_mutex_` 内构造副本）。
- server 析构与任何成员调用并发是调用方错误；节点与 server 的推荐用法是 server 在节点之后声明
  （离开作用域时先析构 server，再析构节点），这样事件发布不会在节点析构期间发生。
- 事件 publisher 的 `shared_ptr` 复制使"enable 与 publish 并发"安全；`enable` 内部
  `create_publisher` 失败（非法 topic/节点已关闭）抛 `RCLError`，publisher 保持为空，状态仍为 OFF。

### 5.6 已知边界（明确不做）

1. **无参数服务/客户端**：没有远程 get/set/describe 的请求-响应语义，事件不是状态同步协议。
2. **事件不可回放**：volatile；晚加入者看不到历史。如果将来需要"当前全量"，应新增
   transient-local 或一个显式的 describe 消息，而不是改现有事件的语义。
3. **数组不能从 YAML 加载**：子集没有列表语法，数组只能由程序设置。
4. **无删除回调**：删除只发事件，不征询 on-set 回调（回调契约是"set"）。
5. **回调看不到名字**：`OnSetCallback` 的签名由任务契约固定为值列表；需要按名字校验的场景应把名字
   编码进值（例如结构体字符串）或等待签名演进（属接口变更，不在本期）。
6. **double 精确比较**：NaN 永远"有变化"，每次 set 都会发事件；这是精确相等语义的直接推论。
7. **无参数文件写回**：不生成 YAML，不做持久化。

## 6. 扩展点

### 6.1 新增一种参数类型

需要改的位置（集中、可枚举）：

1. `ParameterType` 枚举末尾追加（**不能插入**：`ParameterValue::type()` 依赖枚举顺序与 variant
   下标一一对应）；
2. `ParameterValue::Storage` variant 追加同序类型 + 构造函数 + `as_xxx()`；
3. `ParameterValueType<T>` 特化 + `detail::IsParameterValueType` 特化；
4. proto 的 `ParameterType` 枚举与 `ParameterValue` 载荷字段 + `MakeProtoValue` 分支。

**不需要**改：`ParameterServer` 的锁/批量/回调/事件编排、YAML 解析器（其语法只产出标量，
新类型的文件语法需要单独设计）、`astra_rcl`/`astra_rclcpp`。
守住不变量的测试：`ParameterValue.TypeMatchesConstructor`（枚举↔variant 顺序）、
`TypeTraitsMatchTheEnum`、`EverySupportedTypeRoundTrips`、事件测试的 8 类型载荷断言。

### 6.2 新增一种配置格式

写一个解析函数输出 `std::vector<ParameterUpdate>`，然后复用
`Impl::LoadFromFile` 的"未声明汇总 → ApplyLocked → 发布 changed"路径。
**不需要**改存储、锁、回调或事件代码；新格式的"不支持构造"必须像 §3.8 一样逐条报错。

### 6.3 替换事件传输

`Impl::EnableEvents/Publish/MatchedEventSubscriptions` 是唯一知道传输的地方；
换成 service/共享内存/其它 topic 只需改这三个函数，公开 API 与事件内容不变。

### 6.4 扩展点的不变量

- 任何新增能力都不得让 `astra_rcl` / `astra_rclcpp` 依赖本模块（§2.3）。
- 任何写路径都必须经过 `ApplyLocked` 的"先校验、后写入"结构；新增一个绕过它的写入口
  会破坏 §4.4 的原子性证明。
- 新增一个枚举值不得改变已有值的数值（proto 与 C++ 两侧都是线上契约）。

## 7. 测试策略

### 7.1 用例清单（7 个可执行文件，52 个用例）

**astra_parameters.value（8）** —— 值类型本身，无 DDS、无文件：

| 用例                                 | 断言的不变量                                       |
|------------------------------------|----------------------------------------------|
| `TypeMatchesConstructor`           | 8 个构造函数产出对应的 `ParameterType`；枚举↔variant 顺序一致 |
| `AccessorsReturnTheStoredValue`    | 每个访问器返回存储值（含四种数组）                            |
| `WrongAccessorThrowsWithBothTypes` | 类型不符抛 `ParameterTypeError`，消息含实际类型/请求类型/访问器名 |
| `EqualityIsExactAndKeepsTheType`   | 类型与值都相同才相等；int64 30 != double 30；NaN != NaN  |
| `ToStringRendersEveryType`         | 8 种类型的规范渲染（含整型 double、指数、数组引号转义、nan）         |
| `TypeNamesAreTotal`                | 枚举名全覆盖；越界值返回 `unknown`，不返回 null              |
| `TypeTraitsMatchTheEnum`           | trait 的 `type` 与枚举一致                         |
| `EverySupportedTypeRoundTrips`     | `From/To` 对 8 种类型往返不变                        |

**astra_parameters.server（20）** —— node-less，纯存储/校验：

| 用例                                                 | 断言的不变量                                           |
|----------------------------------------------------|--------------------------------------------------|
| `DeclareReturnsTheDefaultAndStoresEveryType`       | 8 类型声明返回值 = 存储值 = 读取值                            |
| `DuplicateDeclarationThrowsWithTheName`            | 重复声明抛错且消息/访问器含名字，旧值不变                            |
| `EmptyNameIsRejected`                              | 空名抛 `ParameterError`                             |
| `DescriptorIsStoredAndDescribed`                   | name 被覆盖；read_only/has_range/边界/description 原样返回 |
| `DescriptorTypeMismatchIsRejected`                 | descriptor 类型不符抛错，且没有留下声明                        |
| `RangeRequiresANumericTypeAndOrderedBounds`        | 非数值 has_range、min>max 都拒绝                        |
| `DefaultOutsideTheRangeIsRejected`                 | 越界默认值拒绝且未声明                                      |
| `GetOfAMissingParameterThrowsWithTheName`          | 未声明读抛错，消息与 `parameter_name()` 含名字                |
| `GetWithTheWrongTypeThrowsWithBothTypesAndTheName` | 读类型不符抛错，消息含名字 + 两类型                              |
| `SetStoresAndReturnsSuccess`                       | 正常 set 成功并更新值                                    |
| `SetRejectionsLeaveTheValueAlone`                  | 未声明/类型不符拒绝且旧值不变                                  |
| `ReadOnlyParameterRejectsEverySet`                 | 只读拒绝、reason 含 read-only                          |
| `RangeViolationRejectsScalarsAndArrayElements`     | 标量与数组元素越界都拒绝，数组指出下标                              |
| `DoubleRangeAcceptsInclusiveBoundsAndRejectsNaN`   | 闭区间端点通过；NaN 视为越界                                 |
| `DescribeIsOrderedAndPrefixed`                     | 按名字升序；prefix 是字节前缀；空结果                           |
| `BatchSetIsAtomic`                                 | 未声明/重名使整批失败；合法批全部生效；空批成功                         |
| `StringsAndArraysRoundTrip`                        | 含首尾空格的字符串、字符串数组（含逗号/空格）原样往返                      |
| `SetWithTheSameValueIsANoOpSuccess`                | 同值 set 成功                                        |
| `UndeclareRemovesTheParameter`                     | 删除后读抛错；重复删除 false；describe 为空                    |
| `EventsCannotBeEnabledWithoutANode`                | 无 node 时 enable 抛 `ParameterError`；无 publisher   |

**astra_parameters.callbacks（10）** —— 否决与原子性：

| 用例                                               | 断言的不变量                             |
|--------------------------------------------------|------------------------------------|
| `VetoKeepsTheOldValueAndReportsItsReason`        | 否决 → 旧值不变、reason 原样返回              |
| `OneVetoKeepsTheWholeBatchOut`                   | 批里一个值被否决，另一个"合法"值也不落盘              |
| `NoOpSetDoesNotInvokeACallback`                  | 同值 set 不调用回调且成功                    |
| `DeclarationDoesNotInvokeACallback`              | 声明不触发 on-set 回调                    |
| `CallbacksRunInOrderAndTheFirstVetoWins`         | 注册顺序执行；第一个否决后不再调用后续                |
| `CallbackSeesTheChangedValuesInRequestOrder`     | 回调收到的值 = 变化项，顺序 = 请求顺序             |
| `CallbackMayReadTheStoreAndSeesThePreBatchValue` | 回调内读参数不死锁，读到批前值                    |
| `AThrowingCallbackIsAVeto`                       | 回调抛异常 → 整批不应用，reason 含异常文本         |
| `CallbackCanBeRemoved`                           | 删除后不再调用；未知句柄 false                 |
| `EmptyCallbackIsRejected`                        | 空 std::function 抛 `ParameterError` |

**astra_parameters.file（10）** —— YAML 子集正负例：

| 用例                                               | 断言的不变量                                                                                                                 |
|--------------------------------------------------|------------------------------------------------------------------------------------------------------------------------|
| `LoadsTheSupportedScalarForms`                   | bool/int64/double/string（含空格、引号内 `#`、`a#b`、行尾注释）全部正确；声明类型不变                                                            |
| `AcceptsCrLfBomAndEmptyFiles`                    | CRLF、BOM、空文件都正确                                                                                                        |
| `UndeclaredNamesAreAllListedAndNothingIsApplied` | 未声明名字全部列出；已声明参数也不改                                                                                                     |
| `TypeMismatchIsAnErrorAndKeepsTheOldValue`       | 文件值类型与声明不符 → 错误、旧值不变（无隐式转换）                                                                                            |
| `ReadOnlyParameterRejectsTheFile`                | 只读参数 → 错误、旧值不变                                                                                                         |
| `CallbackVetoAppliesToTheWholeFile`              | 文件批的回调否决 → 一个值不改                                                                                                       |
| `QuotedStringsSupportEscapesAndEmbeddedHashes`   | 双引号转义、单引号 `''` 与内嵌 `#` 往返                                                                                              |
| `MissingFilesAndNonRegularFilesAreReported`      | 不存在/目录都给可读错误                                                                                                           |
| `NullErrorPointerIsAccepted`                     | `error == nullptr` 合法                                                                                                  |
| `EveryUnsupportedConstructIsALocatedError`       | 24 种不支持/非法构造逐条报错，且错误含行号（嵌套、序列、流集合、锚点/别名、标签、块标量、多文档、重复 key、无冒号、空值、内联映射、引号后杂字符、未闭合引号、未知转义、int/double 溢出、yes/null、引号 key） |

**astra_parameters.concurrency（1）**：

| 用例                                         | 断言的不变量                                               |
|--------------------------------------------|------------------------------------------------------|
| `FourThreadsGetAndSetOneThousandTimesEach` | 4 线程 × 1000 次 set+读回+跨读另一参数；零失败；最终值等于各自最后一次写；无崩溃/无异常 |

**astra_parameters.events（2）** —— 真实 DDS、独立 participant：

| 用例                                            | 断言的不变量                                                                                                                                   |
|-----------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------|
| `DisabledCreatesNoPublisherAndEmitsNothing`   | 未 enable 时 `has_event_publisher()==false`；declare/set/undeclare 后仍 false；同一订阅者在 500 ms 内收到 0 条；enable 后匹配成功并收到事件（正对照，证明 0 条不是监听坏了）       |
| `EnabledPublishesNewChangedAndDeletedEntries` | 等 publisher 匹配后才触发；8 种类型的 declare 事件内容正确且另外两组为空；一个 8 项批量只发一条、含 8 个 changed 且顺序/值正确；undeclare 发一条 deleted；同 topic 重复 enable 幂等、换 topic 抛错 |

**astra_parameters.optional（1）**：

| 用例                                          | 断言的不变量                                                              |
|---------------------------------------------|---------------------------------------------------------------------|
| `AnOrdinaryNodeWorksWhileTheModuleIsLinked` | 进程链接了 `libastra_parameters.so`、但没有构造任何 server 时，普通节点仍完成真实 DDS 发布/订阅 |

### 7.2 测试拓扑与 DDS domain

- 事件与可选性测试使用 **domain 9**（D15：测试只用 2..10，避开内核 ephemeral 端口区间）。
- 事件测试在**同一进程建两个 context**（两个 participant）：server 节点在 A，监听节点在 B，
  监听订阅显式 `use_intra_process = false`，因此样本一定经过 DDS 而不是直投（D14）。
- 触发顺序固定为：创建 publisher → 等 `matched_event_subscriptions() > 0` → 再 declare/set/undeclare。
  volatile QoS 下这是"不丢样本"的前提；测试不允许用 sleep 猜发现。
- participant 创建带退避重试（`MakeContext`，12 次，100 ms..1 s），原因是刚销毁的 participant
  异步释放 UDP 端口（与 astra_rclcpp §7.4 同一个已知 flake）。

### 7.3 契约测试

- **头文件自包含**：`astra_add_header_check` 编译 4 个公开头文件各自的翻译单元。
- **类型集合契约**：`TypeTraitsMatchTheEnum` + `EverySupportedTypeRoundTrips` 覆盖 8 种类型；
  新增类型若忘记加特化会在编译期 `static_assert` 失败。
- **事件消息契约**：两个事件用例断言三组互斥、标量单元素、数组逐元素、字段名与值。
- **安装契约**：`cmake --install` 后 `astraTargets.cmake` 中目标名为 `astra::parameters` /
  `astra::parameters_events`（D10），且不引用构建树路径；一个只 `find_package(astra)` +
  `target_link_libraries(consumer astra::parameters)` 的外部工程可用（§8.2 有运行记录）。

### 7.4 mock

无。所有测试用真实实现：纯逻辑测试不建 context（省掉 DDS 的不确定性），
DDS 测试用真实 Cyclone 后端与真实订阅。没有 fake 后端参与，因为本模块不接触 rmw 边界；
"事件是否真的上总线"必须由真实订阅证明，mock 反而会掩盖契约。

### 7.5 本机运行记录

见 §8.2。

## 8. 验收标准

### 8.1 命令

```bash
# 1) 配置（本模块 + 依赖链；不构建 examples/components）
cmake -S . -B build-params -G Ninja -DASTRA_BUILD_EXAMPLES=OFF \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;astra_parameters"

# 2) 零警告构建（-Wall -Wextra -Wpedantic 由 astra_target_defaults 统一加）
cmake --build build-params -j 8

# 3) 全模块回归（77 个用例）
cd build-params && ctest -j1 --output-on-failure

# 4) ASAN + UBSAN（同一份用例）
cmake -S . -B build-params-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" \
  -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined" \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;astra_parameters"
cmake --build build-params-asan -j 8
cd build-params-asan && ASAN_OPTIONS=detect_leaks=1 ctest -j1 --output-on-failure

# 5) 本模块用例可按名字过滤
cd build-params && ctest -R '^astra_parameters\.' -j1
```

### 8.2 本机验收记录（2026-12-04，gcc 9.5.0 / cmake 3.28.3 / Cyclone DDS 11.0.1）

| 项                        | 结果                                                                                                              |
|--------------------------|-----------------------------------------------------------------------------------------------------------------|
| 零警告构建（全 101 个目标，含 7 个测试） | `grep -c 'warning:' = 0`                                                                                        |
| 全模块 ctest                | **77/77 通过**（本模块 7 个套件、52 个用例全部通过），总耗时 10.33 s                                                                  |
| ASAN + UBSAN 构建          | 379 个目标，0 warning                                                                                               |
| ASAN + UBSAN ctest       | **77/77 通过**，无 sanitizer 诊断                                                                                     |
| 事件测试稳定性                  | 单独重复运行 10 次，0 失败                                                                                                |
| 安装 + 外部消费者               | `cmake --install` 到临时前缀成功；只 `find_package(astra)` + 链 `astra::parameters` 的工程构建并运行，exit 0；`ldd` 解析到安装前缀里的两个 .so |
| 边界自查                     | `git status` 未出现本模块与本文档之外的改动（见 §8.3）                                                                            |

### 8.3 边界自查

本模块只新增/修改：

```text
astra_parameters/CMakeLists.txt
astra_parameters/include/astra/parameters/parameter_errors.hpp
astra_parameters/include/astra/parameters/parameter_value.hpp
astra_parameters/include/astra/parameters/parameter_descriptor.hpp
astra_parameters/include/astra/parameters/parameter_server.hpp
astra_parameters/idl/parameter_events.idl
astra_parameters/src/parameter_value.cc
astra_parameters/src/parameter_server.cc
astra_parameters/include/astra/parameters/detail/parameter_file.hpp
astra_parameters/src/parameter_file.cc
astra_parameters/test/parameter_test_support.hpp
astra_parameters/test/parameter_dds_support.hpp
astra_parameters/test/test_parameter_*.cc            （7 个）
astra_parameters/test/idl/parameter_test.idl
docs/design/astra_parameters.md
```

未改动 `astra_rcl`、`astra_rclcpp`、`astra_rmw*`、`astra_typesupport`、`astra_idl`、`cmake/`、
`docs/00-03`、顶层 `CMakeLists.txt`。测试 proto 使用模块私有包名 `astra.test.parameters.v1`（D9）；
事件 proto 使用产品包名 `astra.parameters.v1`（它不是测试夹具）。

### 8.4 已闭合与未闭合

已闭合：

- 任务要求的 3 个头文件、事件 proto/发布、YAML 子集、7 组测试、ASAN/UBSAN、零警告、安装可用。
- "关闭事件不建 publisher"是**结构断言**（`has_event_publisher()`）+ DDS 静默断言 + 正对照三重证据。
- 回调否决的原子性在 set 与 load_from_file 两条入口上都有用例。

未闭合（明确的本期边界，不是缺陷）：

- 参数服务/远程读回（§5.6.1）、事件回放/全量快照（§5.6.2）、数组的文件语法（§5.6.3）、
  删除回调（§5.6.4）、回调携带名字（§5.6.5）。这些都需要接口级决策，属于下一期。

