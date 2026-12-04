# 外部消费者示例（只用安装后的包）

这个工程**不属于超级构建**：它证明交付出去的安装包可以被"没有 Astra 源码"的人使用。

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
| `astra_generate_messages` | 用**安装版** `astra_gen` 从任意 `.proto` 生成消息类 + 类型元信息（不再要求源码树里有 `astra_gen` target）   |
| 类型支持靠 ADL                 | `create_publisher<astra::demo::v1::SensorSample>` 不需要用户写任何 trait 或注册代码          |
| 真实两进程                     | Cyclone DDS 上的真实收发；不是同进程 mock                                                   |
| 零环境变量                     | 安装产物自带 RPATH，不需要设 `LD_LIBRARY_PATH`                                             |
