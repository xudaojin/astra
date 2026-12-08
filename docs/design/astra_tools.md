# astra_tools 模块详细设计（调试命令行工具）

> 交付物：`astra` 一个命令 + 分组子命令（`astra topic <sub>`、`astra node <sub>`），实现语言是 **Python**（与 `ros2` CLI 同构）。
> 0.1 起只有 `astra` 一个入口，旧的 `astra-topic` / `astra-node` 两个二进制已移除（预发布版本，不保留兼容层）。
> 本文只描述"用户看得见的契约"和"数据从哪来"，内部实现细节尽量少写；命令的输出就是契约本身。

## 1. 目标与非目标

### 1.1 目标

1. **让"域里有什么"可观测**：topic、业务类型、schema、端点计数、端点 GUID、节点名、pid、host、端点明细，
   全部通过 astra 自己的公开 API 拿到，不碰任何 DDS 厂商 API。
2. **复用调用者进程的唯一 participant**：工具自己**不**再建 participant。
   理由见 §3.3——图查询会把 participant 自己算进去，自建 participant 会让
   `GetParticipants()`/`CountEndpoints()` 永久被污染。
3. **echo 默认输出解码后的 YAML（对标 `ros2 topic echo`）**：类型来自**安装的类型注册表**
   （`docs/09-type-registry.md`），解码器是 schema 驱动的 XCDR1（`docs/08-type-model.md` §5）。
   原始字节只在 `--raw` 下打印（ROS 2 也有 `--raw`），**找不到类型绝不静默回落成字节**。
4. **机器可读**：`--json` 输出单一 JSON 对象（两个流式命令例外：`echo` 每帧一行、`hz` 每 block 每 topic 一行，
   都是 NDJSON），stdout 只放记录（§4.3）。
5. **不挂死**：任何"域里没有"的情况都在 `--timeout-ms` 内给出空结果或明确错误，退出码区分用法错误与运行时失败（§5）。
6. **只有一份实现**：原本用 C++ 写的两个 CLI 已删除，行为在 Python 里重写了一次；S6-2 又把失去二进制
   对应的 C++ 库（`include/astra/tools/{cli,graph,output}.hpp`、`src/{cli,graph,output}.cc`）一起删掉，
   所以本模块现在没有 C++ 代码，只剩 Python 包、`bin/astra` shim 与测试夹具（`test/fixture.cc`、
   `test/codec_fixture.cc`）——两份实现正是本模块要避免的漂移。

### 1.2 为什么是 Python

- `ros2` CLI 本身就是 Python + rclpy：命令行工具的迭代速度、输出格式（YAML、表格）在脚本层比在 C++ 层廉价。
- 我们**已有 Python 客户端**（`astra_rclpy`，`docs/design/astra_rclpy.md`）：Context、Node、图查询、
  类型注册表与编解码器都在那个包里，工具**不再自己绑定 C 层**（§4.4）。不引入 pybind11，不给构建加依赖。
- 解码不需要链接用户的消息类型：类型注册表 + schema 驱动的解码器即可（§4.4），这是"安装消息包"在 Astra 里的等价物。

### 1.3 非目标

| 不做 | 原因 |
| --- | --- |
| 服务 / 组件 / 参数 / 诊断（`astra service` / `astra param` / `astra component` / `astra doctor`） | 本轮只交付 `topic`、`node` 两个分组；这四个分组名由 `astra --help` 标为“规划中”，调用退码 2（§2.0） |
| 后台发现服务 / 缓存守护进程 | 会增加"图上多一个 participant"和"缓存过期"两类问题；每次调用现查，语义简单 |
| 直接调用 Cyclone / Fast DDS C API | 后端差异由 astra_rmw 吸收 |
| 自己绑定 `astra_rcl` 的 C ABI | 那是 `astra_rclpy` 的职责；工具只决定“问什么、怎么打印”（§4.4），一处绑定胜过两处漂移 |
| 自己建 `astra_rmw::Participant` | 会污染图查询（§3.3） |
| 远程节点管理 / 跨主机信号 | `kill` 只对**本机** pid 发 SIGTERM（§7） |
| 编码 / 发布业务消息（`ros2 topic pub`） | 解码器只解不编：工具不该能造数据（§4.4） |

## 2. 命令契约

### 2.0 入口：一个 `astra`，分组子命令

| 分组 | 语义 | 状态 |
| --- | --- | --- |
| `astra topic <sub>` | 线上有什么（§2.1） | 已交付 |
| `astra node <sub>` | 域里有哪些节点（§2.2） | 已交付 |
| `astra daemon <sub>` | 常驻图查询服务：start/stop/status（§3.8） | 已交付 |
| `astra param` | 参数查询与设置 | 规划中（调用退码 2） |
| `astra doctor` | 系统诊断 | 规划中（调用退码 2） |
| `astra component` | 组件查询与管理 | 规划中（调用退码 2） |
| `astra service` | 服务查询与调用 | 规划中（调用退码 2） |

`astra --help` 只打印两段：`Commands:`（分组名 + 一行说明，规划中的标 `(planned)`）与
`Options:`（这一层接受的开关）。文本由 argparse 从解析器本身生成（`add_subparsers(title="Commands")`
+`add_argument_group("Options")`），所以"打印出来的、解析的、补全的"是同一张表；`astra topic --help` /
`astra node --help` 同形：各自分组的子命令 + 该组可用的公共选项（§2.3）。分组必须写在最前面：
`astra topic list --json` 可以，`astra --json topic list` 是用法错误（§2.4）。

规划中的四个分组**不实现**，只占名字：调用时打印 `astra: 'param' is planned ...` 并退码 2，
这样“还没做”和“拼错了”不会混成同一个错误。分组的分派在 `python/astra_tools/astra_cli.py`，
三个已交付分组各自保留一个 argparse 解析器（`topic_cli.py` / `node_cli.py` / `daemon_cli.py`）。

### 2.1 `astra topic`

| 子命令 | 语义 | 选项 |
| --- | --- | --- |
| `list` | 域内所有 topic：名字、业务类型（有则显示）、发布/订阅计数 | `--verbose` 追加 SCHEMA 列 |
| `info <topic>` | 一个 topic 的类型、schema、端点计数与端点明细（GUID + 业务类型） | — |
| `type <topic>...` | 每个 topic 的业务类型名，一行一个（`--json` 逐个 topic 一条记录） | — |
| `echo <topic>` | **解码后的消息，默认 YAML**；`--raw` 打信封 + 字节 | `--count N`、`--raw`、`--field PATH`、`--yaml`/`--json`、`--no-arrived` |
| `hz <topic>...` | **持续**订阅并统计到达速率，**两种输出形态**（与 `rostopic hz` 对齐）：单 topic 打一次 `subscribed to [...]` + 每个 block 两行（`average rate`、`min/max/std dev/window`），多 topic 打表格（`topic/rate/min_delta/max_delta/std_dev/window`，**每个 block 重复表头**）；表里的 min/max/std_dev 是**到达间隔的秒数**，不是速率。每 `--interval-ms` 打一个 block，`Ctrl-C` **先打最后一个 block** 再安静退出（码 0）；没有数据时单 topic 一行 `no new message`、多 topic 该行行尾附 `no new message`，**不退出** | `--window N`（默认 10000：最近 N 个到达间隔）、`--interval-ms N`（默认 1000：打印节拍）、`--count N`（打满 N 个 block 退出，默认不限）、`--json`（NDJSON，一行一个对象，含 `std_dev_s`）、`--gap-reset-ms N`（断流阈值，默认自适应 `3 × max(1 s, 窗口平均间隔)`；≤0 关闭断流复位，§2.1.1）、`--timeout-ms N`（可选失败边界，默认不等超时） |

`<topic>` 允许省略前导 `/`（`vehicle/state` 等价于 `/vehicle/state`），与 astra_rcl 的规范化规则一致。

```shell
astra topic list --verbose --domain-id 60
astra topic info /vehicle/state --json
astra topic type /vehicle/state /vehicle/odom             # 一行一个类型名
astra topic echo /vehicle/state --count 5                 # 解码后的 YAML
astra topic echo /vehicle/state --count 1 --field device.model
astra topic echo /vehicle/state --count 1 --raw           # 信封 + 前 32 字节 hex
astra topic hz /vehicle/state /vehicle/odom --window 2000      # 最近 2000 个间隔，Ctrl-C 结束
astra topic hz /vehicle/state --count 3 --interval-ms 500      # 每 500 ms 一行，打 3 行后退出
astra topic hz /vehicle/state --json | jq -c '{rate_hz,samples,window}'  # NDJSON 流式消费
astra topic hz /vehicle/state --gap-reset-ms 0                 # 对照实验：关闭断流复位
```

**echo 的两种视图**：

| 视图 | 触发 | 内容 |
| --- | --- | --- |
| 解码（默认） | — | 每帧一份 YAML 文档，帧之间一行 `---`；`--json` 时每帧一个 JSON 对象 |
| 信封 | `--raw` | `[n] <topic>` + `type_name`/`schema`/`seq`/`stamp`/`arrived`/`bytes`/`hex` |

解码视图的 JSON 形状：

```json
{"topic":"/x","type_name":"aos::status::msg::DeviceInfo","schema":"<32hex>","seq":94,
 "stamp":"1796409097.233167165","arrived":"1796409097.234245488","message":{ ... }}
```

`arrived` 是工具收到样本的本地时刻，`--no-arrived` 去掉它。`--field PATH` 只打印一个值：
路径用点号分层，数字下标索引 sequence（`device.model`、`disks.0.device`）。
`--field` 与 `--json` 同时给出时打印该值的 JSON，否则打印它的 YAML。

**注册表里没有该类型**：`echo` **报错退出（码 1）**并提示"类型未安装 / 用 --raw 看字节"：

```text
astra topic: the type registry has no schema for 'astra::fixture::Chatter': the message package
that ships it is not installed (or is older than the data on the topic); pass --raw to see the
payload bytes instead (installed types: astra::tools::test::Sample, ...)
```

解码单帧失败（字节不是该类型的合法编码）**只对该帧告警并继续**，其余帧照常打印。

#### 2.1.1 `hz`：两种输出形态 + 样本窗口 + 独立打印节拍

`hz` 是**持续命令**（`rostopic hz` 的形状），两件事是**分开的两个时钟**：

| 时钟 | 选项 | 作用 |
| --- | --- | --- |
| **窗口** | `--window N`（默认 10000） | 每个 topic 保留**最近 N 个到达间隔**（`deque(maxlen=N)`）；平均速率、间隔的 min/max/std dev、平均/最小/最大间隔都从这 N 个间隔算 |
| **打印节拍** | `--interval-ms MS`（默认 1000） | 每 MS 毫秒打**一个 block**：多 topic 时一个 block 是"表头 + `=` 分隔线 + 每个 topic 一行"，单 topic 时是两行。与窗口大小无关 |

两个时钟都不影响取样：每个 topic 建**一个长生命周期的字节级订阅**（§3.6），循环里每 2 ms 取一次样本，
每取一帧就记下"距上一帧的间隔"塞进窗口。所以 block 边界上不丢帧，也不会出现"一个 block 只有一个样本却报出精度"——
窗口的单位是**样本数**，不是时长（这是 `rostopic hz` 的窗口语义，本节末尾逐条对照）。

