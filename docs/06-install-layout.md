# 安装布局与 vendored DDS（/opt/astra）

## 1. 安装前缀：/opt/astra（ROS 风格）

```text
/opt/astra/
├── bin/                          # astra, idl_msgs_gen, idlc(fast/cyclone 各自的工具)
├── include/
│   ├── astra/<模块>/…            # Astra 公开头
│   └── dds/…、fastdds/…          # vendored DDS 的头
├── lib/                          # libastra_*.so, libddsc.so*, libfastrtps.so*
├── setup.sh                      # 环境脚本，见第 5 节（POSIX sh）
├── setup.bash                    # bash 入口，并 source 下面的补全脚本
├── setup.zsh                     # zsh 入口
└── share/astra/
    ├── cmake/                    # astraConfig.cmake / astraTargets.cmake 等
    └── completion/astra.bash     # bin/astra 的 bash 补全（第 5.1 节）
```

CMake 默认前缀就是 `/opt/astra`（`CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT` 时强制设置，命令行 `-DCMAKE_INSTALL_PREFIX=` 仍可覆盖）。
CMake 包文件放在 `share/astra/cmake`（ROS 的约定），因此：

```bash
export CMAKE_PREFIX_PATH=/opt/astra:$CMAKE_PREFIX_PATH
```

一条路径就能解析 `find_package(astra)` / `find_package(cyclone_dds)` / `find_package(fast_dds)`。
安装后的前缀自带 `setup.bash`，它会把这一条连同 PATH / PYTHONPATH / LD_LIBRARY_PATH 一起设好（第 5 节）。

构建机上的 `/opt` 通常不可写（无 sudo），本地验证用 DESTDIR 或临时前缀：

```bash
cmake -S . -B build -G Ninja -DCMAKE_INSTALL_PREFIX=/tmp/astra-root/opt/astra
```

打 deb 时由脚本用 `DESTDIR` 暂存，包内路径仍是 `/opt/astra/...`，不需要构建机有写权限。

## 2. 两个 vendored DDS 模块

| 模块 | 内容 | 对外的 CMake 包名 |
|---|---|---|
| `astra_cyclonedds` | `third_party/cyclonedds`（上游 tag 11.0.1） | `find_package(cyclone_dds REQUIRED)` |
| `astra_fastdds` | `third_party/fastdds`（上游 tag v2.14.7）+ 依赖 | `find_package(fast_dds REQUIRED)` |

**为什么 vendor**：两个 DDS 栈是本栈的一部分，需要跟着 Astra 一起版本化、一起出包；上游的 CMake 包名
（`CycloneDDS` / `fastrtps`）也统一改成了 `cyclone_dds` / `fast_dds`，避免使用者的 CMakeLists 里出现两套命名风格。

**怎么构建**：上游 CMake 项目不能当子目录（它们的 `install(EXPORT)` 假设自己是顶层工程），
所以每个模块用**嵌套 CMake 工程 + ExternalProject_Add** 在构建期编译并安装到 build-tree 的 stage 目录，
再用 INTERFACE 目标把 stage 暴露给本树消费者，安装时把整个 stage 目录收进 Astra 前缀
（`install(DIRECTORY ${stage}/ DESTINATION . COMPONENT <模块>)`），因此打包仍然是"一个模块一个 deb"。

**本树内 vs 安装后**：

| 场景 | 用法 |
|---|---|
| 在 Astra 树内构建（超级构建） | 模块提供 INTERFACE 目标（如 `cyclone_dds::cyclone_dds`），后端直接链接，无需 find_package |
| 外部消费者 / 安装后 | `find_package(cyclone_dds REQUIRED)`、`find_package(fast_dds REQUIRED)`，由生成的 config 转发到上游包 |

## 3. 升级 vendored 版本

```bash
cd astra_cyclonedds/third_party
rm -rf cyclonedds
git clone --depth 1 --branch <新 tag> https://github.com/eclipse-cyclonedds/cyclonedds.git
rm -rf cyclonedds/.git
```

然后在 `docs/design/astra_cyclonedds.md` 记录版本、许可证与选择该版本的理由；Fast DDS 同理（目录 `astra_fastdds/third_party/fastdds`）。

## 4. 与 ROS 的关系

**没有关系**。`/opt/astra` 是 Astra 自己的前缀；这套代码不 include 任何 ROS 头、不 find_package 任何 ROS 包。
此前出现过的 ROS 安装前缀（`/opt` 下的那份 ROS 发行版）只是**这台机器上 Fast DDS 恰好由 ROS 的 deb 提供**，vendored 之后连这个巧合也不需要了。

