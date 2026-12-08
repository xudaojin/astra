# astra_rclpy —— Python 客户端（对标 rclpy）

> 一句话定位：**astra_rclpy 是 astra_rcl C ABI 之上的 Python 客户端**，用 ctypes 直连 `libastra_rcl.so`，
> 用 schema 驱动的纯 Python 编解码器处理字节，用 astra_idl 生成的 Python 消息类描述类型。
> 它让一个只有 `python3` 的进程能发布、订阅、定时与查询图，而**不需要编译任何东西**。

目录：

| 节 | 内容 |
|---|---|
| §1 | 目标与非目标 |
| §2 | 分层：astra_rclpy → astra_rcl C ABI → astra_rmw → DDS |
| §3 | Context / Node 与生命周期（幂等、with、默认 context） |
| §4 | Node 侧 API：create_*、QoSProfile、图查询 |
| §5 | 消息类与类型注册表（生成、标识、schema hash） |
| §6 | 编码规则（XCDR1）与不支持项 |
| §7 | 线程与 spin 模型 |
| §8 | 测试（含跨语言双向一致性） |
| §9 | 限制：ctypes 开销、不支持项、与 rclcpp/rclpy 的差异 |

## 1. 目标与非目标

### 1.1 目标

1. **形状对齐 rclpy**：`init()`/`shutdown()`/`ok()`、`Context`、`Node`、`create_publisher(msg_type, topic, qos)`、
   `create_subscription(msg_type, topic, callback, qos)`、`create_timer(period, callback)`、
   `spin()`/`spin_once()`、`Executor`/`SingleThreadedExecutor`/`MultiThreadedExecutor`、`QoSProfile` 与三个策略枚举、
   生成的 Python 消息类（`__slots__`、`get_fields_and_field_types()`、`__eq__`、`__repr__`）。
   一份在 rclpy 与 astra_rclpy 之间切换的代码，改动应当只在 import 与消息包名上。
2. **不编译即可用**：安装后只要把 `<prefix>/share/astra/python` 放进 `PYTHONPATH`，`import astra_rclpy` 就能用；
   `ctypes` 加载 `libastra_rcl.so`，没有 pybind11、没有 wheel、没有编译器。
3. **一条字节通路**：发布走 `astra_rcl_publish_serialized`，接收走 `astra_rcl_take_serialized`，编码/解码在 Python 侧。
   **C 层不回调 Python**，所以没有“Python 回调卡在 DDS 线程里”这一类问题。
4. **与 C++ 逐字节一致**：同一类型、同一值，`astra_rclpy.codec` 与 `astra::typesupport::TypeSupport<T>` 必须产出同一串字节
   （§8 的双向用例守住，两个方向都测，并直接比较字节）。
5. **可有可无**：`codec`/`registry`/`message` 在**没有 `libastra_rcl.so` 的进程里也能 import 与工作**
   （离线解码一段字节不需要中间件）。

### 1.2 非目标

- **不做执行器的完整等价物**：没有 callback group、没有 mutually exclusive / reentrant 语义，没有 service/action 的调度语义
  （`astra_rcl` 目前也没有 service/action）。
- **不做 RMW 层的 Python 绑定**：只用 C ABI 已经导出的能力；缺的能力明确报“不支持”（§9），不自己造。
- **不做性能优化**：每样本的编解码是纯 Python（量级见 §9.1）；要更快就把编解码下沉成 C ABI，本期不做。
- **不做类型自省**：没有 rosidl 的 `rosidl_runtime_py`/`get_message`，消息类只能由 `idl_msgs_gen` 生成。
- **不提供 `rclpy` 兼容垫片**（`import rclpy` 不会指向这里）：两个栈可以同时安装，互不干扰。
## 2. 分层与依赖

```text
用户代码 / astra_tools（`astra topic` / `astra node` 建在本模块上）
             |
     astra_rclpy          用户 API: Context / Node / Publisher / Subscription / Timer / Executor
       +-----+-----+
       |           |
  node.py      qos.py      message.py / codec.py / registry.py       rcl.py
  (实体与图)    (QoS 名称)   (消息类 <-> dict <-> 字节 <-> 注册表)     (ctypes 直连 C ABI)
       |           |                                                   |
       +-----------+---------------------------------------------------+
                                   |
                      astra_rcl  (C ABI: context/node/pub/sub/timer/wait/graph)
                                   |
                              astra_rmw  (通信抽象)
                            +------+------+
                            |             |
             astra_rmw_cyclonedds_cpp   astra_rmw_fastrtps_cpp
                            |             |
                       Cyclone DDS    Fast DDS
```