`--window` 必须是**正整数**：`0`、`-5`、`abc` 都是用法错误（退码 2，stderr 说
`window must be a positive integer`）；`--interval-ms` 同理（`interval must be a positive integer`）。

**两种输出形态**（列宽与小数位见 §4.1）：

单 topic：开头打一次 `subscribed to [...]`，之后每 `--interval-ms` 一个两行的 block（第二行以 `\t` 开头）：

```text
subscribed to [/track_decision_to_planner]
average rate: 9.996
	min: 0.098s max: 0.102s std dev: 0.00110s window: 7
average rate: 9.982
	min: 0.098s max: 0.102s std dev: 0.00094s window: 17
average rate: 9.982
	min: 0.098s max: 0.102s std dev: 0.00093s window: 27
```

（实测：10 Hz 的发布端，`astra topic hz /track_decision_to_planner --count 3 --interval-ms 1000`。）

多 topic：**每个 block 都重复表头 + `=` 分隔线**，block 之间空一行，列宽随名字走
（`W = max(26, 最长 topic 名 + 3)`：名字不会贴到 `rate` 列上，短名字时也不至于挤成一列数字，§4.1）：

```text
         topic                 rate   min_delta   max_delta    std_dev    window
===============================================================================
/track_decision_to_planner   9.987   0.0984      0.1018      0.0010139   8     
/track_decision_to_control   9.986   0.0993      0.1009      0.0005095   7     

         topic                 rate   min_delta   max_delta    std_dev    window
===============================================================================
/track_decision_to_planner   9.985   0.0983      0.1018      0.0009275   18    
/track_decision_to_control   9.985   0.0988      0.1018      0.0007607   17    
```

（实测：两个 10 Hz 的发布端，`--count 2 --interval-ms 1000`。行尾的空格不是笔误：`window` 列 6 字符左对齐，
标记接在它的补白之后，所以整行不会被裁掉。）

**列语义：表里的 min/max 是"间隔（秒）"，不是"速率"**。这是 `rostopic hz` 的口径，也是本工具的口径：

| 列 / 字段 | 含义 |
| --- | --- |
| `rate`（单 topic 的 `average rate: N`） | `1/mean(interval)`：窗口内的平均速率（Hz） |
| `min_delta` / `max_delta`（单 topic 的 `min:` / `max:`） | 窗口内**最短 / 最长到达间隔**（秒）：`min(interval)` / `max(interval)`。**不是** MIN/MAX 速率——`min_delta` 越小说明来得越快 |
| `std_dev`（单 topic 的 `std dev:`） | 窗口内到达间隔的**总体标准差**（除以 n，秒）；越大说明抖动越大 |
| `window` | 窗口里**到达间隔的个数**（= 消息数 − 1），上限是 `--window`；它每个 block 都涨，不是时长 |
| （只在 `--json` 里）`min_rate_hz` / `max_rate_hz` | `1/max(interval)` / `1/min(interval)`：窗口里最慢/最快那一帧的速率 |

一句话：**表里给"多久来一帧"，JSON 两族都给**——人眼看间隔，脚本要速率不必自己取倒数（§4.2）。
窗口里还没有间隔（只收到一帧）时这几个数字如实报 `0.0`（`window` 报 `0`），不是猜的：多 topic
的表格四舍五入到该列位数后按最短表示打印（`0.03531` 照打、`0.105` 不是 `0.10500`，§4.1），
单 topic 的两行仍是固定位数。

**`Ctrl-C` 先打最后一组再退**：SIGINT 只置一个标志（`_StopRequest`，§3.4），循环从自己的出口离开；
被打断的那一刻正在测的窗口**照样打成一个完整 block**，然后退码 0。所以 `^C` 之后总还有一组数字：

```text
$ astra topic hz /track_decision_to_planner        # 2.5 s 后 ^C
subscribed to [/track_decision_to_planner]
average rate: 9.987
	min: 0.098s max: 0.102s std dev: 0.00103s window: 8
average rate: 9.980
	min: 0.098s max: 0.102s std dev: 0.00100s window: 18
average rate: 9.977                                # ← 这一组是 ^C 之后打的
	min: 0.098s max: 0.102s std dev: 0.00094s window: 22
$ echo $?
0
```

`--count` 打满则**不再多打一组**：它本来就是正常结束，不是被打断。

**退出只有四种情况**：

| 情况 | 退出码 |
| --- | --- |
| `Ctrl-C`（SIGINT） | 0：先打最后一个 block，再安静退出、不打 traceback；第二下 Ctrl-C 只是再置一次标志（幂等），不会打断清理 |
| `--count N` 打满 N **个 block** | 0（多 topic 时一个 block 含每个 topic 一行；N 按 block 计，不按行、不按 topic 计） |
| 用法/参数错误 | 2 |
| **显式**给了 `--timeout-ms`，且有 topic 到该时长**一帧都没收到** | 1：stderr 指出是哪个 topic、过了多少毫秒 |

**默认一直跑**：不给 `--count` 就一直打 block；不给 `--timeout-ms` 就**没有上限**。
`--timeout-ms` 因此在 `hz` 上是"可选的失败边界"，不是默认预算（其他命令仍是默认 2000 ms，§3.4）。

**没有数据 = 一条结论，不是失败**：

| 情形 | 单 topic 形态 | 多 topic 形态 | NDJSON |
| --- | --- | --- | --- |
| topic 存在，这个 block 没有新样本 | 单独一行 `no new message`（上一组数字不再重打） | 该行照常打数字，行尾附 `  no new message` | `"status": "no_new_message"`；速率与 `samples` **保留窗口里的值**（不清零） |
| type/schema 还查不到（图上没有该 topic，或端点还没报身份） | 单独一行 `no new message (waiting for /t to appear)` | 该行行尾附同一句话 | 同上，`type_name` 为 `""`，`samples` 为 0 |
| 这个 block 跨过一次中断（断流后的第一帧） | 数字下面多一行 `\tstream resumed after 30.1 s` | 行尾附 `  stream resumed after 30.1 s` | `"status": "restarted"`；数字仍是**上一段**窗口的 |
| 复位后新一段只有 1 个间隔 | 数字下面多一行 `\twarming up` | 行尾附 `  warming up` | `"status": "warming_up"`；速率就是这 1 个间隔的倒数 |

多 topic 形态下这些标记**不动列**：接在 `window` 列的补白之后，前面的数字列一个字符都不挪。

命令**每 50 ms 轮询一次图**：topic 一出现就地建订阅、当个 block 即开始测量，
所以"先起 hz、后起发布者"不会白丢一次打印。连续多个 block 没有数据**不会**让命令退出——
"这个 topic 到底有没有数据"本身就是这条命令要回答的问题。
（端点在图上但报不出可用的类型身份时，stderr 只说一次原因，然后照常打 block：`hz` 不建读者，也不退出。）

**一个 block 里的统计口径**（窗口里存的是**到达间隔**，即相邻两帧的取样本时刻之差）：

| 字段 | 定义 |
| --- | --- |
| `rate_hz` | `1/mean(interval)`，等价于 `间隔数 / 窗口覆盖的时长`（表里的 `rate`） |
| `min_rate_hz` / `max_rate_hz` | `1/max(interval)` / `1/min(interval)`（窗口里最慢/最快的那一帧）；**表里不出现**，只走 JSON |
| `mean_interval_ms` / `min_interval_ms` / `max_interval_ms` | 窗口内间隔的均值 / 最小 / 最大（**毫秒**，JSON；表里换成秒、最多 5 位小数并去零） |
| `std_dev_s` | 窗口内间隔的总体标准差（**秒**；表里的 `std_dev` 就是它） |
| `samples`（表里的 `window` 列） | **窗口里的间隔数**，= 消息数 − 1；上限就是 `--window` |

**不需要类型知识**：只数到达，从不解码（连类型注册表都不读），但要图上查到的业务类型身份才能建读者（§3.6）。

**没有新样本的 block 不清零**：窗口是滑动窗口，一个 block 只是"读一次窗口"，所以 topic 静默之后
每行仍报窗口里的统计量，只是多一句 `no new message`、NDJSON 的 `status` 变成 `no_new_message`。
"这条 topic 现在有没有数据"由 `status` 回答，不靠把数字改成 0 来回答。

**断流复位：中断不是发布周期**

窗口存的是**到达间隔**，"静默很久之后的第一帧"因此带来一个等于中断时长的间隔（1 Hz 停 30 s 就是一个
30 s 的间隔）。它不是一个发布周期，而是"流断过、又回来了"的证据，必须挡在窗口外：

| 环节 | 规则 |
| --- | --- |
| 判定 | 新样本取到时算 `delta = now - last_sample_time`；`delta > gap_threshold` 即中断 |
| 丢间隔 | 这个 `delta` **不进窗口**；新的一段（epoch）从这一帧重新累积 |
| 标注 | 这一 block 多一句 `stream resumed after 30.1 s`（单 topic 是数字下面的 `\t` 行，多 topic 是行尾），NDJSON `status = "restarted"` |
| 上一段 | 复位 block 本身仍报**上一段窗口**的数字（断流前的 rate/min_delta/window）：新一段的第一个间隔到达时才清空旧窗口再入队，所以复位 block 不会退化成 0.000，两段也不会被平均到一起 |
| 恢复首行 | 新一段只有 1 个间隔时速率就是 `1/该间隔`（不等窗口填满，也不是 0.000），`status = "warming_up"` |

`gap_threshold` 默认**自适应**：`3 × max(1 s, 窗口内平均间隔)`；窗口为空（刚启动、还没有
任何间隔）时就是 `3 × 1 s = 3 s`。三条理由：

- 下限 1 s 挡的是"高频 topic 抖一下"：20 Hz 的 200 ms 停顿仍是它的一个慢间隔，不是中断；
- 3 倍周期挡的是"慢 topic 的正常间隔"：0.1 Hz 每 10 s 一帧的 topic 不该每 10 s 断一次；
- **1 s 的下限也乘 3**，因为 1 Hz topic 的周期正好等于 1 s：阈值若停在 1 s，健康 1 Hz 流的每个间隔都会
  被判成中断（实测就是这么翻车的），所以下限是"一个周期的量级"，不是阈值本身。

`--gap-reset-ms N` 显式覆盖：`N > 0` 就是 N 毫秒，`N ≤ 0` **关闭**断流复位（对照实验用）。
关闭之后那个 30 s 的间隔照旧进窗口：1 Hz 的流会掉到 **0.14~0.30 Hz**，并且要几十个 block 才慢慢爬回来——这正是
这个功能要解决的问题，也是用例里必须同时断言的那组对照数字（§6 `astra_tools.python_hz_resume`）。

`status` 因此是四个值：`ok`（这个 block 有新样本，窗口至少 2 个间隔）、`no_new_message`
（这个 block 没有新样本，数字保留）、`restarted`（跨过一次中断）、`warming_up`
（复位后的新一段只有 1 个间隔）。