## 5. 安装之后：source 一次就能用

安装好的前缀自带三个脚本，`<prefix>` 就是 `CMAKE_INSTALL_PREFIX`（默认 `/opt/astra`）：

```bash
source <prefix>/setup.bash     # bash
source <prefix>/setup.zsh      # zsh
. <prefix>/setup.sh            # POSIX sh：dash 没有 source 内建，用点号
```

之后 `astra`、`python3 -c "import astra_rclpy"`、`find_package(astra)` 都可用，不用再手写那三行 export：

| 变量 | 值 |
|---|---|
| `PATH` | `<prefix>/bin` 前置 |
| `LD_LIBRARY_PATH` | `<prefix>/lib` 前置（库带 `$ORIGIN` RPATH，但 Python 的 `ctypes` 与第三方消费方仍看它） |
| `PYTHONPATH` | `<prefix>/share/astra/python` 前置（`astra_rclpy` 与 `astra_tools` 都在这个目录下） |
| `CMAKE_PREFIX_PATH` | `<prefix>` 前置（`find_package(astra)` 靠它解析） |
| `ASTRA_INSTALL_PREFIX` | `<prefix>`（ROS 2 里对应 `AMENT_PREFIX_PATH`，供脚本判断） |

`setup.sh` 是真正的逻辑，只设环境变量；`setup.bash` / `setup.zsh` 用 `BASH_SOURCE` / zsh 的 `%N` 定位自身，
再 `.` 同目录的 `setup.sh`（ROS 2 的 setup.bash / setup.sh 就是这种分工）。由此保证：

- **幂等**：重复 source 不产生重复条目——先把变量里已有的同一个条目全部剔除，再前置；
- **不依赖 cwd**：从任意目录 source 都对；
- **对未定义变量健壮**：`env -i bash -c "…"` 与 `set -u` 下都不报错；
- **安静**：默认不打印任何东西；设了 `ASTRA_TRACE_SETUP_FILES` 才打印一行 `# . "<prefix>/setup.sh"`。

脚本里的前缀由 `configure_file()` 在配置期替换，所以按 `docs/05-packaging.md` 用 `DESTDIR` 暂存时，
写进包里的仍是 `/opt/astra`，不是构建期的暂存路径。三个文件属于**元包 `astra`**（`COMPONENT astra`），
`dpkg -i astra-*.deb` 之后 `/opt/astra/setup.bash` 就存在。

CTest `astra.installed_setup` 把这些真跑一遍：把树装进构建目录下的临时前缀，再在 `env -i` 的空环境里
source 它，检查命令、Python 包、`find_package(astra)`、幂等、POSIX sh 与 `set -u`。

### 5.1 补全（bash）

前缀里还有一个文件：`<prefix>/share/astra/completion/astra.bash`（`astra_tools` 组件）。`setup.bash`
在 bash 下**自动 source** 它，所以 `source <prefix>/setup.bash` 之后直接就能按 Tab，不需要改 `.bashrc`：

| 位置 | 补什么 |
| --- | --- |
| `astra <TAB>` | 分组名（`topic`、`node`、规划中的四个） |
| `astra topic <TAB>` / `astra node <TAB>` | 该组的子命令 |
| `astra topic info/type/echo/hz <TAB>` | **域里当前存在的 topic 名**（实时图查询） |
| `astra node info/kill <TAB>` | **当前存在的节点名**（`/astra/discovery_info` 心跳） |
| 当前词以 `-` 开头 | 该位置可用的选项 |

分工和 ROS 2 的"程序自己答、shell 只搬运"一样，但候选由 astra 自己的隐藏子命令给出，不引入第三方包：

- `astra __complete <词...>` 打印候选（stdout 每行一个，退出码恒 0，诊断只走 stderr）；
- `astra.bash` 里的 `_astra_completion` 把 `COMP_WORDS`（去掉命令名）连同 `COMP_CWORD` 递过去，
  用 `mapfile`（bash 4+）读回 `COMPREPLY`，最后 `complete -F _astra_completion astra`；
- 动态查询有 **250 ms** 预算（开域、查图、关域都算）：超时、后端失败、域里没有 → 返回空，
  按 Tab 不会卡住终端，也不会打印任何东西。topic 名走图查询（毫秒级），默认预算下必中；
  node 名走 1 Hz 心跳，默认窗口常常错过一个周期——需要稳的时候设 `ASTRA_COMPLETE_BUDGET_MS`：

  ```bash
  export ASTRA_COMPLETE_BUDGET_MS=1200   # 约一个心跳周期；合法范围 (0, 5000]，非法值忽略用默认
  ```