**依赖规则**：

| 模块 | 允许依赖 | 禁止依赖 |
|---|---|---|
| `astra_rclpy`（运行期） | `astra_rcl`（经 ctypes dlopen） | astra_typesupport / protobuf / 任何 DDS SDK，**不链接** |
| `astra_rclpy`（构建期） | `idl_msgs_gen`（生成消息类与注册表） | 无 |

- 与 `astra_rclcpp` 的关系：**并列**，互不依赖。两者都用 `astra_rcl`；差别是“编译期类型” vs “运行期字节”。
- 与 `astra_tools` 的关系：**工具建在本模块上**。工具此前自带一份 ctypes 绑定、注册表与解码器
  （`astra_tools/python/astra_tools/{rcl,registry,decoder}.py`），那些实现被搬进本模块并保持行为
  （注册表合并规则、解码错误文案、返回值映射）；随后工具的 topic 半边改为只依赖本模块，
  `astra_tools` 里不再有任何 C ABI 绑定（`docs/design/astra_tools.md` §4.4 的静态用例守着这一点）。
  node 半边读的心跳仍是 protobuf，等 S6a 把它迁成 IDL 类型后再按 topic 的方式读。
- **构建期可选**：`astra_rclpy/CMakeLists.txt` 在没有 `idl_msgs_gen` 时只装包、不生成消息类与测试；
  在没有 `astra_rcl`/后端的构建里，纯 Python 的三个用例（codec/registry/message）照样跑。

### 2.1 为什么 import 时不加载 .so

`rcl.py` 里的 `_LIB` 是一个**惰性代理**：第一次真正调用 C 函数（或 `library_path()`）时才 `dlopen`。
这样“装了消息包、只想离线解一段字节”的进程不需要中间件，也让“窄构建”（没有 `astra_rcl`）依然能测
codec/registry/message —— 那些用例是真的在跑，不是被跳过的。

## 3. Context、Node 与生命周期

```python
import astra_rclpy as astra
from chatter import Chatter

astra.init(domain_id=42, backend="fastrtps")        # 建立进程默认 context（rclpy.init）
node = astra.create_node("talker")                  # 默认 context 上建节点
pub = node.create_publisher(Chatter, "/chatter", 10)
astra.spin(node)                                    # 单线程 executor 跑到 shutdown
astra.shutdown()                                    # 幂等
```

| 对象 | 创建 | 释放 | 幂等性 |
|---|---|---|---|
| `Context` | `Context(domain_id, backend, backend_library_path)` 或 `astra.init()` | `shutdown()` / `with` | 二次 `shutdown()` 是 no-op |
| `Node` | `context.create_node(name, namespace="/")`、`astra.create_node` | `destroy_node()` / `with` | 二次调用是 no-op；它先释放名下实体 |
| `Publisher`/`Subscription`/`Timer` | `node.create_*` | `destroy()` / `destroy_*()` / `with` | 二次释放是 no-op |
| `Executor` | `Executor(context)` + `add_node(node)` | `shutdown()` | 二次 `shutdown()` 是 no-op |

**默认 context**：`astra.init()` 建立且只建立一个（二次 `init()` 返回同一个对象），`astra.ok()` 判断它是否可用，
`astra.shutdown()` 释放它并清空。库代码与测试可以直接 `Context(...)`（支持 `with`），不必碰全局状态。

**一个进程一个域**：`astra_rmw` 的后端是进程单例，第二个 `Context` 若要求**另一个域**会被 `astra_rcl` 拒绝
（`INVALID_STATE`，错误信息说“一个进程一个域”）；同一域可以并存多个 `Context`（共享 participant，引用计数持有）。

**释放顺序是契约**：`Context.shutdown()` 先释放它记录的节点（脚本最常见的收尾路径），
而 `astra_rcl_shutdown_context` 本身拒绝“还有活节点”的关闭——两层都在，谁先谁后都不会漏。
## 4. Node 侧 API：create_*、QoS、图查询

### 4.1 创建实体

