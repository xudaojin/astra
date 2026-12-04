# astra：protobuf + DDS 通讯中间件

`astra` 是 `ht-aos-platform` 的通讯中间件，C++ 命名空间 `aos::astra`。
它把业务消息的 protobuf 定义与底层 DDS 实现解耦：

- 业务使用 `Init/Shutdown`、可继承的 `Node`、`Publisher` / `Subscriber` / `Service` / `Timer` / `Rate`；
- 所有 topic 使用统一的 DDS 线类型 `aos::astra::dds::WireSample`，内部承载 protobuf `Envelope`；
- 后端可以是 **Cyclone DDS**、**Fast DDS** 或进程内 **loopback**；
- 业务代码不出现 `dds_*` / `eprosima::*` 类型。

> 当前实现覆盖阶段一～阶段三：最小可用中间件、多 DDS 后端、工程化能力
> （Timer/Executor、Service、节点发现、schema 管理、日志/诊断）。
> Shared Memory / DMA-BUF / 大数据零拷贝属于阶段四，尚未实现。
>
> 整体架构见 [`docs/architecture.md`](docs/architecture.md)；实现设计见 [`docs/design.md`](docs/design.md)；
> 用户接口 v0.3 设计见 [`docs/user-api-design.md`](docs/user-api-design.md)（已落地：Init/Shutdown、继承式 Node、shared_ptr 回调、AsyncCall、Rate）。

## 1. 分层

```
Application Layer        业务 protobuf + aos::astra API
        │
HT Middleware API        Node · Publisher · Subscriber · Service · Timer · Executor
        │
Message & Type Support   MessageTraits · Serialization · Schema Version
        │
DDS Abstraction Layer    Backend/Participant/Writer/Reader · QoS Mapping · Lifecycle
        │
DDS Backends             Cyclone DDS（量产）· Fast DDS（可选）· Loopback（测试）
```

- 公共头文件不暴露 DDS SDK 类型；开发包只依赖 protobuf。
- `astra` 不依赖 `core/comm`，可与 ZeroMQ 通讯栈在同一进程共存。
- 设计文档：[docs/design.md](docs/design.md)。

## 2. 快速使用

### 2.1 定义 protobuf 消息

```proto
// vehicle.proto
syntax = "proto3";
package aos.vehicle;

message Speed
{
    double mps = 1;
    uint64 stamp_ns = 2;
}
```

### 2.2 声明 astra 类型

```cpp
#include <aos/astra/astra.h>
#include "vehicle.pb.h"

ASTRA_DECLARE_MESSAGE(aos::vehicle::Speed, "aos.vehicle.Speed", 1);
```

`ASTRA_DECLARE_MESSAGE` 必须在全局作用域使用。类型名一旦发布不能修改；
schema 版本从 1 开始，字段发生不兼容变更时必须递增。

### 2.3 进程运行时与继承式 Node

astra 参考 ROS 2 的 `init → Node → spin → shutdown` 结构：

```cpp
#include <aos/astra/astra.h>

class SpeedNode : public aos::astra::Node
{
public:
    SpeedNode() : Node("speed_node")
    {
        // 第一次 Create* 会惰性启动 Node 的 DDS participant。
        publisher_ = CreatePublisher<aos::vehicle::Speed>(
            "vehicle/speed", aos::astra::Qos::SensorData());

        subscriber_ = CreateSubscriber<aos::vehicle::Speed>(
            "vehicle/speed",
            [](std::shared_ptr<const aos::vehicle::Speed> speed,
               const aos::astra::SampleInfo& info)
            {
                ALOGI << "receive speed=" << speed->mps()
                      << " source=" << info.source;
            },
            aos::astra::Qos::SensorData());
    }

private:
    std::shared_ptr<aos::astra::Publisher<aos::vehicle::Speed>> publisher_;
    std::shared_ptr<aos::astra::Subscriber<aos::vehicle::Speed>> subscriber_;
};

int main(int argc, char** argv)
{
    aos::astra::Init(argc, argv);

    auto node = std::make_shared<SpeedNode>();
    if (!node->running())
    {
        ALOGE << "start failed: " << node->last_error().ToString();
        aos::astra::Shutdown();
        return 1;
    }

    aos::astra::Spin(node);   // 当前线程驱动回调，直到 Shutdown/信号
    aos::astra::Shutdown();
}
```