**为什么和 `ros2 topic hz` 不一样**：它把同样的中断间隔也塞进窗口，但（a）窗口默认 10000 个样本，
一个离群值只占万分之一；（b）**中断期间它什么都不打印**，用户根本看不到中间那段。我们两条都不同：用户要求
"没数据也每秒打一个 block `no new message`"，所以中断期一直在打，恢复时那个大间隔会立刻污染小窗口，
并且肉眼可见地持续几十个 block。结论是**显式复位**，而不是靠大窗口稀释、靠沉默掩盖。

**低频 topic 不会出现假精度**：2 Hz 的 topic 配 `--interval-ms 1000`，窗口一个 block 一个 block 累积
（1 → 3 → 5 → 7 个间隔……），`min_delta`/`max_delta` 因此稳定在真实间隔（500 ms → 0.5000/0.5000）附近；
时间窗做不到这件事——它每个 block 只装 1~2 帧，min/max 是单次抖动的猜测。

**与 `rostopic hz` 的逐条对照**：

| 维度 | `rostopic hz <t>` | `astra topic hz <t>...` |
| --- | --- | --- |
| 输出形态 | 单 topic：`subscribed to [...]` + `average rate` 两行；多 topic：每个 block 重复表头的表格 | 相同（两种形态、列名、小数位、`=` 分隔线、行尾补白都对齐） |
| 窗口 | `--window/-w N`：最近 N 条消息的到达间隔（默认 10000） | 相同：`--window/-w N` 个到达间隔（默认 10000），`deque(maxlen=N)` |
| 统计量 | 平均速率 + min/max 间隔 + std dev + 窗口条数 | **相同**：`rate` + `min_delta`/`max_delta` + `std_dev` + `window`（std dev 是总体标准差，除以 n） |
| 打印节拍 | 约每秒一次（距上次打印满 1 s 且仍有新消息才打；没有这个开关） | `--interval-ms`（默认 1000）：固定节拍，**没有新消息也打一个 block** |
| 多 topic | 一个进程看一个 topic（`ros2 topic hz` 收多个时是几组两行的行交替出现） | 一次订阅多个 topic：一个 block 里一行一个 topic，表头每 block 重复 |
| 没有数据 | 打一行 `no new messages`，一直等 | 每 block 一句 `no new message`（数字保留），也不退出 |
| 断流后恢复 | 中断间隔进窗口，靠 10000 的窗口稀释 | **显式复位**：超过阈值的间隔丢弃、窗口从新一段累积，block 标注 `stream resumed after …` / `status=restarted`（与 ROS 2 的差异见本节） |
| 图里还没有该 topic | 无限等（没有任何输出） | 每 block 一句 `no new message (waiting for …)`，出现即开始测量 |
| `Ctrl-C` | 退出 | **先打最后一个 block 再退**，退码 0 |
| 脚本化终止 | 无（只能 Ctrl-C / `timeout`） | `--count N`：打满 N 个 block 退码 0 |
| 机器可读 | 无 | `--json` → NDJSON，一行一个对象，带 `status` 与 `std_dev_s` |
| 失败边界 | 无 | 只有显式 `--timeout-ms` 能把"一直等"变成"退 1 + 说明"，默认没有上限 |

### 2.2 `astra node`

| 子命令 | 语义 | 选项 |
| --- | --- | --- |
| `list` | 域内节点：名字（含命名空间）、pid、host、端点数 | — |
| `info <name>` | 一个节点的 pid/host/backend/domain 与端点明细（topic + 类型 + pub/sub） | — |
| `kill <name>` | 对本机 pid 发 SIGTERM | `--yes`（必须显式给） |

`kill` 的拒绝规则（全部给出明确错误，不静默失败）：

| 情况 | 行为 |
| --- | --- |
| `--timeout-ms` 内找不到该名字 | 退出码 1，stderr 列出已知节点名 |
| 节点 host 与本机 host 不同 | 退出码 1，说明跨主机不处理 |
| 节点 pid 就是本进程 | 退出码 1，拒绝 |
| 节点 pid ≤ 0 | 退出码 1，拒绝 |
| 没给 `--yes` | 退出码 2，打印将要发信号的 pid/host |
| `kill(2)` 失败（EPERM/ESRCH） | 退出码 1，打印 `strerror` |

### 2.3 公共选项

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `--domain-id <id>` | 0 | DDS domain id，范围 `[0, 2147483647]` |
| `--backend <name>` | `fastrtps`（`ASTRA_RCL_DEFAULT_BACKEND_NAME`，D20） | 后端插件名 |
| `--timeout-ms <ms>` | 2000 | 等图数据/等发现的最长时间，范围 `[0, 3600000]` |
| `--json` | 关闭 | 机器可读输出（§4.2） |
| `--no-daemon` | 关闭 | 强制直连：本进程自己开域查图，不碰常驻服务（§3.8.4） |

公共选项写在一个分组之后、子命令前后都可以（`astra topic list --json` 与 `astra topic --json list` 等价）。
`--no-daemon` 还多一种写法：放在分组之前（`astra --no-daemon topic list`），因为"这次不要 daemon"是
对整条命令说的；这一条是顶层接受的唯一选项，它把 `ASTRA_NO_DAEMON` 置 1 再交给分组（§3.8.4）。

### 2.4 用法错误的判定

以下都是**用法错误**（退出码 2）：缺分组、未知分组、规划中的分组、分组放错位置（`astra --json topic list`）、
缺子命令、未知子命令、未知选项、选项缺值、数值选项非法（domain/timeout/window/count）、
`info|echo|type|hz` 少了 topic 名、`astra node kill` 没给 `--yes`。

### 2.5 shell 补全

补全是"CLI 出候选、shell 消费"：CLI 里没有第二张命令表，候选就是把 §2.0 的解析器树读回来。

| 部分 | 位置 | 作用 |
| --- | --- | --- |
| `astra __complete <words...>` | 隐藏子命令（不是分组，不出现在任何帮助文本里） | argv 是"命令名之后、到光标为止"的词，最后一个词是当前（可能为空的）前缀；stdout 每行一个候选，退出码恒 0，不打印任何诊断 |
| `share/astra/completion/astra.bash` | 安装前缀，`astra_tools` 组件 | `_astra_completion`：把 `COMP_WORDS`（去掉命令名）连同 `COMP_CWORD` 交给上一条，`mapfile` 读回候选，`complete -F _astra_completion astra` |
| `setup.bash` | 前缀根 | bash 下自动 source 上一条；`setup.sh` 只设变量，`sh`/dash 没有可编程补全，跳过且不报错 |

候选有两种来源，位置由 §2.0 的解析器决定：

- **静态**：当前层的分组名、子命令名、以及当前词以 `-` 开头时的可用选项（`-h`/`--help` 也在内，
  但 argcomplete 那条路径按 ros2cli 的习惯排除它）；
- **动态**：topic 名与 node 名。它们所在的 argparse action 上挂一个 completer（`completers.py`），
  `__complete` 与 argcomplete 用的是**同一个**可调用对象：

| completer | 数据来源 | 上限 |
| --- | --- | --- |
| `TopicNameCompleter` | daemon 的图缓存（§3.8），没有 daemon 时退回 `Node.get_topic_names_and_types()`（§3.1） | 整个查询 250 ms（开域、查图、关域都算） |
| `NodeNameCompleter` | daemon 的节点表（§3.8.3），没有 daemon 时退回 `/astra/discovery_info` 心跳（§3.2） | 同上 |

daemon 在跑时，一个 Tab 只是"连本机 socket 问一句"：节点名来自 daemon 一直在收的心跳表，
所以同一秒里连按五次都能命中（§3.8.3）。没有 daemon 时下文那段"1 Hz 心跳窗口"的说明仍然成立。

超时、后端失败、域里没有 → **空列表**：按 Tab 不打印诊断、不 hang。这是契约，不是降级。
补全进程与 §3.5 一致地把 `ASTRA_GRAPH_DISCOVERY` 置 0，自己不广播心跳，也就不会出现在
`astra node list` 里。

**预算与 `ASTRA_COMPLETE_BUDGET_MS`**：默认 250 ms 覆盖整个查询（开域、查图、关域）。
topic 名来自图查询（毫秒级），默认预算下必中；**没有 daemon** 时 node 名来自 1 Hz 心跳，
250 ms 只覆盖不到一个周期，所以 `node ... <TAB>` 的候选是"这个窗口里到达过心跳"的节点，经常是空的——
再按一次 Tab 即可（daemon 在跑时这一条不成立：它一直在收心跳，见 §3.8.3）。
愿意用等待换确定性的人可以设环境变量：

```bash
export ASTRA_COMPLETE_BUDGET_MS=1200    # node 补全稳定命中；topic 不受影响
```

- 只影响 `__complete` 的动态查询，topic 与 node 共用同一个预算；
- 合法范围 `(0, 5000]` 毫秒；非数字、`0`、负数、`> 5000` 一律**忽略并用默认**，
  不报错、不打印（一个环境变量打错不该让 Tab 变成诊断输出）；
- 设了较大值的代价是那个位置的 Tab 会等到预算用完，所以默认保持 250 ms。

**可选的第二条路径**：装了 `argcomplete` 时，`main()` 在跑命令之前先给它一次机会
（`autocomplete(parser, exclude=['-h', '--help'], always_complete_options=False)`，与 `ros2cli` 同参），
于是 `eval "$(register-python-argcomplete astra)"` 也能补全；它调用的是同一份 completer
（argparse action 的 `action.completer` 钩子，不是 `choices`——后者会被 argparse 当成成员集合校验）。
`argcomplete` 是**可选**依赖：`try/except ImportError`，没装时这条路径不存在，补全仍由上面三行工作。
setup 脚本**不**自动执行 `register-python-argcomplete`：两条注册路径同时生效会互相覆盖。

## 3. 数据来源与新鲜度

### 3.1 topic / 业务类型 / 端点计数：图查询

`astra_rcl` 的四个查询函数（`docs/design/astra_rcl.md` §3.9）经 `astra_rclpy` 暴露，工具**只调 `astra_rclpy`**：

| 工具用法 | astra_rclpy（工具真正调的） | 底层 C ABI |
| --- | --- | --- |
| `topic list` 的名字/类型、`topic type` 的类型名 | `Node.get_topic_names_and_types()` → `[(name, [type_name])]` | `astra_rcl_get_topic_names_and_types()` |
| `topic list/info` 的 1/1 计数 | `Node.count_publishers()` / `count_subscribers()` | `astra_rcl_count_endpoints()` |
| `topic list --verbose` 的 SCHEMA、`info` 的 Schema、`echo/hz` 的订阅身份 | `Node.get_publishers_info_by_topic()` / `get_subscriptions_info_by_topic()` → `TopicEndpointInfo.schema_hash` | `astra_rcl_get_endpoint_info()` |
| `topic info` 的端点明细 | 同上一行的两个方向 | 同上 |
| `--participants`（规划） | `Context.get_participants()` | `astra_rcl_get_participants()` |