```python
pub = node.create_publisher(Chatter, "/chatter", 10)              # 整数 = 默认 profile 的 depth
sub = node.create_subscription(Chatter, "/chatter", on_message, 10) # callback 收一条消息
sub = node.create_subscription(Chatter, "/chatter", None, 10)       # 无回调 = 轮询 take()
timer = node.create_timer(0.5, tick)                                # tick 不带参数
pub.publish(Chatter(content="hi"))
message = sub.take()                # 生成类的实例，或 None
raw = sub.take_serialized()         # astra_rclpy.rcl.Sample（信封 + 字节），工具用
```

- `create_publisher` 只接受**生成的**消息类（`astra_rclpy.Message` 子类）。类型名与 schema hash 来自类本身（§5）；
  类与自己的 schema 文档不一致时立刻 `ValueError`，不会等到“对端收不到”才发现。
- `publish(msg)` 做两道类型检查（`isinstance` + `astra_type_name()` 相等），然后 `codec.encode` 得到字节、
  走 `astra_rcl_publish_serialized`。**序列化在 Python 侧一次完成**，C 层只搬字节。
- 无回调的订阅不会被 executor 消费，它留给 `take()`：这是工具/脚本想要的“我主动取”，rclpy 里没有这种用法
  （rclpy 的订阅必须有回调）。

#### `create_generic_subscription()`：没有消息类也要能读

```python
sub = node.create_generic_subscription(
    '/vehicle/state', 'aos::status::msg::DeviceInfo',
    '174ebb57727c8e1cad4d6140c9ec5dcc', 100)   # 第 4 个参数：QoSProfile 或整数 depth
sample = sub.take_serialized()                  # rcl.Sample：信封 + payload 字节，或 None
value = astra.codec.decode_payload(sample.payload, sample.type_name, registry.resolve)
```

名字与形状**沿用 ROS 2 的同名 API**（`rclpy.Node.create_generic_subscription` /
`rclcpp::Node::create_generic_subscription`），不自创：调用方知道 topic 的类型，但手上没有那个类的生成代码，
于是把**类型身份**（type name + schema hash，也就是图查询报出来的那一对）当两个字符串传进来。

| 契约 | 值 |
|---|---|
| 签名 | `create_generic_subscription(topic, type_name, schema_hash, qos=None, capacity=None)` |
| 返回 | `GenericSubscription`（`Subscription` 的子类，`message_type` 恒为 `None`） |
| 取值 | `take_serialized()` → `astra_rclpy.rcl.Sample`（信封 + 字节）或 `None` |
| 解码 | 不在本模块里做：`codec.decode_payload(payload, type_name, resolve)` 配已安装的类型注册表 |
| 回调 | 没有：执行器派发的是解好的消息，这里没有类可以解，`take()` 抛 `UnsupportedApi` |
| 类型守卫 | 与普通订阅相同：样本的 (type name, schema hash) 与订阅不符时由 rcl 丢弃，`take_serialized()` 返回 `None` |
| 入参校验 | type name 为空、或 schema hash 不是 32 位小写十六进制 → `ValueError`（`_generic_identity()`），不会建出一个永远匹配不上的读者 |

`create_subscription()` 那条路（生成类 + `take()` 解成实例）不变；两条路共用同一个 `rcl.Subscription`，
差别只在“有没有类可以解”。用例在 `test_node.py::GenericSubscriptionTest`（无类收字节、身份不符被丢弃、
入参被拒），`astra topic echo/hz` 就是这条路径的用户（`docs/design/astra_tools.md` §3.6）；
`astra node` 读 `/astra/discovery_info` 也走这条路径，心跳是 IDL 类型并同样由 `codec` 解（同文 §3.2）。

### 4.2 QoS

```python
from astra_rclpy.qos import (QoSProfile, QoSHistoryPolicy, QoSReliabilityPolicy,
                             QoSDurabilityPolicy)
profile = QoSProfile(depth=5, reliability=QoSReliabilityPolicy.BEST_EFFORT)
node.create_publisher(Chatter, "/sensors", profile)
```

- 枚举**名字与取值都对齐 rclpy**（`SYSTEM_DEFAULT=0`、`KEEP_LAST=1`、`KEEP_ALL=2`、`RELIABLE=1`、`BEST_EFFORT=2`、
  `TRANSIENT_LOCAL=1`、`VOLATILE=2`、`AUTOMATIC=1`、`MANUAL_BY_TOPIC=2`），并保留 `RMW_QOS_POLICY_*` 别名。