- `Node` 允许继承，析构函数是虚函数；
- `CreatePublisher`/`CreateSubscriber`/`CreateTimer` 首次调用会自动 `Start()`；
- 也可以显式 `node.Start()`，适合需要检查启动错误的程序；
- `Node::Spin()` 默认在调用线程执行回调和定时器，在 `astra::Ok()` 变为 false 时返回；
- `NodeOptions::executor_threaded = true` 可恢复后台执行线程的兼容模式；
- `Init/Shutdown` 负责日志和 SIGINT/SIGTERM，业务不再重复处理信号；
- 订阅回调同时支持 `shared_ptr<const T>` 和旧的 `const T&` 形式。

### 2.4 Service

```cpp
auto server = node.CreateServiceServer<AddRequest, AddReply>(
    "math/add",
    [](const AddRequest& req, AddReply* res)
    {
        res->set_sum(req.a() + req.b());
        return aos::astra::Status::Ok();
    });

auto client = node.CreateServiceClient<AddRequest, AddReply>("math/add");
client->WaitForServer(std::chrono::seconds(2));

auto result = client->Call(request, std::chrono::seconds(1));
if (result.ok())
{
    // result.value.sum()
}
```

- 服务名 `math/add` 对应 topic `math/add/request` 和 `math/add/reply`。
- 同步 `Call` 不能从 Executor 回调里调用（返回 `kInvalidArgument`），请用 `CallAsync`；
- 需要等待结果时也可以用 future：
  ```cpp
  auto future = client->AsyncCall(request);
  auto result = future.get();  // 不要在 Executor 回调线程里阻塞
  ```
- handler 返回非 `Status::Ok()` 时，错误码/错误文本会传回客户端。

### 2.5 Timer

```cpp
auto timer = node.CreateTimer(
    std::chrono::milliseconds(100),
    [] { /* Executor 线程 */ },
    aos::astra::TimerOptions{});

timer->Cancel();
```

周期循环也可以直接用 `Rate`：

```cpp
aos::astra::Rate rate(10.0);  // 10Hz
while (aos::astra::Ok())
{
    DoWork();
    rate.Sleep();
}
```

### 2.6 节点发现 / 拓扑

每个 Node 默认在 `astra/topology` 上发送心跳，内容是自身端点与类型信息：

```cpp
for (const auto& peer : node.Topology())
{
    std::cout << peer.name << " backend=" << peer.backend
              << " self=" << peer.self << '\n';
    for (const auto& endpoint : peer.endpoints)
    {
        std::cout << "  " << endpoint.role << " " << endpoint.name << '\n';
    }
}
```

可通过 `NodeOptions::enable_topology = false` 关闭；`astra/topology` 为保留 topic，
业务不能用作普通数据 topic。拓扑发现是应用层目录，不替代 DDS participant discovery。

### 2.7 日志 / 诊断

astra 标准日志基于内置 **spdlog**，公共接口是 `aos/astra/log.h` 和 `ALOG*` 宏：

```cpp
#include <aos/astra/astra.h>

// Init() 负责日志、SIGINT/SIGTERM 和运行时状态；program_name 自动获取
aos::astra::RuntimeOptions options;
options.log_to_file = false;  // true = 同时写 /var/log/huituo/...
aos::astra::Init(options);

ALOGI << "started, rate=" << 10;
ALOGW << "queue high water mark";
ALOGE << "failed to open device: " << error;
ALOGF << "fatal state, code=" << 99;
```

- 日志格式：`[program_name][LEVEL] [YYYY-MM-DD HH:MM:SS.mmm] message`
- 文件日志默认关闭；`RuntimeOptions::log_to_file = true` 才写文件；
- 文件路径固定为
  `/var/log/huituo/ht-aos-platform/<program_name>-<YYYYmmdd-HHMMSS>.log`；
- 文件/目录无法创建时保留控制台输出并返回 `false`，`LogFilePath()` 为空；
- `program_name` 由日志初始化自动从 `/proc/self/exe` 获取，调用方不需要传入；
- `ALOGF` 是 FATAL 级别（spdlog critical），只记录日志，不主动 abort；
- `SetLogHandler()` 是高级覆盖：设置后日志绕过 spdlog，直接交给 handler；
- 未调用 `Init`/`LogInit` 时，首次日志会懒初始化一个只输出到 stdout 的 logger；`LogInit` 仍可用于不启动运行时的独立工具。

诊断：

```cpp
auto diagnostics = node.GetDiagnostics();
// diagnostics.backend / state / executor_* / topology / schemas
```