schema hash 从**端点记录**读，而不是从“topic 记录”读：rclpy 形状的 `get_topic_names_and_types()`
只给名字与类型名，而 32 位 schema hash 本来也是端点的属性（`topic list --verbose` 因此每个 topic 多一次
端点查询，`list` 不给 `--verbose` 时也要读它——`Type` 与 `Schema` 是同一份身份的两半）。
没有 astra 端点描述的 topic 两个字段都是空，工具如实打印 `-`。

业务类型身份来自端点 USER_DATA（`astra:type=<FQN>;schema=<32hex>`，D19），两个后端都实现了；
对外命令行**从不**暴露 USER_DATA 的编码。

### 3.2 节点名 / pid / host：`/astra/discovery_info`

节点身份不在 DDS 图里（DDS 的 builtin sample 没有节点名、pid、host）。工具订阅
`/astra/discovery_info`（IDL 类型 `astra.graph.msg.NodeState`，`astra_rclcpp/idl/graph.idl`，
`docs/design/astra_rclcpp.md` §3.10），以**字节**订阅（`Node.create_generic_subscription()` +
`take_serialized()`，§3.6 的同一条通路），再按 topic 的方式解码：类型身份来自图查询，schema 来自
安装的类型注册表，字节交给 `astra_rclpy.codec.decode_payload()`。规则：

- **TTL 5 s**：最新心跳超过 5 s 的节点不再列出；
- **`is_alive=false` 立即移除**：退出时发的"bye"是最终状态，不等 TTL；
- 去重键 = `(完整节点名, pid)`：同名不同 pid 的两个进程是两个节点；
- 端点数取心跳里 `endpoints` 的长度——心跳不会列出工具自己，也不会列出 `/astra/discovery_info` 自身。

心跳的周期是 1 s，且"节点端点集合变化时立刻重发"。**1 Hz 那一路是节点的 wall timer，
只有在该节点被 executor 驱动时才会触发**；一个从不 spin 的节点只在构造时发一次心跳。
测试 fixture 因此会 spin（§6.2）。

**心跳就是普通 topic（已完成）**

心跳迁到 IDL 之后（`astra_rclcpp/idl/graph.idl`），node 半边与 topic 半边走**同一条**读取路径，
工具里不再有自己的解析器：

| # | 改动点 | 迁移前 | 现在 |
| --- | --- | --- | --- |
| 1 | 载荷来源 | `toolkit._parse_node_state()`（手写 protobuf 读取器，字段号即 schema） | 心跳类型在安装的类型注册表里，`codec.decode_payload(payload, type_name, registry.resolve)` 解出 dict；`struct` 与该族读取器已删除 |
| 2 | 类型身份 | 工具只要求心跳 topic 的 schema hash 是"32 位十六进制" | 与 topic 半边完全一致：`toolkit.require_usable_identity()`（`is_schema_hash()` + 缺身份的提示），两个命令只有这一份身份校验 |
| 3 | 字段语义 | `toolkit.DiscoveredNode/DiscoveredEndpoint` 由 protobuf 字段拼出 | 字段名由 IDL 注册表文档决定（`name`、`namespace_`、`host`、`pid`、`stamp_ns`、`endpoints`、`is_alive`、`rmw_implementation`、`domain`；端点 `topic`/`type_name`/`is_publisher`），对象本身不变，所以输出与 `--json` 形状不变 |

规则本身（TTL、bye、去重键、端点数）与 payload 的编码方式无关，迁移时没有改。

一处**故意不**与 topic 半边相同：`echo` 遇到解不开的样本是"stderr 一行 + 继续"（一条流有上万个样本，
扔掉一帧不影响结论），`astra node` 是"一个解不开的样本即失败"（通道只有一种类型，解不开意味着注册表里的
schema 与发布方不一致，静默跳过会把它变成一份缺节点的清单）。所以后者的坏样本是退出码 1 + 一行说明。

### 3.3 为什么必须复用同一个 participant

图查询由"调用者所在 participant"回答，而 participant 本身就在图里：

- 自建一个 participant 专门看图 → `astra_rcl_get_participants()` 永远比真实值多 1；
- `count_endpoints(topic)` 里的读者/写者计数也会把工具自己的端点加进去。

所以工具只创建**一个** `Context`，所有查询和所有实体都在它里面；这也是 `astra_rcl` 的图查询 ABI
挂在 `astra_rcl_context_t` 而不是"某个新句柄"上的原因。

这条规则推到极致就是 `astra daemon`（§3.8）：一次调用开一个域太贵，那就让**一个进程**开着域，
别的进程连它问——同一个 participant 服务很多次调用，而不是每次调用建一个 participant。

### 3.4 等待规则（`--timeout-ms`）

| 命令 | 等待策略 |
| --- | --- |
| `topic list` / `node list` | 轮询到 `--timeout-ms` 用完，打印**最后一次**快照（越等越全） |
| `topic info` / `echo` / `hz` / `node info` / `kill` | 轮询到"目标出现"或超时，出现过就立刻返回 |
| 轮询间隔 | 50 ms（图查询）；2 ms（取样本） |
| `echo` | 订阅建立后没有总超时：它是流式命令，靠 `--count` 或 Ctrl-C 结束 |
| `hz` | **不等超时**：topic 没出现就一直等；每 `--interval-ms` 打一个 block（窗口是最近 `--window` 个到达间隔），靠 `--count` 或 Ctrl-C 结束（Ctrl-C 还会把正在测的那个 block 打出来）。只有显式给了 `--timeout-ms` 才有失败边界（§2.1.1） |

"域里没有"从不表现为挂死：`list` 打印空表（退出码 0），`info/echo/node info/kill` 打印
明确错误（退出码 1），见 §5。`hz` 是唯一的例外，因为它的答案本身就是"在等"：topic 不在图里、
或这个 block 没有新样本，都是**一条结论**（`no new message`），退码仍是 0（§2.1.1）。

**daemon 在跑时的差别**（§3.8.4）：`list` 不再轮询到 `--timeout-ms`，而是直接回答 daemon 的
快照（那是 150 ms 内的图，比"等两秒再打印"更准）；`info/type/node info` 的等待变成"每 50 ms 问一次
daemon，目标出现就返回"。`--timeout-ms` 的语义（等多久、超时怎么说）一个字没变。

### 3.5 工具自己不出现在图里

工具启动时（`main()` 的第一件事）把 `ASTRA_GRAPH_DISCOVERY` 置 `0`：
它要读 `/astra/discovery_info`，就不该在这个通道上广播自己。否则 `astra node list` 会把自己列进结果。

代价：工具创建的 Node 不会出现在任何人的节点列表里（这是想要的），但它创建的**订阅**
仍然是 DDS 读者，会出现在 `topic info` 的计数里——与 ROS 2 的 `ros2 topic echo` 一致。

### 3.6 echo / hz 的字节级订阅

两者都走 `Node.create_generic_subscription(topic, type_name, schema_hash, depth)`
（→ `astra_rcl_subscription_init` + `astra_rcl_take_serialized`，`docs/design/astra_rclpy.md` §4.1）：

- 读者用**图上查到的业务类型身份**创建，不要求任何消息类（工具没有、也不该有）——因此 `rcl` 的类型守卫照常生效，
  别的类型的样本会被丢弃并计数，不会送进解码器；
- 取样本拿到信封（type_name/schema/seq/stamp）+ payload 字节，不调用反序列化；
- `echo` 的解码在拿到字节之后：`registry` 查 schema，`codec.decode_payload()` 解成 dict，`yamlprint` 打印；
  `hz` 只数到达，从不解码（它连类型注册表都不读），且读者在整条命令里只有一份：行与行之间不重建，所以不丢样本；
- QoS 固定 `keep_last(100) + reliable + volatile`（在 astra_rclpy 里就是一个整数 depth `100`）——与默认发布端 QoS 相容，
  也和 `/astra/discovery_info` 的信道 profile 一致；工具不提供 QoS 选项（YAGNI）。

**前提**：图上必须能查到该 topic 的业务类型身份。查不到（对端不是 astra 端点、没写 USER_DATA）时，
工具**拒绝**建读者并说明原因——不是静默降级成"收不到任何东西"。

### 3.7 类型从哪来：安装的类型注册表

`echo` 的解码能力来自 `share/astra/types/`（契约见 `docs/09-type-registry.md`）：

    <prefix>/share/astra/types/<package>/index.json
    <prefix>/share/astra/types/<package>/<idl-stem>/<mangled>.json

- 工具扫描每个 registry 根下的 `*/index.json` 并**合并** `types` 映射，各消息包互不覆盖；
  同一个 `type_name` 被两个包声明时**保留第一个并告警**；
- 旧布局（registry 根下的单份 `index.json`）仍被读取，但不再依赖它；
- 搜索顺序：`$ASTRA_TYPE_REGISTRY_DIR`（`:` 分隔多个根）→ 本文件所在前缀的 `share/astra/types`
  → `/usr/share/astra/types` → `/usr/local/share/astra/types`。
- 心跳类型走**同一套**注册表：`astra_rclcpp` 把 `astra.graph.msg` 装成自己的包目录
  （`share/astra/types/astra_rclcpp/`），所以 node 半边与 topic 半边读的是同一份基础设施，
  没有第二套类型来源（§3.2）。

### 3.8 常驻查询服务（daemon）

每次查询都要建 participant——实测 `astra __complete topic echo ""` 冷启动 0.29~0.31 s，
其中图查询本身只有几毫秒。所以工具集里有一个**常驻进程**：它开一次域，把图查询和节点表放在
本机 Unix domain socket 后面，别的进程连它问（ROS 2 的 `ros2cli` daemon 是同一思路，§8）。
代码在 `python/astra_tools/daemon.py`（协议、客户端、服务端）与 `daemon_cli.py`（`astra daemon` 分组）。

#### 3.8.1 进程、socket 与文件

| 东西 | 位置 | 权限 | 说明 |
| --- | --- | --- | --- |
| socket | `${XDG_RUNTIME_DIR:-/tmp}/astra/daemon-<domain>-<backend>.sock` | 0600 | 一个 `(domain, backend)` 一个 daemon；路径里带这两个，所以两个域不会共用 |
| 目录 | `${XDG_RUNTIME_DIR:-/tmp}/astra/` | 0700 | 不存在就建；已有但更宽就收紧 |
| 锁 | 同目录，`.sock.lock` | 0600 | flock：拉起时串行化、daemon 活着的整个期间持有；进程退出即释放，**文件保留**（删它会让等在旧 inode 上的进程和新建文件的进程各持一把锁） |
| 日志 | 同目录，`.log` | 0600 | 子进程的 stdout/stderr（vendor 中间件的告警都落在这里，不落到终端）；超过 1 MiB 下次拉起时清空 |

- **生命周期**：只由 `astra daemon start` 或"命令发现没有 daemon 时自动拉起"（§3.8.4）产生；
  **不自动退出**（没有空闲超时），`astra daemon stop` 或 SIGTERM 结束它。
- **清理**：进程退出时 unlink **自己 bind 的**那个 socket（`finally`；抢锁失败、从没 bind 过的
  进程什么都不删）；被 SIGKILL 打断时 socket 文件留在原地，下一个客户端的 connect 拿到
  `ECONNREFUSED`，删掉这个死文件并重新拉起（§3.8.4）。