- `astra_rcl_qos_t` 的编号与 rclpy **不同**（C 侧的 reliability/durability 都从 0 起），映射集中在 `qos.py` 的四张表里；
  `SYSTEM_DEFAULT` 也在那里解析（C ABI 没有“让中间件决定”这个值）。
- `depth` 与 `KEEP_LAST` 的一致性先在 Python 侧查（depth < 1 直接 `ValueError`），C ABI 会再查一次。
- `lifespan`/`deadline`/`liveliness_lease_duration` 接受 `datetime.timedelta`（rclpy 形状）或整数纳秒（扩展）。

### 4.3 图查询（在 Node 上，不在 Context 上）

| Node 方法 | 返回 | 实现 |
|---|---|---|
| `get_topic_names_and_types()` | `[(topic, [type_name, ...]), ...]`，按名排序 | `astra_rcl_get_topic_names_and_types` |
| `count_publishers(topic)` / `count_subscribers(topic)` | `int` | `astra_rcl_count_endpoints` |
| `get_publishers_info_by_topic(topic)` / `get_subscriptions_info_by_topic(topic)` | `[TopicEndpointInfo]` | `astra_rcl_get_endpoint_info` 按方向过滤 |
| `Context.get_participants()` | `[vendor 标识]` | `astra_rcl_get_participants` |
| `get_node_names_and_namespaces()` | —— | **不支持**，抛 `UnsupportedApi` |
| `get_topic_names_and_types_by_node(...)` | —— | **不支持**，抛 `UnsupportedApi` |

`Context` 保留同一批查询的**底层形态**：`get_topic_names_and_types()` 返回 `astra_rclpy.rcl.Topic` 记录，
`count_endpoints()` 返回 `(publishers, subscribers)`，`get_endpoint_info()` 返回 `rcl.Endpoint`。
两者答案来自同一个 `astra_rcl_*` 调用，CTest 里有一致性断言（`test_node.py::GraphQueryTest`）；Node 侧只是薄包装，
不缓存、不加工。

**为什么两个查询报不支持**：`astra_rcl` 的图 ABI 只描述 topic 与 endpoint（GUID、方向、类型身份），
没有“这条 topic 属于哪个 node”“域里有哪几个 node”的视图；返回值只能靠猜，那就明确报错（§9.2）。
## 5. 消息类与类型注册表

### 5.1 生成（由 IDL，不许手写）

```bash
idl_msgs_gen -o <cpp-out> -I <idl-dir> --python-out <py-out> --python-module <module> <file.idl>
```

- 与 C++ 头、schema 表、类型注册表（`types/*.json`）**同一次生成、同一份 TypeModel**：Python 类不是第二套类型模型，
  它是同一模型的又一次投影（`render_python_module` 与 `render_type_registry` 在 `astra_idl` 里共用 `render_type_document`）。
- 一个模块（`<module>.py`）承载本次生成**声明的**全部类型；一个类型一个类，类名是类型全名的最后一段。
  只被 `#include` 带进来、不是本次输入的 .idl 里的类型不在这里定义类，而是从它所属的包 import
  （§5.5）。两个类型（不论来自哪个包）映射到同一个类名 ⇒ 生成失败并指出两个全名。
- 生成顺序：枚举在前，结构体按“默认值会构造谁”的依赖排序（`Device primary;` 要求 `Device` 先定义；
  `sequence<Device>` 默认是 `[]`，不构成依赖）。按值自递归（`struct A { A a; }`）⇒ 生成失败并说明原因。
- 枚举是**常量命名空间**（`Color.RED == 0`），与 rosidl 的 Python 生成物同形，不是 `IntEnum`。

### 5.2 生成的类长什么样

```python
class Sample(_Message):
    __slots__ = ('text', 'count', ..., 'note')      # 字段与 IDL 同名，且只允许这些字段
    __astra_type_name__ = 'astra::rclpy::test::Sample'
    __astra_schema_hash__ = '9be572dd995bf6d30aa5a6e27e5aa5eb'
    __astra_schema__ = __astra_types__['astra::rclpy::test::Sample']

    def __init__(self, *, text='', count=0, ..., values=None, primary=None, note=None):
        if values is None:
            values = []
        if primary is None:
            primary = Device()
        self.text = text
        ...

    def get_fields_and_field_types(self):
        return {'text': 'string', 'count': 'int32', 'values': 'sequence<float>',
                'grid': 'float[2]', 'primary': 'astra/rclpy/test/Device', ...}
```