各句柄也有计数：`Publisher::PublishedCount()`、`Subscriber::ReceivedCount()` /
`DroppedCount()` / `TypeMismatchCount()` / `SchemaMismatchCount()`、
`ServiceServer::HandledCount()` 等。

## 3. 构建

### 3.1 原生构建（只构建 protocol + astra，便于开发）

```bash
cmake -S . -B build_astra -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_THIRD_PARTY=OFF -DBUILD_CORE=OFF -DBUILD_VNC_SERVER=OFF \
    -DBUILD_ROOT2FA_FINAL=OFF -DBUILD_NETPLAN=OFF -DBUILD_TOOLS=OFF \
    -DBUILD_OTA_MODULE=OFF -DBUILD_UDA=OFF -DBUILD_AGENT=OFF \
    -DBUILD_CONSOLE=OFF -DBUILD_CAMERA_INIT=OFF -DBUILD_TIMESYNC=OFF \
    -DBUILD_MODPROBE_LOADER=OFF \
    -DBUILD_PROTOCOL=ON -DBUILD_ASTRA=ON \
    -DBUILD_TESTING=ON -DASTRA_BUILD_TESTS=ON \
    -DASTRA_WITH_CYCLONE=ON
ninja -C build_astra
ctest --test-dir build_astra -L astra --output-on-failure
```

完整平台构建直接使用仓库 `build.sh`：

```bash
./build.sh                 # 使用 CMakeLists.txt 的默认组件开关（astra 默认 ON）
./build.sh BUILD_ASTRA=OFF # 不构建 astra
```

### 3.2 CMake 选项

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `BUILD_ASTRA` | `ON` | 构建 astra 组件 |
| `ASTRA_WITH_CYCLONE` | `AUTO` | `AUTO`/`ON`/`OFF`；量产要求 `ON` |
| `ASTRA_WITH_FASTDDS` | `OFF` | `AUTO`/`ON`/`OFF`；需要 Fast DDS 2.x + fastcdr，默认关闭 |
| `ASTRA_FASTDDS_ROOT` | 空 | Fast DDS 2.x SDK 独立安装前缀（可选） |
| `ASTRA_BUILD_TESTS` | `OFF` | 构建自测并注册 CTest |
| `ASTRA_BUILD_EXAMPLES` | `OFF` | 构建 talker/listener 示例 |

### 3.3 Fast DDS 开发环境（可选）

Fast DDS 是 astra 的**可选后端**，不是 ROS 2 依赖。astra 只链接 Fast DDS 的
`fastrtps` / `fastcdr`（以及可选的 `fastdds`）库，不使用 `rclcpp`、`rmw` 或 ROS 消息。

推荐先安装独立的 Fast DDS 2.x SDK 到独立前缀（例如 `/opt/fastdds`），然后：

```bash
cmake -S . -B build_astra -G Ninja \
    -DASTRA_FASTDDS_ROOT=/opt/fastdds \
    -DASTRA_WITH_FASTDDS=ON \
    -DASTRA_WITH_CYCLONE=ON \
    -DASTRA_BUILD_TESTS=ON -DBUILD_TESTING=ON \
    ... # 其余组件开关同上
ctest --test-dir build_astra -L astra --output-on-failure
```

> 如果本机 Fast DDS 只随某个第三方发行版安装，也可以把该前缀传给
> `ASTRA_FASTDDS_ROOT`。astra 只消费 `fastdds` / `fastrtps` / `fastcdr` 库，不依赖该
> 发行版的其它组件，也不会链接 `rclcpp` / `rmw`；正式环境请使用独立安装。

目标 rootfs 目前没有 Fast DDS，量产镜像只启用 Cyclone；阶段四/后续再评估 Fast DDS
部署。

### 3.4 交叉编译

目标 rootfs（`/opt/l4t/toolchain/rootfs`）已带 Cyclone DDS 11.0.1 与 protobuf 3.6.1。
astra 复用 `protocol/CMakeLists.txt` 提供的 qemu `protoc` 包装，配置时保持
`BUILD_PROTOCOL=ON`、`ASTRA_WITH_CYCLONE=ON` 即可。发布构建建议显式设置：

```bash
./build.sh --arch arm64 -DASTRA_WITH_CYCLONE=ON
```

`ASTRA_WITH_CYCLONE=AUTO` 在缺库时会静默跳过 Cyclone（只剩 loopback），
发布构建必须用 `ON` 让配置阶段直接失败。

### 3.5 安装与使用

组件：

