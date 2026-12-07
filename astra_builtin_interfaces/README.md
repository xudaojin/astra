# astra_builtin_interfaces

ROS 2 `builtin_interfaces/msg` 的 Astra 对应物：`Duration` 与 `Time` 两个 **IDL 消息**。
所有带时间戳的消息（首先是 `astra_std_msgs::msg::Header`）都依赖它。详细设计见
`docs/design/astra_builtin_interfaces.md`。

## 1. 里面有什么

| 类型 | 成员 | 语义 |
|---|---|---|
| `Duration` | `int32 sec`, `uint32 nanosec` | 两点之间的时长 |
| `Time` | `int32 sec`, `uint32 nanosec` | 一个时间点 |

`nanosec` 范围 `[0, 1e9)` 且**加**到 `sec` 上：`-1.7 s` 是 `{sec: -2, nanosec: 3e8}`。
符号只由 `sec` 承担。

与 ROS 2 的对应类型逐字段相同，**没有 rename**（`Duration`/`Time` 都不是 IDL 内建类型名）：
只把 module 从 `builtin_interfaces` 换成 `astra_builtin_interfaces`，并给两个 struct 加上
`@appendable`（本栈 IDL 的默认可扩展性，`docs/07-idl-first-roadmap.md` §5）。

## 2. 怎么用

```cpp
#include "astra_builtin_interfaces_msg_Time.hpp"

astra_builtin_interfaces::msg::Time stamp;
stamp.sec = 12;
stamp.nanosec = 500000000U;
```

```cmake
find_package(astra REQUIRED)
target_link_libraries(my_node PRIVATE astra::builtin_interfaces)
```

它**不是**时钟算术类型：算术用 `astra::clock::Duration`/`astra::clock::Time`
（`docs/design/astra_clock.md` §3.2），两者之间是用户代码里的一次显式单位换算。

## 3. 构建与测试

```bash
cmake -S . -B build-msgs -G Ninja -DCMAKE_INSTALL_PREFIX=$PWD/install
ninja -C build-msgs
ctest --test-dir build-msgs -R astra_builtin_interfaces --output-on-failure
```

`astra_builtin_interfaces.idl_package` 断言：两个类型的 TypeSupport 往返逐字段相等（含负秒 +
无符号纳秒）；idlc 描述符的 `m_typename` 等于 `astra_builtin_interfaces::msg::Time` /
`…::Duration`；注册表**恰好 2 个**类型。注册表
（`share/astra/types/astra_builtin_interfaces/`）随本包的 `.deb` 安装：CMakeLists 里写了
`REGISTRY_COMPONENT astra_builtin_interfaces`。

## 4. 文件

    astra_builtin_interfaces/
    ├── idl/builtin_interfaces.idl        # Duration + Time
    ├── include/astra/builtin_interfaces/package.hpp
    ├── src/package.cc
    └── test/test_builtin_interfaces.cc   # CTest astra_builtin_interfaces.idl_package

## 5. 与 ROS 2 的关系

形状（成员名/顺序/类型）照抄 ROS 2 机器生成的 IDL，字节布局因此一致；但 **DDS 类型名不同**
（`astra_builtin_interfaces::msg::Time` vs `builtin_interfaces::msg::Time`），而 DDS 按类型名
匹配，所以两边不直接互通——互通需要一个转换节点。仓库里没有任何 ROS 路径或 ROS 依赖：
形状来自 ROS 2 Jazzy 的公开 .idl，落地时人工对照。