| 成员 | 含义 |
|---|---|
| `__slots__` | 字段名集合；写错字段名会 `AttributeError`，不会静默造字段 |
| `__astra_type_name__` | IDL 全限定名，也是 DDS type_name（docs/08 §4） |
| `__astra_schema_hash__` | 32 位小写十六进制，见 §5.3 |
| `__astra_schema__` | 该类型的注册表文档（`types/*/<type>.json` 的同一份 JSON，import 时 `json.loads` 一次） |
| `__init__` | 关键字参数、每字段一个默认值；引用/容器/`@optional` 默认 `None` 并在函数体里物化（避免可变默认值被共享） |
| `get_fields_and_field_types()` | 字面量 dict；`Message` 基类也能从 schema 推出同样的表，两者一致性由 `test_message.py` 守住 |
| `to_dict()` / `from_dict()` | 与 codec 交换的普通 dict；嵌套类型按名字还原成类实例 |
| `encode()` / `decode(payload)` | 字节与实例互转 |
| `__eq__` / `__repr__` | 结构相等（同类型才比较）与可读打印 |

### 5.3 schema hash：IDL 类型的线上身份

`astra_rcl_message_type_support_t` 要求 32 位小写十六进制 schema hash（docs/02 §5），而 IDL 路径此前没有这个值
（C++ 侧只有 protobuf 路径算 hash）。本模块把规则定在生成器里，**一处计算、可被任何人复现**：

```text
__astra_schema_hash__ = hex_lower(SHA-256(<该类型的注册表 JSON，idl_file 字段留空>))[0:32]
```

- 用注册表文档本身做输入：两个进程只要对 schema 的看法一致，字节就一致；`idl_file` 留空让“类型写在哪个文件”
  不能分叉线上身份。
- 生成器复用 `astra_idl` 已有的 SHA-256（`detail/sha256.hpp`），Python 侧不再实现一遍哈希算法。
- 该规则对 C++ 侧同样可用（未来 IDL 路径的 `typesupport::TypeSupport` 可以采纳同一算法），本期只落地 Python 侧。
- “类型与注册表不一致”的三种表现都在 Node 侧被拦住（`_type_identity()`）：没有类型名、hash 不是 32 位十六进制、
  schema 文档自称的名字与类不同。

### 5.4 注册表（`registry.py`）

保持原有行为（从 `astra_tools` 搬入，未改语义）：扫 `<root>/*/index.json` 合并，重名**保留第一个并告警**，
`schema_version` 只认 1，缺类型抛可操作的 `TypeNotInstalled`（提示装消息包或用 `--raw` 看字节）。
根目录下的 `index.json`（旧布局）仍然读，作为兼容路径。

消息类自带 schema，所以**编码/解码不需要注册表**；注册表是给“只拿到 topic 与字节”的进程用的（工具、诊断）。
两者描述同一份模型，`test_cross_language.py` 与 `test_registry.py` 各自从一侧进入并校验。
### 5.5 消息包的 Python 接口

`--python-module __init__` 让同一次生成直接写成 Python 包的 `msg/__init__.py`，于是每个消息包在
`share/astra/python` 下有与 ROS 2 同形的两份文件：

```text
<prefix>/share/astra/python/std_msgs/__init__.py        # 空，有它才能 import
<prefix>/share/astra/python/std_msgs/msg/__init__.py    # 30 个类，idl_msgs_gen 生成
```

用法与 ROS 2 逐字相同，上游示例不用改一行：

```python
from std_msgs.msg import Header
from nav_msgs.msg import Odometry
```

**命名规则**：IDL 全限定名 `pkg::msg::Type` → 模块 `pkg.msg`、类 `Type`（与 C++/IDL **同名，不做
snake_case**）；`pkg::sub::msg::Type` 同理映射到 `pkg.sub.msg`。类名与 C++ 侧一致是刻意的：一个类型在
两门语言里只有一个拼写。

**跨包引用**：本模块**只给自己声明的类型定义类**，成员引用了别的包声明的类型时生成器写一行 import：

| 情况 | 生成物 |
|---|---|
| `Header` 的成员是 `builtin_interfaces::msg::Time` | `from builtin_interfaces.msg import Time` |
| 一个包里有多个成员类型来自同一个包 | `from geometry_msgs.msg import Point, Pose`（一行，去重，按类名排序） |
| 没有跨包引用（如 `chatter.idl`） | 不写任何 import 行，生成物与此前逐字相同 |

