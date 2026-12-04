# Astra 示例

| 文件 | 说明 |
|---|---|
| `src/publisher.cc` | 继承 `astra::Node` 的发布节点：500 ms 墙钟定时器向 `chatter` 发 `astra.demo.strings.String` |
| `src/subscriber.cc` | 继承 `astra::Node` 的订阅节点：收到后打印 |
| `readme_example.cc` | 与 `astra_rclcpp/README.md` 里那段片段逐字一致的程序 |
| `proto/std_string.proto` | `astra.demo.strings.String` —— std_msgs/String 的对应物，保留 `set_data/data()` 形态 |
| `proto/vehicle_state.proto` | README 片段使用的消息 |
| `test/two_process.sh` | ctest 的两进程驱动 |

## 构建

```bash
cmake -S . -B build -G Ninja
cmake --build build -j
```

## 运行（两个终端，**不需要设置任何环境变量**）

```bash
# 终端 1
./build/examples/astra_example_subscriber --domain-id 7

# 终端 2
./build/examples/astra_example_publisher --domain-id 7
```

两个程序都支持 `--count N`：发/收满 N 条后自己退出（默认一直运行到 `Ctrl+C`）。
两进程自动化用例就是这么用的：

```bash
bash examples/test/two_process.sh \
    ./build/examples/astra_example_subscriber \
    ./build/examples/astra_example_publisher 7 3
```

## 预期输出（实测）

```text
--- subscriber ---
[INFO] [subscriber_node]: Subscriber node started
[INFO] [subscriber_node]: Received: 'Hello, ASTRA! message #0'
[INFO] [subscriber_node]: Received: 'Hello, ASTRA! message #1'
--- publisher ---
[INFO] [publisher_node]: Publisher node started
[INFO] [publisher_node]: Publishing: 'Hello, ASTRA! message #0'
[INFO] [publisher_node]: Publishing: 'Hello, ASTRA! message #1'
```

（真实日志行前面还带纳秒时间戳，这里省略。）

## 与测试的契约

`test/two_process.sh` 依赖三条判据，改文案要同步改脚本：

| 判据 | 用途 |
|---|---|
| `Subscriber node started` | 订阅端就绪（脚本等到它再起发布端） |
| `Received: '` | 确认真的收到了数据 |
| **退出码** | 两端都只在完成 `--count` 后才返回 0 —— 这是权威判据，日志 grep 只是二次确认 |
