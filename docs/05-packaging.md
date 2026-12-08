# Debian 打包

一次构建产出 **每模块一个 `.deb`** 加 **一个元包 `astra`**。

## 1. 产物命名

```text
<包名>-<版本>-<时间戳>_<codename>_<架构>.deb
```

| 包 | 文件示例 |
|---|---|
| 元包 | `astra-0.1.0-20261204135633_noble_amd64.deb` |
| 子模块 | `astra-rcutils-0.1.0-20261204135633_noble_amd64.deb`（`astra_rcutils` → `astra-rcutils`） |
| 子模块 | `astra-rmw-cyclonedds-cpp-0.1.0-20261204135633_noble_amd64.deb` |

时间戳默认取构建时刻的 UTC `YYYYMMDDHHMMSS`（可用 `ASTRA_BUILD_TIMESTAMP` 或 `--timestamp` 覆盖），
codename 与架构分别来自 `lsb_release -cs` 与 `dpkg --print-architecture`。

Debian 的 control 字段里 `Version` 保持合法形式 `<版本>-<时间戳>`（如 `0.1.0-20261204135633`）；
时间戳与 codename 只出现在**文件名**里，这是按要求的命名与 Debian 版本语法之间的折中。

## 2. 构建

```bash
# 关键：Astra 的安装前缀是 /opt/astra（ROS 风格，见 docs/06-install-layout.md）；本机 /opt 不可写时用 DESTDIR 暂存
cmake -S . -B build -G Ninja -DCMAKE_INSTALL_PREFIX=/opt/astra \

cmake --build build -j

# 一条命令出包（构建 + 打包；测试默认不跑，要跑加 -t）
./build.sh -c -j 16 -p
# 出包并上传 apt 仓库（--upload 隐含 -p）
./build.sh -j 16 -p --upload
# 等价的手工写法：ninja -C build debs，或 python3 packaging/build_debs.py --build-dir build --version 0.1.0
```

产物在 `build/distribution/`（脚本默认），可用 `--output-dir` 改。

## 3. 包内容如何划分

每个模块的安装规则都带 `COMPONENT <模块名>`（见 `cmake/astra_module.cmake`），
打包脚本用 `cmake --install --component <模块> --prefix <staging>` 一次只装一个模块，
因此**包内容就是该模块的安装产物**，不存在手维护的文件清单。

| 包 | 内容 |
|---|---|
| `astra-<模块>` | 该模块的 `.so` / 头文件（含 `detail/`，模板需要）/ 可执行文件（如 `astra-idl` 装 `bin/idl_msgs_gen`） |
| `astra`（元包） | `share/astra/cmake/` 下的 CMake 配置（`astraConfig.cmake`、`astraTargets.cmake` 等）+ 安装根目录的 `setup.sh` / `setup.bash` / `setup.zsh`（`source <prefix>/setup.bash` 用法见 docs/06 第 5 节）+ `Depends:` 全部模块 |

`examples` 不安装任何东西，因此不产生包。

**一个目录可以出多个包**：`astra_common_interfaces` 一个目录里是 ROS 2 `common_interfaces` 的
十个消息包，各自有自己的 install COMPONENT，于是各自成一个 `.deb`（包名由 COMPONENT 推出）：

| COMPONENT | .deb | 内容（类型数 + 注册表 + 生成头 + Python 类） |
|---|---|---|
| `astra_builtin_interfaces` | astra-builtin-interfaces | 2 个类型 + `share/astra/types/builtin_interfaces/` + `include/builtin_interfaces/msg/` |
| `astra_std_msgs` | astra-std-msgs | 30 个类型 + `share/astra/types/std_msgs/` + `include/std_msgs/msg/` |
| `astra_geometry_msgs` | astra-geometry-msgs | 33 个类型 + `share/astra/types/geometry_msgs/` + `include/geometry_msgs/msg/` |
| `astra_sensor_msgs` | astra-sensor-msgs | 27 个类型 + `share/astra/types/sensor_msgs/` + `include/sensor_msgs/msg/` |
| `astra_nav_msgs` | astra-nav-msgs | 8 个类型 + `share/astra/types/nav_msgs/` + `include/nav_msgs/msg/` |
| `astra_stereo_msgs` | astra-stereo-msgs | 1 个类型 + `share/astra/types/stereo_msgs/` + `include/stereo_msgs/msg/` |
| `astra_trajectory_msgs` | astra-trajectory-msgs | 4 个类型 + `share/astra/types/trajectory_msgs/` + `include/trajectory_msgs/msg/` |
| `astra_visualization_msgs` | astra-visualization-msgs | 12 个类型 + `share/astra/types/visualization_msgs/` + `include/visualization_msgs/msg/` |
| `astra_shape_msgs` | astra-shape-msgs | 4 个类型 + `share/astra/types/shape_msgs/` + `include/shape_msgs/msg/` |
| `astra_diagnostic_msgs` | astra-diagnostic-msgs | 3 个类型 + `share/astra/types/diagnostic_msgs/` + `include/diagnostic_msgs/msg/` |

除上表的类型、注册表与生成头之外，每个消息包的 .deb 还带一份 Python 投影
`share/astra/python/<package>/msg/__init__.py`（`__init__.py` 在包目录下，两个文件都在同一个
COMPONENT 里，脚本不需要为它加规则，见 `docs/06-install-layout.md` §6.1）。它只含本包**声明**的类型的
类，引用的上游类型由 Python 的 `from <upstream>.msg import …` 拿到，所以 Python 侧的 import 关系与
下面第 4 节的 `Depends` 是同一张图，不需要新增依赖条目。

目录与 COMPONENT 的对应写在 `packaging/build_debs.py` 的 `MODULE_COMPONENTS` 里；
别的模块不登记，就是一个目录一个 COMPONENT（`astra_add_module` 建的那个）。
设计见 `docs/design/astra_common_interfaces.md` §6。