- 只 import **真正用到的类**（成员类型），不写星号 import；模块按 `pkg.msg` 排序，类名按字母排序，
  同一份输入永远生成同一份文本。
- `type(odom.pose.pose.position).__module__ == "geometry_msgs.msg"`：嵌套成员拿到的是那个包里的类，
  不是本模块里的副本，所以 `isinstance`、`__eq__`、以及跨包的类型身份都成立。
- 同一个类名来自两个不同的包（例如两个包都有 `Header`）⇒ **生成失败**，错误信息给出两个全名与各自的包：
  一个模块一个名字只能有一个含义，要改的是 IDL。
- 归属与 schema 是两件事：`__astra_classes__` 只放本模块声明 + 直接引用的类（**引用谁就用谁的类**），
  而 `__astra_types__` 承载**引用闭包**的 schema 文档。原因是 codec 解析嵌套 schema 时从“被编码的那个类
  所在的模块”查起（`message.schema_of`），第二层、第三层的成员也必须在同一个模块里查得到，
  所以模块仍然自带编码所需的全部 schema，不需要装注册表。

**给自己的包加消息**：`.idl` 放进 `<pkg>/msg/`，CMake 里给 `astra_generate_idl_types()` 多传两个参数即可。
C++ 头、schema 表、注册表与 Python 模块出自**同一次生成**（同一 `-I` 列表、同一 `IDL_DEPENDS` 闭包，
不为 Python 另开一套路径）：

```cmake
astra_generate_idl_types(TARGET my_msgs
    IDLS ${_my_idls}                                   # glob(my_msgs/msg/*.idl)
    INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    IDL_DEPENDS astra_common_interfaces__std_msgs   # -I / 链接 / 构建顺序，跨包 #include 也靠它解析
    INSTALL_HEADERS my_msgs/msg
    HEADER_COMPONENT astra_my_msgs
    PYTHON_PACKAGE my_msgs        # 生成并安装 share/astra/python/my_msgs/{__init__,msg/__init__}.py
    PYTHON_COMPONENT astra_my_msgs)   # 进自己的 .deb，不进 astra-idl
```

不传 `PYTHON_PACKAGE` 时行为与此前逐字等价：不生成、不安装任何 Python 文件，也不改目标的任何属性。

## 6. 编码规则（XCDR1）

与 `astra_typesupport` 的 `TypeSupport<T>` **同一套规则**（docs/08-type-model.md §5）：小端、每个成员相对样本起点按自然对齐、
字符串与 sequence 用 32 位长度前缀、数组不带长度、`@optional` 用 Cyclone 的 12 字节参数头。

| 构造 | 规则 |
|---|---|
| `bool`/整数/浮点 | `struct` 的 `<B`/`<h`/`<i`/`<q`/`<f`/`<d` 等定宽小端，天然对齐（1/2/4/8） |
| `string` | 对齐 4 → `u32(len+1)` → UTF-8 字节 → 结尾一个 `0x00` |
| 枚举 | 按底层整型编码（默认 `int32`），`underlying` 若声明则用声明的 |
| `sequence<T>` | 对齐 4 → `u32(count)` → 紧排元素；`bound >= 0` 时超界报错 |
| `T[N]` | 不带长度，元素个数**必须**等于 `bound`（多一个少一个都报错） |
| 结构体 | 成员按声明顺序内联编码，对齐原点仍是样本起点（不是结构体起点） |
| `@optional` | 对齐 4 → `u32(0x00087F01)` → `u32(member_id)` → `u32(len)` → 载荷；`None` 即 `len = 0`；载荷用自己的 writer，对齐从载荷起点算 |

**明确报错的不支持项**（都抛 `UnsupportedSchema`，绝不给“看起来合理的数字”）：

| 构造 | 原因 |
|---|---|
| `map<K,V>` | docs/08 §5 未覆盖（生成器也不产出） |
| `union` | 同上 |
| `@mutable` 类型 | 需要 EMHEADER 与长度前缀，PLAIN_CDR 布局不适用 |
| 非 XCDR1 的 schema 文档 | 文档里若声明 `encoding`/`cdr_version` 等且不是 XCDR1（例如将来写 XCDR2），直接拒绝 |

另外两类“错误输入”各有专门异常：`EncodeError`（缺成员、给 `None` 给非 `@optional`、数组长度不符、标量越界、
容器形状不对）与 `DecodeError`（截断、字符串没有 NUL、`@optional` 参数头不符、元素数超过剩余字节能容纳的量）。