- **不广播**：daemon 与工具一样把 `ASTRA_GRAPH_DISCOVERY` 置 0（§3.5），所以它不会出现在
  `astra node list` 里；但它的 participant 照旧出现在 `get_participants()` 里——那是一句实话。
- `setup.sh` / `setup.bash` / `setup.zsh` **不**拉起 daemon：装完不用就不该有后台进程（`docs/06-install-layout.md` §5.2）。

#### 3.8.2 协议

一行请求、一行响应，JSON：

```text
-> {"op": "topic_names_and_types"}
<- {"ok": true, "result": [{"name": "/chatter", "type_name": "astra::fixture::Chatter", "schema_hash": "..."}]}
<- {"ok": false, "error": "unknown op 'nonsense'"}
```

| op | 参数 | `result` |
| --- | --- | --- |
| `ping` | — | `{pid, domain_id, backend}` |
| `status` | — | `{pid, socket, domain_id, backend, cache_ms, cache_age_ms, uptime_s, nodes, participants, heartbeat}` |
| `topic_names_and_types` | — | `[{name, type_name, schema_hash}]`，按名字排序 |
| `count_endpoints` | `topic` | `{publishers, subscribers}` |
| `get_endpoint_info` | `topic` | `[{guid, is_publisher, type_name, schema_hash}]` |
| `get_participants` | — | `[guid]`（含 daemon 自己） |
| `nodes` | — | `[{name, host, pid, backend, domain, age_ms, endpoints:[{topic, type_name, is_publisher}]}]` |
| `shutdown` | — | `{pid}`，然后进程退出 |

- 一行一个连接：客户端写一行、读一行、关连接；服务端一次服务一个连接，单线程拥有 Context、
  订阅、节点表和缓存（所以没有锁，也不会读到半张表）。
- 未知 op、非 JSON、不是对象、缺 `topic` → `{"ok": false, ...}`，**daemon 继续服务**
  （常驻进程不能因为一个坏请求退出）；`astra_rcl` / `DiscoveryError` 的失败原样回到 `error`。
- 协议里没有第二种数据形状：`topic_names_and_types` 的字段就是 §3.1 的三个身份字段，
  `nodes` 的字段就是 §3.2 的节点身份加一个 `age_ms`（daemon 侧"上次心跳到现在"，客户端据此换算成本地时钟）。

#### 3.8.3 缓存与节点表

- **图缓存**：每个查询（topic 列表 / 每个 topic 的计数 / 每个 topic 的端点）保存 `--cache-ms`
  毫秒（默认 **150**，可配 0~5000）。连续按 Tab 只打一次 DDS；域里刚变的东西最晚 150 ms 后跟上，
  仍然远小于人眼能察觉的刷新间隔。
- **节点表**：daemon 常驻订阅 `/astra/discovery_info`（心跳本来就是 1 Hz），用 `toolkit.NodeTable`
  维护 TTL 5 s 的节点表——**与直连路径是同一段解码代码**（`toolkit.NodeTable` 被两边共用），
  所以同一个心跳在两条路径上得到同一个名字、pid 和端点。于是:
  - `astra node list` 不必再等 1 s 的心跳：表里有的节点立刻回答；
  - `node ... <TAB>` 在 daemon 在跑时 **5/5 命中**，不再受"250 ms 里正好来了一个心跳"的约束；
  - 心跳是"bye"时立即从表里删掉；不再发心跳的节点在 5 s 后过期（§3.2 的 TTL 不变）。
- **刚起来的 daemon 不猜**：还没收到过任何心跳时（最多 3 s 的宽限，覆盖发现 + 一个心跳周期），
  `nodes` 返回 `ok:false`（"还没读到心跳"），客户端据此退回直连读——空闲域与"还没热身"是两件事，
  拿空表冒充"没有节点"是错的。
- 心跳类型解不出来（注册表里没有 `astra.graph.msg`）时 `nodes` 也返回 `ok:false` 并带上原因，
  客户端退回直连，于是用户看到的仍是 §3.2 那句可操作的错误——不是一张空表。

#### 3.8.4 自动拉起、降级与 `--no-daemon`

客户端（`daemon.Session`）对每个分组命令与每个补全查询做同一件事：

1. 有 `--no-daemon`（或 `ASTRA_NO_DAEMON=1`）→ 直接走直连路径，连 socket 都不 stat；
2. socket 在且连得上（**连接超时 50 ms**）→ 问 daemon，按它的答案输出；
3. 连不上 → **拉起一个 daemon**（`subprocess.Popen(..., start_new_session=True)`，stdout/stderr 进日志，
   立即返回，不等它），**本次调用仍旧走直连路径**。所以第一次慢一次（还是老的 0.3 s），之后就是毫秒级；
4. daemon 明确拒绝（`ok:false`）或应答超时 → 本次调用走直连路径，**默认不打印任何东西**：
   降级后结果一样，只是慢，"为什么慢"不是调用者要的答案；只有 `ASTRA_TOOLS_VERBOSE=1` 时才把那一行
   诊断写进 stderr（不新增命令行选项，补全这种 `quiet` 路径永远不打印）。

拉起本身按"谁负责 spawn"串行化，避免"一串 Tab 起一串进程"——更避免"两个 Tab 起两个 daemon，
后一个 unlink 前一个的 socket，于是客户端连上的是一个没人应答的文件"：

- socket 旁边的 `.lock` 是唯一的仲裁者：拿到 flock 的进程负责 spawn，**并把锁的 fd 交给子进程**
  （`Popen(pass_fds=...)`，`ASTRA_DAEMON_LOCK_FD`）。锁在 fork 之前拿到、由 daemon 持有到它退出，
  所以"拉起已经开始"和"daemon 持有锁"之间没有空档——第二个 start 找不到"锁是空的"这一刻；
- 拿不到锁的进程**不 spawn**，而是轮询 `ping` 等那个 daemon：首探立即，间隔从 10 ms 退避到 100 ms
  上限，直到 START_TIMEOUT_MS（5 s）。判据是**应答**，不是 socket 文件存在——"文件在、进程已死"
  恰恰是这里最常见的状态，拿文件当判据就会对着一个死 socket 超时；
- 拉起者在拿到锁之后再探一次（双检），再 spawn；
- 锁文件里写一个**拉起时刻**，自动拉起路径 5 s 内不重复拉起（一次失败的拉起最多每 5 s 重试一次，
  而不是每个 Tab 一次）；显式的 `astra daemon start` 不吃这个窗口——用户要的就是现在起来；
- 例外：socket 文件在、但没人应答（`ECONNREFUSED`）说明上一个 daemon 已经死了，这时**立即重启**，
  不吃那 5 s；这种陈旧文件会被删掉，且**只重试一次**（不是一个删-起循环）；
- 自动拉起的"正在起 daemon"提示也属于诊断：默认不打印，`ASTRA_TOOLS_VERBOSE=1` 时与第 4 条同进
  stderr；显式的 `astra daemon start` 不受影响（它的结果本来就是它要说的东西）；
- 一次 start 等不到应答时报错，而不是沉默：日志路径 + 那个子进程的状态（还活着 / 退码几），
  子进程已经退出时再附上**日志最后 10 行**——一次失败的拉起必须能自证原因（`astra daemon stop`
  对称地等到进程真的消失才说 "stopped"）。

daemon 进程本身用同一把锁保证"一个 `(domain, backend)` 只有一个"：锁由拉起者交到它手上，
所以它从出生起就持有它；自己抢不到锁的那个安静退出（退码 0），并且**不碰**别人的 socket 文件。

| 命令 | 走 daemon | 为什么 |
| --- | --- | --- |
| `topic list` / `info` / `type` | 是 | 只需要图查询 |
| `node list` / `info` / `kill` | 是 | 只需要节点表 |
| `__complete` 的 topic / node 候选 | 是 | 同上，且这是最怕慢的路径 |
| `topic echo` / `hz` | **否** | 它们要在**本进程**建字节级订阅（§3.6），本来就得开域，再问一次 daemon 不但不快还多一次往返 |
| `daemon start/stop/status` | — | 它自己就是那条路 |

降级的定义很窄：**结果一样，只是慢**。两条路径共用同一段输出代码（`topic_cli` 把"取数据"和"打印"分开），
所以"daemon 说没有这个 topic"与"直连说没有这个 topic"是同一句话、同一个退码（§5）。

#### 3.8.5 一致性

`astra_tools.python_daemon` 里有一条对照用例：同一个域、同一时刻，
`topic list --json` 与 `topic list --json --no-daemon` 的文档**逐项相等**，
`topic info --json`（类型、schema、计数、端点顺序）与 `topic type`、`node list --json` 同样相等。
两个实现的差别只有"谁去问 DDS"：daemon 用 `Context.get_topic_names_and_types()` 直接拿到
name/type/schema（`astra_rmw` 的图缓存把 topic 级的 schema 取自它的端点，§3.1），
直连路径再从端点补一次 schema——同一个域里两者是同一个值，用例把它钉住。

#### 3.8.6 安全

- **只有本用户能连**：socket 是 0600、目录是 0700，内核在 `connect()` 这一步就拒绝别人；
  客户端连之前还会 stat 一次（属主不是自己就不连），服务端 accept 之后用 `SO_PEERCRED` 再核对 uid
  （防止有人把运行目录放宽了权限）。
- **没有网络监听**：`AF_UNIX` 而已，不占端口、不出网卡。
- **没有特权动作**：daemon 只回答图查询与节点表；`node kill` 仍然在调用它的进程里做（§2.2），
  所以"谁能发信号"完全由调用者的权限决定，daemon 不是提权通道。
- **请求是小输入**：一行最多 64 KiB，应答最多 8 MiB；超过就是坏对端，连接直接关掉。

## 4. 输出格式

### 4.1 文本

`list` 是表：表头 + 每行一条记录，列左对齐（数值列右对齐），两列之间两个空格：

```text
TOPIC                  TYPE                    PUBLISHER COUNT  SUBSCRIPTION COUNT
/astra/discovery_info  astra.graph.msg.NodeState             1                   0
/vehicle/state         aos::status::msg::DeviceInfo          1                   1
```

`info` / `node info` 是 `name: value` 块（冒号对齐），端点明细每行一条：

```text
Topic             : /vehicle/state
Type              : aos::status::msg::DeviceInfo
Schema            : 174ebb57727c8e1cad4d6140c9ec5dcc
Publisher count   : 1
Subscription count: 1
QoS               : unavailable (the discovery graph reports no remote endpoint QoS)
  pub  010f8cd4.7db8c924.00000000.00000203  aos::status::msg::DeviceInfo  174ebb...
```

`echo`（解码）每帧一份 YAML 文档，帧尾一行 `---`（与 `ros2 topic echo` 一致）：

```yaml
text: frame-99
count: 99
devices:
- model: sda
  cores: 8
note: null
---
```

`echo --raw` 每帧一个块，块首是 `[序号] <topic>`：

```text
[1] /vehicle/state
    type_name: astra::fixture::Chatter
    schema   : <该类型的 32 位小写十六进制 schema hash>
    seq      : 94
    stamp    : 1796409097.233167165
    arrived  : 1796409097.234245488
    bytes    : <该帧的字节数>
    hex      : <该帧的 XCDR1 字节，逐字节空格分隔>
```

