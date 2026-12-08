# astra_rclcpp：C++ 用户 API 层（含进程内零拷贝）

> 设计文档：docs/design/astra_rclcpp.md（8 节：API 契约、内部结构、失败与边界、扩展点、
> 测试策略、验收命令）。本文只讲「怎么用」和「怎么跑」。

## 1. 定位

开发者写 Astra 业务代码时唯一直接接触的层：init/shutdown、Node、Publisher<T>、
Subscription<T>、QoS、Timer、Executor、CallbackGroup，以及**进程内零拷贝直投**。
实现全部在 `astra::rclcpp`，并在 `astra` 命名空间提供薄门面（`using`），
所以下面两段等价：

```cpp
auto node  = astra::Node::make_shared("vehicle_node");
auto other = astra::rclcpp::Node::make_shared("vehicle_node");
```

**不做**：不直接调 DDS/rmw（只经 astra_rcl）、不定义消息类型（astra_idl 生成）、
不做参数系统（astra_parameters）、不做组件容器（astra_components）。

## 2. 最小可编译节点

```cpp
#include <astra/rclcpp/rclcpp.hpp>
#include <memory>
#include "astra/msg/vehicle_state.hpp"

class VehicleNode : public astra::Node
{
public:
    VehicleNode() : Node("vehicle_node")
    {
        publisher_ = this->create_publisher<astra::msg::VehicleState>("/vehicle/state", astra::QoS(10));
    }

    void PublishOnce()
    {
        astra::msg::VehicleState message;
        message.speed = 30.0;
        publisher_->publish(message);
    }

private:
    astra::Publisher<astra::msg::VehicleState>::SharedPtr publisher_;
};

int main(int argc, char** argv)
{
    astra::init(argc, argv);
    auto node = std::make_shared<VehicleNode>();
    node->PublishOnce();
    astra::shutdown();
    return 0;
}
```

完整版（带订阅与事件循环）见 §4：那段与 `examples/readme_example.cc` **逐字一致**，由
CTest 用例 `examples.readme_snippet` 编译并运行，所以文档里的示例不会随实现漂移。
消息 `astra::msg::VehicleState` 来自 examples/idl/vehicle_state.idl（`module astra { module msg {` → C++
namespace `astra::msg`），生成头是 `astra/msg/vehicle_state.hpp`（命名空间路径 + rosidl 的
snake_case 文件名，`docs/08-type-model.md` §3.2）。

## 3. 头文件

| 头                           | 内容                                                                   |
|-----------------------------|----------------------------------------------------------------------|
| `<astra/rclcpp/rclcpp.hpp>` | 总入口：包含下面全部 + astra 门面                                                |
| `context.hpp`               | Context、ContextOptions、init/ok/shutdown、get_default_context          |
| `node.hpp`                  | Node、create_publisher/create_subscription/create_timer               |
| `publisher.hpp`             | Publisher<T>、PublisherOptions、IntraProcessPolicy                     |
| `subscription.hpp`          | Subscription<T>、SubscriptionOptions                                  |
| `timer.hpp`                 | Timer（周期、cancel/reset、时间源）                                           |
| `executor.hpp`              | Executor、SingleThreadedExecutor、MultiThreadedExecutor、spin/spin_once |
| `callback_group.hpp`        | CallbackGroup（MutuallyExclusive / Reentrant）                         |
| `qos.hpp`                   | QoS（六维）与进程内 QoS 相容判定                                                 |
| `type_support.hpp`          | type_support_of<T>()（ADL 钩子 + IDL ops 表；S6 起 IDL 是唯一来源）            |
| `logging.hpp`              | ASTRA_{TRACE,DEBUG,INFO,WARN,ERROR,FATAL}(logger, fmt, ...)       |
| `exceptions.hpp`            | RCLError（唯一异常类型，带 astra_rcl 返回码）                                     |
| `intra_process_manager.hpp` | 直投管理器（诊断与测试可见）                                                       |

## 4. 典型用法