## 7. 线程与 spin 模型

### 7.1 一个执行周期

```text
spin_once(timeout):
  取锁 -->
    1) 有 timer 已到期            -> 返回该 timer（锁外调用它）
    2) 否则等待：预算 = min(调用方 timeout, 最近 timer 截止, 100ms 切片)
         有订阅：astra_rcl_wait(waitset, 预算)
         无订阅：sleep(预算)        （timer 不是 wait set 实体）
    3) 被唤醒 -> take_serialized 一条 -> 锁外解码并调用订阅回调
  <-- 放锁
```

- **timer 不是 wait set 实体**：`astra_rcl_wait_set_init` 只收订阅与 guard condition，所以“下一个 timer 何时到期”变成
  wait 的 timeout。已到期的 timer 先执行，再考虑等待。
- **100 ms 切片**：这个 ABI 在订阅等待上没有挂 guard condition，`shutdown()` 只能在下一个周期被看到；
  切片保证“最多等 100 ms”，测试与带 `with` 的脚本不会挂死在“永远不来的样本”上。
- **回调在锁外**：收集（等待、take、timer 记账）在一把 `RLock` 里，回调在锁外跑；因此回调里可以再 `publish()`、
  可以再 `create_timer()`，不会自锁。

### 7.2 单线程 vs 多线程

| 执行器 | 语义 |
|---|---|
| `SingleThreadedExecutor` | 一个线程，回调严格串行（`astra.spin(node)` 用它） |
| `MultiThreadedExecutor(context, number_of_threads=4)` | N 个 worker；**收集**被锁串行化，**回调**可以重叠 |

多线程版的收益边界（GIL 下的实际情况）：

1. CPython 有 GIL，纯 Python 回调**不会**因为多线程而变快——字节码一次只有一个线程在跑。
2. 能重叠的是“会阻塞或释放 GIL”的回调：文件/网络 IO、`time.sleep`、调用 C 扩展。
3. 同一条订阅的两条消息不会并发：一条样本只会被一个线程 `take` 到（rcl 内部对订阅加锁）。
4. 两个线程**不会**同时进 `astra_rcl_wait`：wait set 是同一个，进出都在锁内。

### 7.3 与 C 层的关系

- `publish` 是同步调用：返回即字节已交给传输层。
- `take` 非阻塞；阻塞只发生在 `astra_rcl_wait`。
- **没有 C 调 Python**：`rcl.py` 给 type support 的 `serialize`/`deserialize` 回调是“永远返回 false”的桩
  （ABI 要求它们非空，但这两条路径都不经过它们：发布用 `publish_serialized`，接收用 `take_serialized`）。
  于是 Python 回调永远不会出现在 DDS 线程或 rcl 的栈帧里，GIL 与重入问题被结构性地消除。
## 8. 测试

| CTest | 文件 | 覆盖 |
|---|---|---|
| `astra_rcl.publish_serialized` | `astra_rcl/test/test_publish_serialized.cc` | C 层：字节逐字节到达、信封身份、类型守卫拒绝、空载荷、NULL/size 误用、未初始化句柄 |
| `astra_rclpy.python_codec` | `test/python/test_codec.py` | 往返、**固定字节数组**（手算布局）、map/union/@mutable/XCDR2 报错、编码与解码错误路径 |
| `astra_rclpy.python_registry` | `test/python/test_registry.py` | 多包合并、重名保留第一个并告警、版本不符、缺类型提示、环境变量优先级 |
| `astra_rclpy.python_message` | `test/python/test_message.py` | `__slots__`、反射表与 schema 一致、默认值类型、`__eq__`/`__repr__`、`to_dict`/`from_dict`、无 schema 的类被拒 |
| `astra_rclpy.python_cross_language` | `test/python/test_cross_language.py` + `test/codec_fixture.cc` | **双向**：C++ 序列化 → Python 解；Python 编码 → C++ 解；两边**字节完全相同** |
| `astra_rclpy.python_node` | `test/python/test_node.py` | 同进程收发的两条路径（take / 回调）、`create_generic_subscription` 的字节通路与类型守卫、timer 反复触发、图查询与 Context 一致、错误路径、生命周期幂等 |
| `astra_rclpy.python_examples` | `examples/python/two_process.sh` | talker.py 与 listener.py 两个 OS 进程，样本真的跨进程 |