`hz` 有两套排版（§2.1.1），都以**固定列宽**写：单 topic 是 `subscribed to [...]` 加"两行一组"；
多 topic 是表格，**每个 block 重复表头 + `=` 分隔线**，block 之间空一行，行尾的补白保留（标记接在补白之后）：

```text
      topic                 rate   min_delta   max_delta    std_dev    window
============================================================================
/astra_tools/codec        9.963   0.0993      0.1015      0.0007184   8     
/astra_tools/silent       0.0     0.0         0.0         0.0         0       no new message
```

**列宽由名字决定**：`W = max(26, 最长 topic 名长度 + 3)`——`+3` 是名字与 `rate` 列之间的空隙，
`26` 是下限，短名字时表格不至于缩成一列数字。数据行是 `"%-Ws%-8s%-12s%-12s%-12s%-6s"`，
字段起点为 `0 / W / W+8 / W+20 / W+32 / W+44`，行长 `W+50`（上面那段 W=26，行长 76）。

**分隔线的 `=` 个数等于行长**（`W+50`）。表头不是同一张格式串：它的每一格压在对应列上，起点为
`topic: W-20`、`rate: W+2`、`min_delta: W+9`、`max_delta: W+21`、`std_dev: W+34`、
`window: W+45`，行长 `W+51`——所以**表头比数据行和分隔线长 1 个字符**（`window` 那一格越过
分隔线右边一格）。这是从参考输出里量出来的形状，不是挑的。

（参考样例有两段：26 字符的名字（W=29、行长 79）与 31 字符的名字（W=34、行长 84）。两段的**数据行与分隔线**
同一套公式逐字节吻合；**表头以 W=34 那段为准**——W=29 那段的表头是"列宽跟随名字"之前的固定表头，比这条
公式整体窄 1 列（`topic` 偏右 1 列、其余偏左 1 列，行长 79 而不是 80），与一段真实的旧输出一致，不硬凑。）

| 列 | 宽度 / 对齐 | 四舍五入位数 |
| --- | --- | --- |
| `topic` | `W` 字符左对齐（`W = max(26, 最长名 + 3)`）；名字更长时整列变宽，表头与分隔线跟着变 | — |
| `rate` | 8 字符左对齐 | 3 |
| `min_delta` / `max_delta` | 各 12 字符左对齐 | 5 |
| `std_dev` | 12 字符左对齐 | 7 |
| `window` | 6 字符左对齐（行尾补白保留） | 整数 |

这五列都是**先四舍五入到该列的位数，再按最短表示打印**（`str(round(value, n))`），不是固定小数位：
`30.0`、`9.738`、`0.0318`、`0.03531`（5 位照打）、`0.105`（不是 `0.10500`）、`0.0004216`。
四舍五入让两次运行的同一列可比，去零让一列不声称它没有的精度。

`window` 列之后接 `  ` + 说明（`no new message`、`no new message (waiting for … to appear)`、
`stream resumed after …`、`warming up`），列不动。表里的 `min_delta`/`max_delta`/`std_dev` 都是**到达间隔的秒数**
（不是速率，§2.1.1）。单 topic 形态不变：`average rate` 3 位、`min`/`max` 3 位 + `s`、
`std dev` 5 位 + `s`、`window` 整数（固定位数，不去零），第二行以 `\t` 开头。

### 4.2 JSON

`--json` 时**一个命令一个 JSON 对象**（两个流式命令例外：`echo` 每帧一行、`hz` 每 block 每 topic 一行，
都是 NDJSON，便于 `jq -c` 流式处理）：

| 命令 | 形状 |
| --- | --- |
| `topic list` | `{"topics":[{"name","type_name","schema","publishers","subscribers"}...]}` |
| `topic info` | `{"name","type_name","schema","publishers","subscribers","qos":null,"endpoints":[{"guid","is_publisher","type_name","schema"}...]}` |
| `topic echo` | 解码：`{"topic","type_name","schema","seq","stamp","arrived"?,"message"}`；`--raw`：`{...,"bytes","hex"}` |
| `topic echo --field` | 该值的 JSON |
| `topic hz` | **NDJSON**：每 block 每 topic 一个对象 `{"topic","type_name","samples","window","interval_ms","rate_hz","min_rate_hz","max_rate_hz","mean_interval_ms","min_interval_ms","max_interval_ms","std_dev_s","status"}`；`window` 是样本窗口**上限**（配置）、`interval_ms` 是打印节拍、`samples` 是窗口里的**间隔数**（就是人类可读表格的 `window` 列），`min_interval_ms`/`max_interval_ms`/`mean_interval_ms` 是间隔（毫秒）而 `std_dev_s` 是间隔的总体标准差（秒），`min_rate_hz`/`max_rate_hz` 是表里不出现的那两个速率（`1/max(interval)`/`1/min(interval)`）；`status` 是 `ok` / `no_new_message` / `restarted` / `warming_up`（`--count` 限制 block 数，§2.1.1） |
| `node list` | `{"nodes":[{"name","pid","host","endpoints","backend","domain"}...]}` |
| `node info` | `{"name","pid","host","backend","domain","endpoints":[{"topic","type_name","is_publisher"}...]}` |
| `node kill` | `{"name","pid","host","signal":"SIGTERM","sent":true}` |

**`qos` 恒为 `null`**：DDS 图不暴露远端端点 QoS，工具不编造（§7）。
字段名与 text 输出一一对应，测试同时覆盖两种（§6.3）。

### 4.3 stdout 与 stderr 的分工

- **stdout 只放记录**（表 / `name: value` / YAML / JSON）；
- **stderr 放诊断**（用法提示、错误、注册表缺失说明、单帧解码失败）。

工具启动时（`main()` 第一件事）调用 `toolkit.adopt_reporting_stdout()`：它`dup` 出真正的 stdout 私有句柄，
再把 **fd 1 指向 fd 2**，并把这个私有句柄交给 `sys.stdout`。于是任何写 fd 1 的第三方库
（Fast DDS 的 `std::cout` 日志，例如 "`/dev/shm` 受限" 的 SHM 警告）都被挡到 stderr 上，
`astra topic list --json | jq` 与 `echo` 的 YAML 不会被一行 vendor 日志打断；而调用者的重定向
（`> file`）依旧落在私有句柄上，记录不会丢。C++ 版的 `AdoptReportingStdout()` 是同一件事。

### 4.4 解码器（`astra_rclpy.codec`）与分层

解码器不再属于本模块：它是 `astra_rclpy.codec`（`docs/design/astra_rclpy.md` §6），`echo` 只是它的调用方
（`codec.decode_payload(payload, type_name, registry.resolve)`）。

按 `docs/08-type-model.md` §5 的规则解 XCDR1：

| 构造 | 规则 |
| --- | --- |
| @final / @appendable | 紧排，成员按**声明顺序**，每个成员按自然对齐补齐 |
| 标量 | 小端定宽（bool 1 字节，int32/float32 4 字节，int64/float64 8 字节…） |
| string | 4 字节长度（**含**结尾 NUL）+ UTF-8 字节 |
| sequence | 4 字节元素个数 + 紧排元素；`bound >= 0` 时超过上界即报错 |
| array | 无长度前缀，`bound` 个元素 |
| enum | 按 `underlying`（默认 int32）编码，输出整数 |
| struct | 递归进它的 schema |
| @optional | 12 字节参数头（`0x00087f01` + member id + 字节长度）+ 载荷；长度 0 = 缺失（输出 `null`），载荷在自己的窗口里解码（对齐从载荷起点算） |

**明确不支持并报错**（不输出猜测值）：`map`、`union`、`@mutable`（EMHEADER + 长度前缀不在本期），
以及 registry 里出现的未知 kind。样本被截断、字符串不是 NUL 结尾、optional 头不是扩展形式、
member id 与 schema 不符、元素个数放不进剩余字节——都是 `DecodeError`。

层与依赖（**工具自己不再有绑定层**）：

```text
astra_cli.py                    分派：`astra topic ...` / `astra node ...`、`--help`、规划中的分组、`__complete`
        |            \
        |          complete.py   `__complete`：解析器树 → 候选；argcomplete 钩子的入口
        |            |
        |          completers.py 动态候选：topic 名（图）/ node 名（心跳），带预算、静默失败
        v
topic_cli.py                    话题分组：list/info/type/echo/hz 的参数、退出码、输出排版
node_cli.py                     节点分组：list/info/kill
        |          \
        |        toolkit.py      工具专用：等待、格式化、hex/stamp、身份校验、心跳（走 codec 解码）
        v
yamlprint.py                     YAML 渲染（本包最后一个纯工具件）
        |
astra_rclpy                     Context / Node / 图查询 / registry / codec（另一个包）
        |
astra_rcl                        C ABI
        |
astra_rmw  →  astra_rmw_cyclonedds_cpp / astra_rmw_fastrtps_cpp  →  DDS 实现
```

| 文件 | 职责 | 依赖 |
| --- | --- | --- |
| `python/astra_tools/yamlprint.py` | 解码结果的 YAML 渲染 | 标准库 |
| `python/astra_tools/toolkit.py` | 工具专用：图等待、表格/hex/stamp 格式化、心跳解析 | astra_rclpy 的 Node（只调它的方法）、标准库 |
| `python/astra_tools/astra_cli.py` | 唯一入口：分组分派、`--help`、规划中的四个分组名 | 两个分组模块、标准库 |
| `python/astra_tools/topic_cli.py` / `node_cli.py` | 两个分组的子命令 | 上面两个 + astra_rclpy |
| `python/astra_tools/completers.py` | 动态候选：topic 名（图查询）与 node 名（心跳），250 ms 预算、失败静默空 | astra_rclpy + toolkit + 标准库 |
| `python/astra_tools/complete.py` | `astra __complete`：把解析器树读回成候选（静态部分）并调用位置的 completer；argcomplete 的入口 | argparse + 标准库 + completers |

三条规则，都由用例守着：

1. **没有任何 C 层绑定**：`import ctypes` / `CDLL` 一个都不能有（CTest `astra_tools.static_no_c_abi_binding`
   扫全模块）；`astra_tools/{rcl,registry,decoder}.py` 已删除，等价实现只在 `astra_rclpy` 里存在一份。
2. **Context 来自 `astra_rclpy`**：命令的第一件事是 `astra_rclpy.Context(...)`（CTest `astra_tools.python_layering`
   把 Context 换成记录器跑一条命令，绑定自己开域的话用例立刻失败）。
3. **错误类型也来自 astra_rclpy**：`RclError` / `RegistryError` / `CodecError`，工具只决定把它们翻译成哪一行
   stderr 与哪个退出码。

`toolkit.py` 不 import `astra_rclpy`：它拿到的都是调用方传进来的 Node，只调方法名——这让“工具专用”的部分
即使换了绑定层也不用改，也让 CTest 的替身（`python_layering` 的记录器）足够小。

**安装布局**：包本体在 `${CMAKE_INSTALL_DATADIR}/astra/python/astra_tools/`，
两个入口是 `${CMAKE_INSTALL_BINDIR}/` 下的 shim（`#!/usr/bin/env python3` + `sys.path.insert`），
不用 pip、不建虚拟环境。构建树里另生成一份指向源码目录的 shim，供 CTest 直接用。