- `ht-aos-platform-astra`：`lib/libht_aos_astra.so.1*`；
- `ht-aos-platform-astra-dev`：`include/aos/astra/**`、未版本化 `.so`、
  `lib/pkgconfig/ht-aos-platform-astra.pc`（不进入设备大包）。

使用 pkg-config：

```bash
export PKG_CONFIG_PATH=/opt/ht-aos-platform/lib/pkgconfig:$PKG_CONFIG_PATH
pkg-config --cflags --libs ht-aos-platform-astra
```

> 公共头文件会包含 protobuf 的 `MessageLite` 头，因此编译环境需要 `libprotobuf-dev`；
> 不需要安装 `cyclonedds-dev` 或 Fast DDS 开发包。

## 4. 后端选择

| 后端 | 用途 | 编译条件 |
| --- | --- | --- |
| `cyclone` | 量产 DDS，Cyclone DDS 0.11 / 发行包 11.0.1 | `ASTRA_WITH_CYCLONE` 找到 SDK |
| `fastdds` | 可选 DDS，Fast DDS 2.x | `ASTRA_WITH_FASTDDS` 找到 fastdds/fastrtps + fastcdr |
| `loopback` | 进程内测试/开发，不具备网络/发现/持久化语义 | 始终注册 |

选择顺序：

1. `NodeOptions::backend` 非空 → 精确匹配；
2. 环境变量 `ASTRA_DDS_BACKEND` → 精确匹配；
3. 否则 `cyclone` → `fastdds` → `loopback`。

显式指定的后端不存在时启动失败，不会静默回退。

## 5. QoS

```cpp
Qos::Default();     // reliable / volatile / keep_last 10
Qos::SensorData();  // best_effort / volatile / keep_last 5
Qos::Latched();     // reliable / transient_local / keep_last 1
```

- 映射到 DDS 的 reliability / durability / history / depth / deadline / lifespan；
- `QosCompatible(writer, reader)` 提供 RxO 语义检查（loopback 使用；DDS 自身匹配）；
- Fast DDS 后端在阶段一～三限制单样本 **8 MiB**，超过返回 `kInvalidArgument`；
  Cyclone 的实际上限由 `NodeOptions::max_message_bytes`（默认 64 MiB）和 DDS 传输决定。

## 6. Schema 版本

- 每条消息由 `MessageTraits<T>::kSchemaVersion` 标识；
- 默认 `SchemaPolicy::kExact`：版本必须一致，否则丢弃并计入 `SchemaMismatchCount()`；
- 可选 `NodeOptions::schema_policy = SchemaPolicy::kAcceptNewer`：接受远端版本 >= 本地版本；
- 类型名必须一致，否则计入 `TypeMismatchCount()`；
- 本地见过的类型会登记到 `SchemaRegistry`，可在 `Node::GetDiagnostics().schemas` 查看。

## 7. 测试

| 测试 | 内容 |
| --- | --- |
| `astra_selftest` | loopback：序列化、QoS、pub/sub、类型/schema 不匹配、Timer、Service、拓扑、诊断、生命周期 |
| `astra_cyclone_test` | Cyclone：双 Node 收发、Service、拓扑发现 |
| `astra_fastdds_test` | Fast DDS：同一套用例（设置 `ASTRA_TEST_BACKEND=fastdds`） |
| `astra_cross_dds_test` | Cyclone ↔ Fast DDS 双向收发、Service、拓扑互通 |

```bash
ctest --test-dir build_astra -L astra --output-on-failure
```

## 8. 目录

```
astra/
├── include/aos/astra/     公共 API、DDS 抽象层、detail 线格式
├── proto/astra/wire.proto Envelope / NodeInfo
├── idl/wire.idl           Cyclone WireSample IDL
├── src/                   实现、后端、拓扑、诊断
├── test/                  自测与跨 DDS 测试
├── examples/              talker / listener
└── docs/design.md         设计文档
```

## 9. 已知限制（阶段四及以后）

- 无 Shared Memory / DMA-BUF / 零拷贝；所有消息按字节拷贝。
- Fast DDS 后端单样本上限 8 MiB。
- 单 Node 单 Executor 线程；慢回调会阻塞该 Node 的其它回调。
- 无 DDS Security 封装；通过 `CYCLONEDDS_URI` 配置厂商安全能力。
- 无 Service 取消/流式 RPC/负载均衡；同一服务名部署唯一 server。
- loopback 不能跨进程，也不实现 transient-local 历史回放。
- 拓扑服务是应用层心跳，不替代 DDS 内置发现；节点名建议全局唯一。