跨语言用例的做法（`test/codec_fixture.cc`）：一个可执行文件两种模式 ——
`--mode emit` 用 `astra::typesupport::TypeSupport<Sample>::Serialize` 写 `payload.bin` 与 `cxx.json`；
`--mode decode --in <bytes>` 读 Python 写的字节、反序列化、再写 `cxx.json`。Python 侧比较字段值（浮点 1e-6 容差），
并额外断言“同一值两边写出的字节相同”——这比“都能往返”更强：布局差异即使两边都能自洽地读回来，也会在那里露出来。

`test_node.py` 与 `python_examples` 只在构建里有 `astra_rcl` 与一个后端时注册；`python_codec`/`python_registry`/
`python_message` 只要求 `idl_msgs_gen`。所有 Python 用例都用标准库 `unittest`（不引入第三方依赖），
CTest 用 `python3 -m unittest discover` 一文件一条用例跑。

## 9. 限制与差异

### 9.1 与 ROS 2 的实现差异（不要假装一样）

| ROS 2 (rclpy) | astra_rclpy | 后果 |
|---|---|---|
| `_rclpy` 是 **pybind11 C 扩展**（编译期绑定，随 rclpy 一起分发） | `ctypes` 直连 `libastra_rcl.so`（运行期 dlopen） | 无需编译器/工具链/ABI 匹配，安装即用；代价是每样本 **µs 级**的 ctypes 调用与结构体打包开销，**高频传感器流不适合**（几百 Hz 以上请用 C++） |
| 序列化走 **rosidl introspection 的 C 代码** | **纯 Python 编解码**（schema 驱动，`codec.py`） | 跨语言一致性由双向用例守住（§8），行为可读可调试；代价是编解码速度与“每个字段都过一次 Python”。要提速的路径是加一个 C 侧的 `encode/decode` ABI（**本期不做**） |

这两条是设计取舍而不是待办事项：ctypes 换“零构建依赖”，纯 Python 编解码换“消息类与注册表同源、可离线”。

### 9.2 C ABI 覆盖面带来的差异

| 能力 | astra_rclpy | 原因 |
|---|---|---|
| 进程内直投（intra-process） | 无 | 那条通路传 `shared_ptr<Message>`，Python 侧只有字节 |
| service / action / parameter | 无 | `astra_rcl` 目前没有这些 C ABI |
| callback group / reentrant | 无 | 执行器只有“串行”与“可重叠”两档（§7.2） |
| 日志（`get_logger()`） | 无 | C ABI 没有 logger 句柄 |
| 名字重映射（remap） | 无 | 名字规范化在 `astra_rcl`（补前导 `/`），没有 remap 规则 |
| `get_node_names_and_namespaces()`、`get_topic_names_and_types_by_node()` | 抛 `UnsupportedApi` | 图 ABI 不描述 node（§4.3） |
| `TopicEndpointInfo.node_name` / `node_namespace` | 恒为空字符串 | 同上；`endpoint_gid`、`topic_type`、`schema_hash` 是真值 |

### 9.3 更细的限制

- **同一进程一个域**（`astra_rmw` 后端的进程单例），第二个 `Context` 只能同域。
- **`ExitCode` 的取值**（`OK=0`/`ERROR=1`/`TIMEOUT=2`）由本模块定义：rclpy 的 `spin_once()` 没有返回值。
  `ERROR` 表示“执行器已停 / context 已关”，`TIMEOUT` 表示“等到超时也没有活干”。
- **`spin_until(predicate, timeout_sec)`** 是本模块的便利方法（rclpy 用 `spin_until_future_complete` + future）。
- **回调不是“消息一到就执行”**：它在你调用 `spin`/`spin_once` 的那个线程上执行（§7.1）。
- **一次 `shutdown()` 最多要等一个 100 ms 切片**才会被阻塞中的 `spin` 看到（§7.1）。
- **不支持“再 init 一次换域”**：默认 context 已在用某个域时，另一个 `init(domain_id=...)` 会被 C ABI 拒绝。
- **注册表内容与消息类内容必须来自同一次生成**：手改 JSON 或手写消息类不会被检测到（hash 只在类里），
  这一点靠构建流程而不是运行期校验保证。
- **枚举不认识的值不被拒绝**：解码得到的整数原样保留（`int`），因为线上出现的值可能来自更新的对端定义；
  这也意味着 Python 侧不能靠枚举做取值校验。