## 5. 退出码

| 码 | 含义 | 典型场景 |
| --- | --- | --- |
| 0 | 成功（含"空结果"） | `list` 在空域；`echo --count 1` 打满 1 帧；`hz --count 3` 打满 3 个 block（静默 topic 的 `no new message` 与"图里还没有"的等待行也各算一个 block）；`hz` 被 Ctrl-C 打断（最后一个 block 照样打出来）；`kill --yes` 成功发信号 |
| 1 | 运行时失败 | 后端加载失败、图查询被后端拒绝、目标 topic/节点不存在、注册表里没有该类型、跨主机/无权限/pid 非法、`hz` 显式给了 `--timeout-ms` 却一帧没收到、`kill(2)` 失败 |
| 2 | 用法错误 | 见 §2.4；也包括 `kill` 没给 `--yes` |

约定：**"域里没有"不是错误**（`list` → 0 + 空表），**"你要的那个不存在"是错误**（`info/echo/hz/kill` → 1 + 说明）。
所有失败都在 stderr 上留一行 `astra topic: ...` / `astra node: ...` / `astra daemon: ...`。

`astra daemon` 沿用同一套约定：`status`（"在跑 / 没在跑"都是回答，机器读 `--json` 里的 `running`）
与 `stop`（没在跑也是回答）恒退 0；`start` 等不到 daemon 应答退 1，并把日志路径打在 stderr 上。
daemon 的降级**不改变调用者的退码**：daemon 不可用时命令走直连，退码与直连路径一模一样（§3.8.4）。

## 6. 测试

### 6.1 为什么是进程级测试

工具的全部契约都在进程边界上：它是否复用同一个 participant、能否看到**别的进程**、
没有目标时会不会挂死、`kill` 是否真的让对端退出。这些用进程内单测都测不出来，
所以 CLI 用例全部 **fork + exec 真实的 shim**，读 stdout/stderr 与退出码判结果。

框架是**标准库 unittest**（`python3 -m unittest discover`）：不新增第三方依赖。

### 6.2 fixture 进程

| fixture | 作用 |
| --- | --- |
| `python/tests/publish_fixture.py` | 用 `astra_rclpy.rcl` 的字节级写者按固定频率发一份固定 payload（XCDR1 字节），打一行 `ready pid=...` 后开始发；SIGTERM 正常退出 |
| `test/codec_fixture.cc` | 用 `TypeSupport<T>::Serialize/Deserialize` 产出一份真实 XCDR1 payload + C++ 侧解出的期望值（`payload.bin` + `expected.json`） |
| `test/fixture.cc` + `test/idl/tools_test.idl` | 一个**会 spin** 的 rclcpp 节点：发 IDL 类型 `astra::fixture::Chatter`（`astra_generate_idl_types` 生成，S6 之前是 protobuf 的 `astra.fixture.Chatter`）、有 1 个写者 1 个读者、心跳 1 Hz（`node list/info/kill` 与 `--raw` 用例用它） |
| `test/registry/astra_tools_test/` | 类型注册表夹具：**是 `idl_msgs_gen` 对 `test/idl/tools_codec.idl` 的输出**（`types/index.json` + `types/tools_codec/*.json`），不是手写副本，所以加载器面对的就是生成器的真实格式 |

测试把 `test/registry/astra_tools_test/` 装进一个临时前缀（`<tmp>/share/astra/types/astra_tools_test/`）再跑，
不依赖机器上装了什么——正是 §3.7 的按包布局。

node 用例还要第二个根：心跳类型是 `astra_rclcpp` 的包（`share/astra/types/astra_rclcpp/`），
用例把它和夹具根一起放进 `ASTRA_TYPE_REGISTRY_DIR`（`:` 分隔），覆盖的正是"两个消息包共存"这件事；
`astra_tools.python_cli` 里还有一条断言直接读这个注册表，验证 node 半边用的字段名就是生成器为
`idl/graph.idl` 写下的那一份。

### 6.3 CTest 清单

| CTest | 覆盖 |
| --- | --- |
| `astra_tools.static_no_c_abi_binding` | **静态分层**：扫全模块，出现任何指向 C 层的直接绑定即失败（§4.4 规则 1） |
| `astra_tools.python_layering` | **动态分层**：把 `astra_rclpy.Context` 换成记录器跑 `astra topic list`，命令必须从 astra_rclpy 造 Context；`astra_tools.rcl/registry/decoder` 必须已经不在（§4.4 规则 2） |
| `astra_tools.python_command_line` | 入口本身：`astra --help` 列出 README 的分组与子命令、`--help` 由分组自己的解析器给出、规划中的四个分组退码 2、未知分组/未知子命令/选项位置错都是退码 2（不需要域，窄构建也跑） |
| `astra_tools.python_yaml` | YAML 渲染：嵌套、序列、引号、null、空容器 |
| `astra_tools.python_codec_consistency` | **防漂移**：同一 payload，`astra_rclpy.codec` 与 C++ `TypeSupport<T>::Deserialize` 的字段值必须相同 |
| `astra_tools.python_cli` | `list/info/type/echo(--raw/--field/--json)/hz`（`hz` 与 `type` 都是多 topic；`hz` 覆盖两种形态——单 topic 的 `subscribed to [...]` 只出现一次且 `--count 3` 恰好 3 个两行的 block、`min`/`max` 落在 50 ms 附近的真实间隔上、多 topic 的表格带表头与 `=` 分隔线且 `window` 列随窗口增长、`--window 0/-5/abc` 退 2、2 Hz topic 的间隔稳定在 0.5 s）、NDJSON 每 block 每 topic 一个对象含 `status`/`window`/`interval_ms`/`std_dev_s`、无 `--timeout-ms` 时 SIGINT 退码 0 且无 traceback、**被 SIGINT 打断时最后一个 block 仍打出来**、静默 topic 与"图里还没有"的 `no new message` 行、"先起 hz 后起发布者"会自动开始测量、topic 静默后仍保留上次统计、显式 `--timeout-ms` 无数据退 1）、`node list/info/kill`（真进程 + 真 SIGTERM）、端点类型名与心跳注册表文档的一致性、注册表缺失、未知 topic/节点、用法错误 |
| `astra_tools.python_hz_resume` | **断流复位**（§2.1.1）：1 Hz 夹具先跑 5 s、静默 4 s、再跑，默认阈值下健康段的每一行都是 0.9~1.1（1 Hz 的周期正好等于 1 s 的下限，误判会在这里露出来）、`no new message` 行仍在、复位行只有一行且 `status=restarted`、恢复后每一行（含 `warming_up`）都是 0.9~1.1 而不是 0.00；`--gap-reset-ms 0` 的同一中断下速率掉到 0.8 以下（对照组：证明复位改变了结果）；20 Hz 的 200 ms 停顿不触发复位且保持 19~21；`--window 50` 的健康 20 Hz 仍是 19~21；`--gap-reset-ms 1500` 与自适应阈值对同一次 2 Hz 中断给出相反结论（1500 复位，自适应 3 s 不复位），证明显式阈值真的覆盖了自适应 |
| `astra_tools.python_hz_output` | **两种形态逐字符**（§2.1.1/§4.1；不需要域）：单 topic 的 `subscribed to [...]` + 两行一组、多 topic 的"重复表头 + 79 个 `=` + 每个 topic 一行 + 行尾补白 + block 之间一空行"，两段参考输出（10 Hz 双 topic 的两个 block、单 topic 的两个 block）作为**字面量**逐字符比较；长 topic 名让整列变宽、表头的数字列跟着右移（分隔线长度 = 行宽）；表里的 min/max/std_dev 是**间隔秒数**（`[0.1, 0.2, 0.3]` → `5.000 / 0.1000 / 0.3000 / 0.0816497`），`window` 是间隔数且被 `--window` 封顶；静默 block 在单 topic 形态是**单独一行**、在多 topic 形态是**行尾附注**且数字不动；复位/升温的注在单 topic 形态是数字下面一行 |
| `astra_tools.python_completion` | 补全：静态候选（分组/子命令/选项、前缀过滤、`--domain-id` 缺值不出候选）、动态候选（夹具发布者的 topic 出现在 `topic echo <TAB>` 的答案里）、空域 Tab 不等待（冷启动含开域 <1 s）且退 0、bundled `astra.bash` 在真 bash（`--norc -i`）里填 `COMPREPLY`、argcomplete 路径（装了才跑，否则跳过） |
| `astra_tools.python_daemon` | **daemon**（§3.8）：`start/status/stop` 一轮的真实输出与退出码、socket 0600 且目录 0700、`start` 幂等、没 daemon 时 `stop` 也是一句回答、命令自动拉起（第一次直连 + 之后毫秒级）、协议八条 op、坏请求不打死服务、SIGKILL 后的死 socket 被下一条命令替换、**温补全 10 次与 `topic list` 10 次各 ≤400 ms**（宽松上限抗 CI 抖动，真实值写在断言信息里）、**node 补全 5/5 命中**、daemon 不把自己列进节点表、**daemon 与 `--no-daemon` 两条路径逐项相等**（topic 列表/计数/端点/类型/节点）、`--no-daemon` 不拉起任何进程；**5 个 start 并发只有 1 个 daemon 进程**（按 `/proc` 的 cmdline 数，全部退码 0）、**陈旧 socket 文件（有文件、无进程）被删掉后重试一次即恢复**、**起不来的 start 报错带日志路径与最后 10 行** |
| `astra_tools.installed_prefix` | **安装后可用**：`cmake --install` 到构建目录下的临时前缀，只设 `PATH`/`PYTHONPATH`/`LD_LIBRARY_PATH` 指向它，跑装好的 `bin/astra topic list`（空域也退码 0）；同时断言 bindir 只有 `astra`，旧的 `astra-topic`/`astra-node` 不在 |

解码器与注册表的单测跟着实现搬到了 `astra_rclpy`（`astra_rclpy.python_codec` / `python_registry`），
本模块不再重复测一遍别人的实现；`python_layering` 与 `static_no_c_abi_binding` 不需要后端，
窄构建（没有 Fast DDS）里照样注册、照样跑。

**domain 分配**（现行：见"测试用的 DDS domain 分配"表）：`131`/`132`/`133` 是 CLI（codec、node、
kill），`134`/`135`/`136` 是补全（发布者、空域、节点预算），`137`/`138`/`139`/`140` 是 daemon
（温查询、空域与协议、生命周期、**并发拉起**），`141` 是断流复位（`python_hz_resume`），
每个用例类一个 domain，`ctest -j` 并发不互相污染。

daemon 那四个 domain 是**独占**的：`astra_tools.python_daemon` 里有"两条路径逐项相等"的对照用例，
同域里还有别的进程发 topic 就会让它变成假失败；`140` 更严——它数"这个 socket 有几个 daemon 进程"，
同域里别人的 daemon 会被数进去。`71`/`72` 与 `astra_rmw_cyclonedds_cpp` 的
`test_plugin_load` 同域（那几个用例只断言"包含"，不要求相等，所以不冲突）；`79` 归
`astra_rmw_cyclonedds_cpp` 的 `test_discovery_semantics`——挑 domain 时先看这两个文件。

