# astra_rcl（客户端运行时 / 稳定 C ABI）

## 1. 定位

Astra 的**稳定 C ABI 运行时**：Context / Node / Publisher / Subscription / WaitSet /
GuardCondition / Timer / QoS / 类型支持绑定 / 后端选择。

对位 ROS 2 的分层意图：`astra_rcl` 之于 `astra_rclcpp`，等同于 `rcl` 之于 `rclcpp`。
C ABI 稳定，因此未来的 Python / Rust / C 绑定只绑这一层，不需要碰 C++ 模板。

详细设计（8 节，含逐函数前置/后置/错误码、内部结构、失败与边界、扩展点、验收命令）见
**`docs/design/astra_rcl.md`**。

## 2. 主要职责

| 功能                       | 具体内容                                                                             |
|--------------------------|----------------------------------------------------------------------------------|
| Context                  | 后端加载（显式路径 / `ASTRA_RMW_LIBRARY_DIR` / 按可执行文件与共享库位置推导 / 裸文件名）、域、进程内 `Participant` |
| Node                     | 命名、namespace、子实体归属与级联 teardown                                                   |
| Publisher / Subscription | 类型擦除的 writer/reader，`publish`/`take`，topic 规范化                                   |
| Type Support             | **C vtable 桥**：四个函数指针 + `type_name`/`schema_hash`，运行期零 Protobuf 依赖               |
| WaitSet / GuardCondition | 阻塞等待、边沿触发、上限固定的实体集合                                                              |
| Timer                    | 周期 deadline + 可注入时钟（默认 `astra::clock::SteadyClock`）                              |
| QoS                      | 与 `astra::rmw::Qos` 同维度的六个维度                                                     |
| Error Handling           | 统一返回码 + `astra_rcutils` error state（`"astra_rcl: ..."`）                          |
| LogSink 桥                | 把后端诊断转发进 `astra_logging`（`docs/03` D2 的落地）                                       |
| RMW Binding              | 只通过 `astra_rmw` 抽象接口工作，不直接调 DDS                                                  |

## 3. 目录结构

```text
astra_rcl/
├── CMakeLists.txt                  SHARED 库 + 版本脚本（只导出 astra_rcl_*）+ 测试目标
├── include/astra/rcl/
│   ├── types.hpp                   返回码、分配器、序列化消息、QoS
│   ├── type_support.hpp            C vtable 桥（关键设计）
│   ├── errors.hpp                  ret_to_string / get_error_string
│   ├── context.hpp                 init_options / context / shutdown
│   ├── node.hpp
│   ├── publisher.hpp
│   ├── subscription.hpp
│   ├── guard_condition.hpp
│   ├── wait_set.hpp
│   └── timer.hpp
├── src/                            state.hpp（内部状态机）+ 每个对象一个 .cc
└── test/                           gtest 用例、纯 C 消费者、第二个后端插件、符号检查
```

## 4. 不做什么

- 不做 Executor / 回调组 / spin（`astra_rclcpp`）。
- 不做模板与消息类型（只有不透明 `void*` + C vtable）。
- 不做节点图工具链（`astra_tools`）。
- 不做参数系统（`astra_parameters`）；Service/Client 契约未冻结，暂不提供。
- 不依赖 `astra_typesupport`、Protobuf 或任何 DDS SDK。

## 5. 快速验证

```bash
cd /home/waytous/workspace/astra
# 模块默认构建为共享库（进程级注册表必须唯一，见 docs/design/astra_rcl.md §2.1）
cmake -S . -B build-rcl2 -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl"
cmake --build build-rcl2
ctest --test-dir build-rcl2 --output-on-failure -R '^astra_rcl\.'
```

关键 API（完整契约见设计文档 §3）：`astra_rcl_init_context` / `astra_rcl_node_init` /
`astra_rcl_publisher_init` / `astra_rcl_publish` / `astra_rcl_publish_serialized` /
`astra_rcl_publisher_get_matched_subscriptions` /
`astra_rcl_subscription_init` /
`astra_rcl_take` / `astra_rcl_wait_set_init(ws, ctx, max_subs, max_guards)` /
`astra_rcl_wait_set_add_subscription` / `astra_rcl_wait_set_add_guard_condition` /
`astra_rcl_wait` / `astra_rcl_guard_condition_*` / `astra_rcl_timer_*`。