- 动态查询优先问常驻服务（第 5.2 节）：daemon 在跑时两个 Tab 都只有几十毫秒，node 名也不再依赖
  "250 ms 里正好来个心跳"；没有 daemon 时退回上面这套直连行为，一个字都不变。
- `setup.sh` 本身不碰补全（`sh`/dash 没有可编程补全），`setup.zsh` 也不 source 它；
  zsh 见下面的可选路径。

### 5.2 常驻服务（daemon）的文件与停止方法

`astra` 会把图查询与节点表放到一个常驻进程后面（设计见 `docs/design/astra_tools.md` §3.8）：
一条命令或一个 Tab 发现没有 daemon 时**顺手拉起**一个，然后本次直接答完；下一次查询就走 daemon。
安装脚本**不**拉起它——装完不用就不该有后台进程。

它不写安装前缀，只写用户的运行目录（一个 `(domain, backend)` 一组文件）：

| 文件 | 路径 | 权限 |
| --- | --- | --- |
| socket | `${XDG_RUNTIME_DIR:-/tmp}/astra/daemon-<domain>-<backend>.sock` | 0600 |
| 目录 | `${XDG_RUNTIME_DIR:-/tmp}/astra/` | 0700 |
| 锁 | 同目录 `...sock.lock` | 0600 |
| 日志 | 同目录 `...log` | 0600 |

`XDG_RUNTIME_DIR` 没设时用 `/tmp`（与绝大多数 Linux 程序一致）；socket 名里的 backend 是解析后的名字
（不写 `--backend` 时就是 `fastrtps`）。

```bash
astra daemon status                       # pid / socket / 域 / 后端 / 缓存年龄 / 节点数
astra daemon status --json                # 同一份内容的机器可读版本
astra daemon start                        # 显式拉起并等它应答（默认域 0）
astra daemon stop                         # 停掉它，socket 随进程消失
astra daemon stop --domain-id 7 --backend fastrtps
```

- **不会自己退**：没有空闲超时，不想要了就 `astra daemon stop`（也可以直接给它 SIGTERM）。
- **socket 会被清理**：正常退出（`stop`、SIGTERM、SIGINT）时进程自己删掉 socket；
  被 `kill -9` 时文件留在原地，下一条命令发现没人应答就会删掉它并重新拉起。
- **只有本用户能连**：socket 是 0600、目录是 0700，内核在 `connect()` 就拒绝别人；
  服务端还会用 `SO_PEERCRED` 核对 uid。
- **日志**：拉起失败（例如后端装错）时看同目录那个 `.log`，`astra daemon start` 失败时也会打印它的路径。
- 卸载/清理：`astra daemon stop` 之后 `${XDG_RUNTIME_DIR:-/tmp}/astra/` 里只剩日志，可以直接删掉整个目录。

**可选路径（不是依赖）**：装了 `argcomplete` 的机器可以

```bash
eval "$(register-python-argcomplete astra)"
```

把 `astra` 注册成 argcomplete 命令（ROS 2 的 `ros2` 就是这么用的）；实现是 `astra` 里
`try/except ImportError` 的钩子，补全调用的是**同一份** completer 函数。setup 脚本**不**自动执行它：
两条注册路径同时生效会互相覆盖，而且 `argcomplete` 不是安装前缀的依赖。

## 6. 类型注册表（消息包）

解码不需要链接用户的类型：每个消息包把自己的 schema 装进前缀，一个包一个目录
（契约见 `docs/09-type-registry.md` §2）：

    <prefix>/share/astra/types/
    ├── builtin_interfaces/                # astra-builtin-interfaces.deb 的 2 个类型
    │   ├── index.json
    │   ├── Duration/builtin_interfaces_msg_Duration.json
    │   └── Time/builtin_interfaces_msg_Time.json
    ├── std_msgs/                          # astra-std-msgs.deb 的 30 个类型
    │   ├── index.json
    │   └── <消息名>/std_msgs_msg_*.json    # 一个消息一个目录
    ├── geometry_msgs/                     # astra-geometry-msgs.deb 的 33 个类型
    ├── sensor_msgs/                       # astra-sensor-msgs.deb 的 27 个类型
    ├── nav_msgs/                          # astra-nav-msgs.deb 的 8 个类型
    ├── stereo_msgs/                       # astra-stereo-msgs.deb 的 1 个类型
    ├── trajectory_msgs/                   # astra-trajectory-msgs.deb 的 4 个类型
    ├── visualization_msgs/                # astra-visualization-msgs.deb 的 12 个类型
    ├── shape_msgs/                        # astra-shape-msgs.deb 的 4 个类型
    ├── diagnostic_msgs/                   # astra-diagnostic-msgs.deb 的 3 个类型
    └── astra_examples/                    # examples 的演示类型