**运行目录**：会碰到 daemon 的用例由 CTest 把 `XDG_RUNTIME_DIR` 指到
`<build>/astra_tools/test-runtime`（§3.8.1 的 socket 就在它下面），所以测试既不要求用户的运行目录可写，
也不在用户的运行目录里留文件；每个用例文件开始（`setUpModule`）先清掉**自己 domain** 上"上一轮残留的
夹具进程"，结束（`tearDownModule`）时停掉自己 domain 的 daemon **并等进程真的消失**（`daemon stop`
等到 /proc 里没有那个 pid，不是"kill 完立刻断言"）——常驻进程按设计不会自己退，而一个没退干净的
fixture 会在下一轮变成"同一 topic 两个 publisher"的假失败（§6.1）。

运行：

```shell
cmake -S . -B build-tools -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DASTRA_ONLY="astra_cyclonedds;astra_fastdds;astra_rcutils;astra_rcpputils;astra_logging;\
astra_clock;astra_idl;astra_typesupport;astra_rmw;astra_rmw_fastrtps_cpp;astra_rcl;astra_rclcpp;astra_tools"
cmake --build build-tools
ctest --test-dir build-tools -R '^astra_tools\.' --output-on-failure
```

## 7. 限制

1. **QoS 摘要拿不到**：DDS 的 builtin 视图没有远端端点的 QoS。`topic info` 打印
   `unavailable (the discovery graph reports no remote endpoint QoS)`，JSON 里是 `"qos": null`——
   宁可空着，也不猜。
2. **后端要一致**：工具与节点应该用同一个 `--backend`。实测 Cyclone 工具能看到 Fast DDS 节点的
   topic 级图，但收不到它的样本（两个 RTPS 实现的用户数据互通不是本模块的契约）。
3. **只能 echo "图上有身份"的 topic**：需要 32 位 schema hash 才能建读者；
   对端没写 USER_DATA 时给出明确错误（§3.6）。
4. **解码依赖已安装的类型注册表**：类型不在注册表里就是错误（§3.7），错误的回路是 `--raw`，
   不是"大概解一下"。`--typesupport-lib` 已随 C++ 版一起退场（D18 之后类型来自注册表，不再 dlopen 用户库）。
5. **解码器只覆盖 docs/08 §5 的最小集**：`map`/`union`/`@mutable` 明确报错（§4.4）。
6. **名字唯一性由心跳决定**：去重键是 `(名字, pid)`。两个同 domain、同名字、同 pid 的进程不存在，
   但两个同名字不同 pid 的节点会各占一行——工具不做"谁更新"的仲裁。
7. **kill 只有 SIGTERM**：不发 SIGKILL、不确认退出、不支持批量。跨主机、pid 非法、无权限都拒绝。
8. **单 domain**：一条命令只看一个 domain；没有 `--all-domains`。
9. **运行期需要 python3**：安装不建虚拟环境，shim 用 `#!/usr/bin/env python3`；只用到标准库。
10. **心跳类型必须装在注册表里**：`astra node` 解 `/astra/discovery_info` 依赖 `astra.graph.msg` 这个
    IDL 类型的注册表（`astra_rclcpp` 装到 `share/astra/types/astra_rclcpp/`）。没有它时是退出码 1 +
    说明（不是空清单），`echo` 里那条"找不到类型就报错、回退只有 `--raw`"的规则同样适用（§3.2/§3.7）。
11. **补全的 node 名只有 daemon 在跑时才稳**：daemon 常驻收心跳，所以 5/5 命中（§3.8.3）；
    没有 daemon（`--no-daemon`、或它还没起来）时，心跳 1 Hz、默认预算 250 ms，没到达心跳的节点就没有候选，
    再按一次 Tab 才补上；`ASTRA_COMPLETE_BUDGET_MS`（上限 5000 ms）可以按需放宽（§2.5）。
    默认值刻意保持"按 Tab 不卡住终端"，而不是"node 名一次就中"。
12. **补全脚本只有 bash**：`share/astra/completion/astra.bash` 用 `mapfile`（bash 4+）；zsh 走可选的
    argcomplete 路径，`sh`/dash 没有可编程补全。
13. **daemon 一个 `(domain, backend)` 一个**：换 domain 或换 backend 就是另一个 daemon、另一个 socket
    （§3.8.1）。没有"一个 daemon 服务所有域"，也没有 ROS 2 那种 `--slave`/多用户共享的 daemon——
    本机单用户是唯一场景。
14. **daemon 的环境在拉起时定下**：它继承"第一个拉起它的那条命令"的环境（`ASTRA_TYPE_REGISTRY_DIR`、
    `ASTRA_RMW_LIBRARY_DIR` 等）。之后再改这些变量不会影响已在跑的 daemon；
    换环境（例如换注册表）用 `astra daemon stop` 再让下一条命令拉起。
15. **daemon 不转发流**：`topic echo` / `hz` 一律在调用进程里建订阅（§3.8.4），所以它们享受不到
    daemon 的加速；这是有意的——"把流搬过 socket"是另一个产品，不是省 0.3 s。
16. **daemon 不会自己退**：没有空闲超时（ROS 2 有 `--spin-time` 之类的参数，astra 没有）。
    停止是 `astra daemon stop`（`docs/06-install-layout.md` §5.2）。

## 8. 与 ROS 2 `ros2` 命令的对应关系

| astra | ROS 2 | 差异 |
| --- | --- | --- |
| `astra topic list` | `ros2 topic list` | astra 多一列类型与 pub/sub 计数；ROS 2 默认只列名字（`-t` 才带类型） |
| `astra topic list --verbose` | `ros2 topic list -t`（无 schema 列） | schema 是本栈特有的业务类型身份 |
| `astra topic info <t>` | `ros2 topic info -v` | astra 不给 QoS（§7.1），ROS 2 给 |
| `astra topic type <t>...` | `ros2 topic type <t>`（`-t` 也能带名字） | 同一份图查询，astra 一次问多个 topic，一行一个类型名 |
| `astra topic echo <t>` | `ros2 topic echo <t>` | 都默认打解码后的 YAML；astra 的类型来自安装的类型注册表，找不到就报错（ROS 2 是"消息包没装"） |
| `astra topic echo <t> --raw` | `ros2 topic echo --raw` | 都打原始字节；astra 额外给信封字段（seq/stamp/bytes） |
| `astra topic echo <t> --field X` | `ros2 topic echo --field X` | 同语义；astra 支持 `a.b.0.c` 形式的点号+下标路径 |
| `astra topic hz <t>...` | `ros2 topic hz <t>` | 两者都是持续刷新、Ctrl-C 退出、没有数据时不退出，窗口都是"最近 N 个到达间隔"；**输出形态与统计量相同**（单 topic 两行一组 / 多 topic 每个 block 重复表头的表格；rate + min_delta/max_delta + std_dev + window）；astra 多出 `--count`、`--json`（NDJSON，含 `std_dev_s`）、`--interval-ms` 打印节拍、无数据也照样打的 `no new message`、Ctrl-C 前打最后一个 block，以及断流后**显式复位**（`--gap-reset-ms`）——ROS 2 靠大窗口稀释且中断期不打印（逐条差异见 §2.1.1） |
| `astra node list` | `ros2 node list` | astra 多 pid/host/端点数 |
| `astra node info <n>` | `ros2 node info <n>` | astra 只列端点（topic+类型+pub/sub）；ROS 2 还列服务/动作/参数 |
| `astra node kill <n> --yes` | **无对应**（`ros2 node kill` 不存在） | ROS 2 里靠 `kill <pid>`；astra 工具直接按节点名解析出 pid 再发信号，只对本机 |
| （无） | `ros2 topic pub` / `ros2 service call` | 本轮不交付：解码器只解不编 |
| `astra daemon start` / `stop` / `status` | `ros2 daemon start` / `stop` / `status` | 同形；astra 多了 `--domain-id`/`--backend`（一个域一个 daemon，§3.8.1）与 `--cache-ms`，没有 ROS 2 的 `--slave` 与跨用户共享；见 §7.13 |
| daemon 由命令按需拉起（§3.8.4） | `ros2cli` 在 `use_daemon` 为真时按需拉起 `ros2daemon` | 同一做法：先连、连不上就用直连回答并顺手拉起，**不阻塞**当前这次调用 |
| `--no-daemon` | `ros2 --no-daemon` | 同义：强制直连（astra 还接受 `ASTRA_NO_DAEMON=1`） |
| daemon 的 socket | `ros2daemon` 的本地 socket | 都只在本机；astra 的路径带 domain 与 backend，权限 0600/0700（§3.8.6） |
| daemon 的节点表 | `ros2 daemon` 的节点缓存 | astra 的心跳是自己的 `/astra/discovery_info`，TTL 5 s（§3.8.3）；ROS 2 从 `ros_discovery_info` 取 |

数据来源上的对应（D19）：

| 信息 | ROS 2 | astra |
| --- | --- | --- |
| topic / 类型 / 端点计数 | `rmw_get_topic_names_and_types` 等（DDS builtin） | 同左，`astra_rcl` 的图查询 ABI |
| 节点名 / pid / host | `ros_discovery_info` | `/astra/discovery_info`（`astra.graph.msg.NodeState`） |
| 消息字段布局 | rosidl introspection typesupport | 安装的类型注册表（`share/astra/types/`，docs/09） |
| 一个 participant | 同一 `rclpy` context 复用 participant | 同一 `astra_rcl` context（§3.3） |

## 测试用的 DDS domain 分配（约定）

domain 是 CTest 之间的**共享资源**：两个用例用同一个 domain 会互相看见对方的 topic/节点，
导致"结果多了一条"或"匹配到不该匹配的对端"这类假失败（实测撞过：`astra_rmw_cyclonedds_cpp/plugin_load` 用 71/72、
`dds_round_trip` 用 78，与 `astra_tools` 的 CLI/补全用例同域）。

| 范围 | 归属 |
|---|---|
| 2–10 | 早期模块的端到端用例（`astra_rcl`、`astra_rclcpp`、`examples`） |
| 41–53 | `astra_tools` 早期的 CLI 用例（历史，已并入下表） |
| 60–79 | `astra_rmw*` 后端契约 / 互通 / 跨进程用例 |
| 131–141 | **`astra_tools` 专用块**（CLI 131–133、补全 134–136、daemon 137–140、断流复位 141） |

规则：**新增用例先查这张表**，取一个没人用的号；domain ≥187 会落到临时端口区间（`7400+250*domain`），
在容器/受限网络里可能 bind 失败（docs/03 D15），不要用。

另外：**同一时刻只跑一棵构建树的 ctest**。两个 `ctest` 进程会共用上表这些域，于是彼此看见对方的发布者/节点，
表现为 `PUBLISHER COUNT` 变 2、节点 PID 对不上、`hz` 行退化成 `no new message (waiting for …)`。
那种"红"不是缺陷，也不该用重跑掩盖：确认 `pgrep -f "ctest --test-dir"` 为空后再判读结果。