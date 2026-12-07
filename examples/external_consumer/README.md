# 外部消费者示例（只用安装后的包）

这个工程**不属于超级构建**：它证明交付出去的安装包可以被"没有 Astra 源码"的人使用。

消息类型是 IDL（`idl/sensor.idl`）：生成走**安装版** `bin/astra_idl_gen` 与 `bin/idlc`，
不再有任何 `.proto`。

## 构建与运行

```bash
# 1) 构建并安装 Astra
cd /path/to/astra
cmake -S . -B build -G Ninja
cmake --build build -j
cmake --install build --prefix /tmp/astra-inst

# 2) 用安装包构建本示例（注意 CMAKE_PREFIX_PATH）
cmake -S examples/external_consumer -B /tmp/consumer \
      -G Ninja -DCMAKE_PREFIX_PATH=/tmp/astra-inst
cmake --build /tmp/consumer

# 3) 两个真实进程收发
/tmp/consumer/listener &          # 先起订阅端
sleep 2
/tmp/consumer/talker              # 再起发布端
```

期望输出：

```text
listener: ready
talker: matched subscribers = 1
talker: published 10 samples on /sensor/value
listener: received 10 samples, last value 109.0
```

## 这个示例验证了什么

| 验证点                       | 说明                                                                              |
|---------------------------|---------------------------------------------------------------------------------|
| `find_package(astra)`     | 消费者只写一行 `find_package`，不需要任何 Astra 专属样板（config 文件里已 `find_dependency(Threads)`） |
| `astra_generate_idl_types` | 用**安装版** `astra_idl_gen` + `idlc` 从任意 `.idl` 生成类型、schema 表与 DDS 描述符（不要求源码树里有 `astra_idl_gen` target） |
| 安装面自足                     | 安装版 `astraConfig.cmake` 目前只 export 了 `astra_generate_messages.cmake`，所以本工程显式 `include("${astra_DIR}/astra_generate_idl_types.cmake")`；两个文件在同一个安装目录里 |
| 需要 C 编译器                  | `idlc -l c` 生成的 `dds_topic_descriptor_t` 是 C 代码，所以 `project(... C CXX)` |
| 类型支持靠 ADL                 | `create_publisher<astra::demo::v1::SensorSample>` 不需要用户写任何 trait 或注册代码          |
| 真实两进程                     | 两个真实 DDS participant 上的收发；不是同进程 mock                                            |
| 零环境变量                     | 安装产物自带 RPATH，不需要设 `LD_LIBRARY_PATH`                                             |