```cpp
// astra_rclcpp/README.md §4 的示例，逐字编译（CTest: examples.readme_snippet）。
// 改这里必须同步改 README 的同一段，反之亦然。

#include <astra/rclcpp/rclcpp.hpp>

#include <chrono>
#include <functional>
#include <memory>

#include "astra/msg/vehicle_state.hpp"

class VehicleNode : public astra::Node
{
public:
    VehicleNode() : Node("vehicle_node")
    {
        publisher_ = this->create_publisher<astra::msg::VehicleState>("/vehicle/state", astra::QoS(10));
        subscription_ = this->create_subscription<astra::msg::VehicleState>(
            "/vehicle/state", astra::QoS(10), std::bind(&VehicleNode::OnState, this, std::placeholders::_1));
    }

    /// publish(const T&) 在需要直投时复制一次；要零拷贝就传 shared_ptr（见 README §5）。
    void PublishOnce(double speed)
    {
        // IDL 生成的类型是公开成员结构体（docs/08 §3）：赋值即设置字段。
        astra::msg::VehicleState message;
        message.speed = speed;
        publisher_->publish(message);
    }

private:
    void OnState(std::shared_ptr<const astra::msg::VehicleState> message)
    {
        // 进程内直投时这就是发布者的那个对象（只读、共享）；走通路时是反序列化出来的副本。
        ALOGI << "speed=" << message->speed;
    }

    astra::Publisher<astra::msg::VehicleState>::SharedPtr publisher_;
    astra::Subscription<astra::msg::VehicleState>::SharedPtr subscription_;
};

int main(int argc, char** argv)
{
    astra::init(argc, argv);
    auto node = std::make_shared<VehicleNode>();
    node->PublishOnce(30.0);
    // 真程序里用 astra::spin(node) 一直转；这里只跑一轮事件循环，便于阅读与自动测试。
    astra::spin_once(node, std::chrono::milliseconds(500));
    astra::shutdown();
    return 0;
}
```

关键语义：

- `publish(const T&)` 与 `publish(std::shared_ptr<const T>)`：后者在进程内把同一个
  指针交给订阅（可用指针相等证明零拷贝），前者在需要直投时复制一次、不需要时不复制。
- **投递规则**（详见设计文档 §3.3、§5.5）：
    - 直投：有匹配的进程内订阅就投一份（`publish(shared_ptr)` 交的是同一个对象）。
    - 写 DDS：`matched_subscriptions() > 0`（有 DDS 侧读者）**或** durability 为 transient-local。
      两者都不满足时 publish 不序列化、不写 DDS —— 这就是默认策略下的零拷贝路径。
    - `IntraProcessPolicy::kIntraProcessOnly`：显式变体，永远不写通路，该 topic **进程外永远收不到**。
    - `Publisher::matched_subscriptions()` 只统计 DDS 侧订阅者（进程内订阅没有中间件订阅），
      可以用它回答「这个 topic 现在有没有进程外的读者」。
- 回调异常被 executor 捕获并上报（`set_exception_handler`），不会穿出 spin。
- 跨 context 的节点会被 `Executor::add_node` 拒绝（不是静默混用 participant）。

## 5. 零拷贝怎么开（显式两层）

```cpp
astra::SubscriptionOptions sub_options;
sub_options.use_intra_process = true;      // 订阅侧：该订阅没有 DDS reader，只收同 context 的发布者
astra::PublisherOptions pub_options;
pub_options.intra_process = astra::IntraProcessPolicy::kIntraProcessOnly;  // 发布侧：完全不写 DDS

// 在节点方法内：this 就是 astra::Node
auto publisher = this->create_publisher<astra::msg::VehicleState>("/vehicle/state", astra::QoS(10), pub_options);
auto subscription = this->create_subscription<astra::msg::VehicleState>(
    "/vehicle/state", astra::QoS(10),
    [](std::shared_ptr<const astra::msg::VehicleState> message) { /* 与发布端同一个对象 */ },
    sub_options);
```

两条独立的开关：订阅侧决定「这个订阅只听本进程」，发布侧决定「这个 topic 要不要出进程」。

默认发布策略 `kDefault` 已经是自适应的：只要 `matched_subscriptions() == 0` 且
durability 是 volatile，它就**不序列化、不写 DDS**（上面那段发布端选项其实可以省略）。
显式写 `kIntraProcessOnly` 的意义是「断言这个 topic 永远不出进程」，与匹配情况无关。
默认分别是 `false` 与 `kDefault`（即：纯 DDS 收发，任何一端都不丢数据）。
只想省序列化、又不想改变任何可见性，就不动这两处；
既要本地零拷贝又要进程外可见：只开订阅侧（发布侧保持 kDefault）。

## 6. 构建与运行

```bash
cmake -S . -B build-rclcpp -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_typesupport;astra_idl;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;examples"
cmake --build build-rclcpp
cd build-rclcpp && ctest --output-on-failure
```

示例见 examples/README.md：`examples/src/publisher.cc` 与 `subscriber.cc` 就是 §7 对照表左列那两个教程程序
逐行搬过来的结果，由 CTest 用例 `examples.two_process` 跨进程守住。

## 7. ROS 2 对照表

同一件事的两种写法（左列 ROS 2，右列 Astra）。右列都可编译，`examples/src/publisher.cc`
与 `subscriber.cc` 就是左列那两个教程程序逐行搬过来的结果，由 CTest 用例
`examples.two_process` 跨进程守住。