## 4. 依赖是怎么算出来的

| 来源 | 说明 |
|---|---|
| 互包依赖 | 扫描包内 ELF 的 `DT_NEEDED`：指向 `libastra_*.so` 的，映射成对应 `astra-<模块>` 包（如 `astra-rcl` depends `astra-rmw`） |
| 系统运行库 | 其余 `DT_NEEDED` 用 `ldconfig -p` 解析到真实文件，再用 `dpkg -S` 反查所属包（`libc6`、`libstdc++6`、`cyclonedds` 等） |
| 头文件级依赖 | 头文件依赖在 ELF 里没有痕迹，用脚本里的 `RUNTIME_DEPENDS` 表显式声明。当前内容：`astra-tools` → `astra-rclpy`（纯 Python 模块没有 `DT_NEEDED`），以及十个消息包的类型层面依赖（见下） |
| 外部 `-dev` 包 | 脚本里的 `BUILD_DEPENDS` 表，当前为空：protobuf 退场后（docs/03 D22）没有任何 astra 包再需要外部 `-dev` 包 |

消息包的 `Depends` 必须**手写**，因为类型依赖落在头文件上而不是 ELF 上：`std_msgs/msg/header.hpp`
include 了 `builtin_interfaces/msg/time.hpp`，但 `libastra_common_interfaces__std_msgs.so` 里没有
一个 `DT_NEEDED` 指向 builtin 的库。`RUNTIME_DEPENDS` 如实表达这条链：

    astra-builtin-interfaces → （无）
    astra-std-msgs           → astra-builtin-interfaces
    astra-geometry-msgs      → astra-std-msgs, astra-builtin-interfaces
    astra-sensor-msgs        → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces
    astra-nav-msgs           → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces
    astra-stereo-msgs        → astra-std-msgs, astra-sensor-msgs, astra-builtin-interfaces
    astra-trajectory-msgs    → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces
    astra-visualization-msgs → astra-std-msgs, astra-geometry-msgs, astra-sensor-msgs,
                               astra-builtin-interfaces
    astra-shape-msgs         → astra-geometry-msgs, astra-builtin-interfaces
    astra-diagnostic-msgs    → astra-std-msgs, astra-builtin-interfaces

后五条同样是**照 include 关系核对的**，不是按目录猜的：`stereo_msgs/msg/DisparityImage.idl`
include 了 `sensor_msgs/msg/Image.idl`、`sensor_msgs/msg/RegionOfInterest.idl` 与
`std_msgs/msg/Header.idl`；`trajectory_msgs` 的 `MultiDOFJointTrajectoryPoint.idl` include 了
`geometry_msgs/msg/Transform.idl`/`Twist.idl`，每个点还 include `builtin_interfaces/msg/Duration.idl`；
`visualization_msgs/msg/Marker.idl` 是唯一同时踩到三个上游包的（`CompressedImage` → sensor）；
`shape_msgs` 只碰 geometry（`Mesh` → `Point`、`SolidPrimitive` → `Polygon`），一个 std_msgs
的头都不 include，所以它的 `Depends` 里没有 `astra-std-msgs`；`diagnostic_msgs` 只 include
`std_msgs/msg/Header.idl`。builtin_interfaces 在每个包里都出现，因为它要么被直接 include，
要么是上游包生成头的传递依赖。

## 4.1 上传到 apt 仓库（--upload）

```bash
./build.sh -j 16 -p --upload
```

| 项 | 默认值 | 覆盖方式 |
|---|---|---|
| 仓库地址 | `http://192.168.9.37:30082/repository/<仓库子路径>/` | `ASTRA_PACKAGE_REPOSITORY` |
| 用户名 / 密码 | `admin` / `admin` | `ASTRA_PACKAGE_REPO_USER` / `ASTRA_PACKAGE_REPO_PASSWORD` |
| 仓库子路径 | 发行版代号（本机 `noble`）；`focal`+`arm64` 特例进 `focal-ports` | 脚本按代号与架构推导 |
| 只打印不真传 | 关 | `ASTRA_UPLOAD_DRY_RUN=1` |

上传方式与平台现有约定一致：向 `<仓库>/<子路径>/` 发 `curl -X POST --data-binary @<deb>`，一个包一次请求；
任一包失败即整体返回非零，架构与本机不符的包会被跳过并打印原因。

## 5. 验证

```bash
dpkg-deb -I dist/astra-rclcpp-*.deb      # 控制字段与 Depends
dpkg-deb -c dist/astra-rclcpp-*.deb      # 文件清单
dpkg-deb -c dist/astra-*.deb | grep setup   # ./opt/astra/setup.{sh,bash,zsh}，元包才有
```

更彻底的一次性验证：把所有 `.deb` 解包到一个假根目录，再用这个目录当 `CMAKE_PREFIX_PATH` 去构建
`examples/external_consumer`——能构建、能跑，说明包的划分与 CMake 配置都是自洽的：

```bash
root=$(mktemp -d)
for deb in dist/*.deb; do dpkg-deb -x "$deb" "$root"; done
cmake -S examples/external_consumer -B /tmp/consumer -G Ninja \
      -DCMAKE_PREFIX_PATH="$root/usr"
cmake --build /tmp/consumer
```

## 6. 已知限制

- **没有拆 `-dev` 包**：头文件与共享库在同一个包里（初版简化）。若要让运行环境只装库，需要再拆一次。
- 没有仓库索引（`apt-ftparchive`/`reprepro`）、没有签名、没有 `lintian` 检查（本机未安装）。
- 元包是唯一提供 `find_package(astra)` 配置的包：只装模块包而不装元包时，CMake 配置缺失。