工具（`astra topic echo`、`astra_rclpy`）扫描 `types/*/index.json` 并**合并** `types` 映射，
所以装几个包就有几个包的 schema，互不覆盖。**公共消息包也按包安装注册表**：上面十个包与 examples
用的是同一条规则、同一个生成器调用，只是 `PACKAGE`（以及把自己写进去的 `REGISTRY_COMPONENT`）
不同（`docs/design/astra_common_interfaces.md` §6）。目录名就是 IDL 的包名，所以
`nav_msgs/index.json` 里的类型全名是 `nav_msgs::msg::*`。

同一份生成器调用还按**类型名**安装生成头，一个包只装自己那一级命名空间目录
（`INSTALL_HEADERS <package>/msg`），所以 `include/` 下的目录与上面 `types/` 下的目录一一对应：

    <prefix>/include/
    ├── builtin_interfaces/msg/*.hpp        # 2 个：duration.hpp、time.hpp
    ├── std_msgs/msg/*.hpp                  # 30 个
    ├── geometry_msgs/msg/*.hpp             # 33 个
    ├── sensor_msgs/msg/*.hpp               # 27 个
    ├── nav_msgs/msg/*.hpp                  # 8 个
    ├── stereo_msgs/msg/*.hpp               # 1 个：disparity_image.hpp
    ├── trajectory_msgs/msg/*.hpp           # 4 个
    ├── visualization_msgs/msg/*.hpp        # 12 个
    ├── shape_msgs/msg/*.hpp                # 4 个
    ├── diagnostic_msgs/msg/*.hpp           # 3 个
    └── astra/<模块>/…                      # 其余模块的公开头（§1）

文件名是 rosidl 的 snake_case（`visualization_msgs/msg/marker.hpp`、
`diagnostic_msgs/msg/diagnostic_array.hpp`），所以外部消费者只写这一条 include
就能拿到整个嵌套类型的闭包——上游包的生成头由 `Depends` 带进同一棵前缀
（`docs/05-packaging.md` §3）。

### 6.1 消息包的 Python 接口

同一个生成器调用还写一份 Python 投影，布局与 ROS 2 的 Python 消息包同形，和 `astra_rclpy` 待在
同一个被 `setup.sh` 放进 `PYTHONPATH` 的目录里（第 5 节，`/${prefix}/share/astra/python`）：

    <prefix>/share/astra/python/
    ├── astra_rclpy/                        # Python 客户端
    ├── astra_tools/                        # CLI 的 Python 部分
    ├── builtin_interfaces/
    │   ├── __init__.py                     # 空，有它才能 import
    │   └── msg/__init__.py                 # 2 个类
    ├── std_msgs/msg/__init__.py            # 30 个
    ├── geometry_msgs/msg/__init__.py       # 33 个
    ├── sensor_msgs/msg/__init__.py         # 27 个
    ├── nav_msgs/msg/__init__.py            # 8 个
    ├── stereo_msgs/msg/__init__.py         # 1 个
    ├── trajectory_msgs/msg/__init__.py     # 4 个
    ├── visualization_msgs/msg/__init__.py  # 12 个
    ├── shape_msgs/msg/__init__.py          # 4 个
    └── diagnostic_msgs/msg/__init__.py     # 3 个

```bash
$ source /opt/astra/setup.bash
$ python3 -c "from std_msgs.msg import Header; print(Header.__name__)"
Header
```

- 目录名就是 IDL 包名，文件归**声明类型的那个包**：`share/astra/python/<pkg>/` 与
  `types/<pkg>/`、`include/<pkg>/msg/` 一一对应，装在同一个 .deb 里
  （`docs/05-packaging.md` §3）。
- 类名照抄 IDL/C++（`Header`，不转 snake_case）；成员引用别的包的类型时，生成器写
  `from builtin_interfaces.msg import Time`，嵌套成员拿到的是那个包里的类而不是副本
  （`docs/design/astra_rclpy.md` §5.5）。
- 只有装了对应的 .deb 才有对应目录：没装 `astra-geometry-msgs` 时
  `from geometry_msgs.msg import Point` 就是一个普通的 `ImportError`。