| ROS 2                                      | Astra                                                          | 备注                                                         |
|--------------------------------------------|----------------------------------------------------------------|------------------------------------------------------------|
| `rclcpp::init(argc, argv)`                 | `astra::init(argc, argv)`                                      | 返回值是 bool，失败时 error state 里带原因                              |
| `rclcpp::shutdown()`                       | `astra::shutdown()`                                            | 幂等                                                          |
| `rclcpp::spin(node)`                       | `astra::spin(node)`                                            | 直到 shutdown/cancel；单线程 executor                                |
| `class X : public rclcpp::Node`            | `class X : public astra::Node`                                 | 构造函数 public，析构是 virtual                                     |
| `Node("name")`                             | `Node("name")`                                                 | 命名空间与 context 是可选后两个参数                                     |
| `this->get_logger()`                       | `this->get_logger()`                                           | 名字 = 节点名（见下）                                                |
| `RCLCPP_INFO(logger, fmt, ...)`            | `ALOGI << ...`（六档之一）                                       | 只有这一套接口；Kind 六档见下。日志一律写默认 logger，行里带进程名                    |
| `logger.set_level(...)`                    | `this->get_logger().set_level(...)`                            | logger 是程序化句柄（过滤/级别/API），不进日志行                                  |
| `create_publisher<T>("topic", 10)`         | `create_publisher<T>("topic", 10)`                             | 同名同参；depth 版本内部转成 `QoS(10)`                              |
| `create_subscription<T>("t", 10, cb)`      | `create_subscription<T>("t", 10, cb)`                          | 回调收 `std::shared_ptr<const T>` 或 `const T&`                  |
| `create_wall_timer(500ms, cb)`             | `create_wall_timer(std::chrono::milliseconds(500), cb)`        | 周期是 `std::chrono::nanoseconds`                              |
| `std_msgs::msg::String::ConstSharedPtr`    | `std::shared_ptr<const astra::demo::strings::String>`      | 消息类型由自己的 .idl 生成；`String` 撞 IDL 关键字因此叫 `_String`（生成的类型名是 `String`），且没有 `::ConstSharedPtr` 别名 |
| `message.data = "..."`                     | `message.data = "..."`                                         | IDL 类型是公开成员结构体（docs/08 §3）：没有 setter/getter                  |

三处不机械等价的地方：

1. **日志级别默认值**：astra_logging 的默认级别是 **Trace（0）**，六档日志开箱全部输出，示例因此不需要任何
   日志初始化代码。想安静下来用 `astra::logging::set_default_level(astra::logging::Kind::Info)`（全局）或
   `node->get_logger().set_level(...)`（单个 logger）。
2. **不提供 `RCLCPP_*` 同名宏**。这是刻意的：ROS 2 的 `rclcpp/logging.hpp` 已经定义了 `RCLCPP_INFO` 等宏，
   若 Astra 也定义同名宏，则一个同时 include 两者的翻译单元里后者会静默改写前者的调用点（宏没有重载、
   没有命名空间），报错位置还指在用户代码上。同名宏还会让「这段代码到底走 rclcpp 还是 astra」变成
   include 顺序的函数，这正是迁移期最危险的一类问题。所以 Astra 用 `ASTRA_*` 前缀，冲突是编译期
   的（`#define` 重复时才报错），而不会静默换实现。
3. **只有一套日志宏，且只有六个**。`ALOGT/ALOGD/ALOGI/ALOGW/ALOGE/ALOGF` 是 astra_logging 的
   **流式**宏，全部写默认 logger（`astra`）；具名 logger 是程序化接口
   （`get_logger(name)` / `LogStream`），不是宏。客户端层不再提供第二套 printf 宏
   （旧的 printf 风格 `ASTRA_\*` 一族已整体删除，见 docs/03-decisions.md D17 修订）；`<astra/rclcpp/rclcpp.hpp>`
   会把 `<astra/logging/alog.hpp>` 一并带进来，所以一个翻译单元只需要一个 include。

一个日志记录里有什么：kind、`__FILE__`/`__LINE__`、函数名、线程 id、进程 id、时间戳，以及流式拼出的消息。
默认行打印时间戳、Level、进程名与消息（`2026-12-07 12:34:56.789 [INFO] [astra_example_readme] speed=30`）；
进程名可用 `set_progress_name_enabled(false)` 关掉，文件:行号与函数名是
`set_file_context_enabled` / `set_function_name_enabled` 两个开关。

## 8. 线程模型（一句话版）

publish 在调用线程（直投只是入队，不跑用户回调）；回调在 executor 线程；
MutuallyExclusive 组内串行，Reentrant 组内可并发，同一实体内部 FIFO；
一个 executor 只服务一个 context。`get_logger()` 返回的引用进程内稳定，任意线程可用。
细节见设计文档 §3.5、§3.7 与 §4.4。
