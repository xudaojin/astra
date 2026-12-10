# Debian 打包

一次构建产出 **每模块一个 `.deb`** 加 **一个元包 `astra`**，走的是 CMake 自带的
**CPack/CPackDeb**：一个 install COMPONENT 就是一个包，载荷就是该组件的安装规则。

## 1. 产物命名

```text
<包名>-<版本>-<时间戳>_<codename>_<架构>.deb
```

| 包 | 文件示例 |
|---|---|
| 元包 | `astra-0.1.0-20261204135633_noble_amd64.deb` |
| 子模块 | `astra-rcutils-0.1.0-20261204135633_noble_amd64.deb`（`astra_rcutils` → `astra-rcutils`） |
| 子模块 | `astra-rmw-cyclonedds-cpp-0.1.0-20261204135633_noble_amd64.deb` |

时间戳默认取配置时刻的 UTC `YYYYMMDDHHMMSS`，codename 与架构分别来自 `lsb_release -cs`
与 `dpkg --print-architecture`。三者都可以在配置时给定（`build.sh -p` 就是这么做的）：

| CMake 变量 | 缺省 |
|---|---|
| `-DBUILD_PACKAGE_VERSION` | `project(astra VERSION ...)` |
| `-DBUILD_PACKAGE_TIMESTAMP` | 当前 UTC 时间 |
| `-DBUILD_PACKAGE_CODENAME` | `lsb_release -cs`（拿不到则 `unknown`） |

Debian 的 control 字段里 `Version` 保持合法形式 `<版本>-<时间戳>`（如 `0.1.0-20261204135633`）；
时间戳与 codename 只出现在**文件名**里，这是按要求的命名与 Debian 版本语法之间的折中。

## 2. 构建

```bash
# 关键：Astra 的安装前缀是 /opt/astra（ROS 风格，见 docs/06-install-layout.md）
cmake -S . -B build -G Ninja -DCMAKE_INSTALL_PREFIX=/opt/astra
cmake --build build -j

# 一条命令出包：CPack 的 package 目标（不依赖任何脚本）
cmake --build build --target package      # 等价：ninja -C build package
# → build/*.deb（28 个：27 个模块/消息包 + 元包 astra）

# 构建 + 打包 + 上传，一步（测试默认不跑，要跑加 --test）
./build.sh -c -j 16 -p
./build.sh -j 16 -p --upload
```

包配置写在 `packaging/cpack.cmake`，由顶层 `CMakeLists.txt` 末尾 `include()` 进来；
`package` 目标本身是 `include(CPack)` 生成的，所以**没有第二套打包路径**。

产物落在**构建目录根**（`CPACK_PACKAGE_DIRECTORY`）；`build.sh -p` 先把上一次的
`<build>/*.deb` 删掉再打包，构建目录里其它东西（编译产物、CPack 暂存目录）保持不动。

### 2.1 与 `ht-aos-platform/build.sh` 的关系

两份**独立脚本、同一套外壳**（不做共享库，也不做配置驱动的通用构建器）：

| 保持一致（参考脚本改了这里，本脚本照抄） | 有意不同（只有这些） |
|---|---|
| 参数名与语义：`-B/-t/-j/-G/-c/-p/-u/-h` | `--test`：本树有 142 个用例，参考脚本没有测试步骤 |
| `[N/M]` 步骤编号、构建信息横幅、结尾一行「构建耗时」 | 没有 console 镜像步骤（本树没有容器产物） |
| 生成器校验 + 「同一构建目录不许换生成器」 | 不支持交叉编译（`-a/--arch` 明确拒绝） |
| 时间戳校验、发行版代号探测、仓库子路径（`focal:arm64 → focal-ports`） | |
| `-p` 调 CPack 的 `package` 目标、产物表 `Module / PackageName / Size`、curl 上传与 `ASTRA_UPLOAD_DRY_RUN` | |

**同步办法**：参考脚本改动落在上表左列时，改本脚本对应段落即可（两边的段落标题一致：
`全局变量 / 函数 / 参数解析 / 清理 / 生成器校验 / 构建信息 / cmake 配置 / 编译 / 出包 / 上传 / 耗时汇总`）。
落在右列时不需要动。

## 3. 组件即包

每个模块的安装规则都带 `COMPONENT <模块名>`（见 `cmake/astra_module.cmake`），
CPackDeb 用**同一个组件机制**装包：`CPACK_DEB_COMPONENT_INSTALL ON` 让 CPack 一个组件调一次
`cmake --install <build> --component <组件>`（装进暂存目录）再打一个包，**包内容就是该组件的
安装产物**，不存在手维护的文件清单。拷进 deb 的路径前缀是 `CPACK_PACKAGING_INSTALL_PREFIX`
（= `CMAKE_INSTALL_PREFIX`，默认 `/opt/astra`），所以解包出来是 `/opt/astra/...`。

| 包 | 内容 |
|---|---|
| `astra-<模块>` | 该模块的 `.so` / 头文件（含 `detail/`，模板需要）/ 可执行文件（如 `astra-idl` 装 `bin/idl_msgs_gen`） |
| `astra`（元包） | `share/astra/cmake/` 下的 CMake 配置（`astraConfig.cmake`、`astraTargets.cmake` 等）+ 安装根目录的 `setup.sh` / `setup.bash` / `setup.zsh`（`source <prefix>/setup.bash` 用法见 docs/06 第 5 节）+ `Depends:` 全部模块 |

`examples` 的产物装进 `astra_idl` 组件（`examples/CMakeLists.txt`），因此它自己不产生包：
组件清单在 `packaging/cpack.cmake` 里由 `ASTRA_CONFIGURED_MODULES` 推出，`examples` 显式跳过。

**一个目录可以出多个包**：`astra_common_interfaces` 一个目录里是 ROS 2 `common_interfaces` 的
十个消息包，各自有自己的 install COMPONENT（`astra_common_interfaces_package()` 一个包一个），
于是各自成一个 `.deb`（包名由 COMPONENT 推出，`_` → `-`）：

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
`share/astra/python/<package>/msg/__init__.py`（`PYTHON_COMPONENT` 就是这个包的 COMPONENT，
见 `docs/06-install-layout.md` §6.1）。它只含本包**声明**的类型的类，引用的上游类型由 Python 的
`from <upstream>.msg import …` 拿到，所以 Python 侧的 import 关系与下面第 4 节的 `Depends` 是
同一张图，不需要新增依赖条目。设计见 `docs/design/astra_common_interfaces.md` §6。

## 4. 依赖是怎么算出来的

每个包的 `Depends` 来自两处，**没有任何一条是手抄的文件清单**：

| 来源 | 机制 | 覆盖什么 |
|---|---|---|
| ELF 依赖 | `CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON`：CPackDeb 对包内的 ELF 文件跑 `dpkg-shlibdeps` | `libc6`、`libstdc++6`、`libgcc-s1`，以及两个 DDS 栈引入的第三方库（`libssl3t64`、`libtinyxml2-10`）。带版本约束（`libc6 (>= 2.34)`），这是 `dpkg-shlibdeps` 从符号文件推出来的上界 |
| Astra 包间依赖 | `packaging/cpack.cmake` 的 `astra_package_depends()` 表，写进 `CPACK_DEBIAN_<COMPONENT>_PACKAGE_DEPENDS` | 跨包链接（`astra-typesupport` → `astra-rcutils`）与**类型层面**依赖（消息包的生成头链） |

**为什么 Astra 包间依赖不能交给 `dpkg-shlibdeps`**：它给一个 `DT_NEEDED` 条目命名时，
靠的是"这个 .so 属于哪个已安装的 Debian 包"（`dpkg-query -S` + 该包的 `shlibs`/符号文件）。
本树的 .so 是**未版本化**的（`libastra_rcutils.so`，无 `.so.N`），构建机上也没有任何 Debian
包"拥有"它，于是 `dpkg-shlibdeps` 找到了文件却无处可归，只能贡献系统库那一部分。而消息包之间的
依赖落在头文件上——`std_msgs/msg/header.hpp` include 了 `builtin_interfaces/msg/time.hpp`，
但 `libastra_common_interfaces__std_msgs.so` 里没有一个 `DT_NEEDED` 指向 builtin 的库——ELF 里
根本没有痕迹。所以这张表是**声明**，不是猜测：每一行都能对上源码里的链接或 .idl 的 include 闭包。
新增跨包链接或新增消息包时**必须**同时更新它（第 6 节第 4 步）。

有一个例外需要说明：`dpkg-shlibdeps` 在**暂存目录内部**运行，所以
`CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS` 给的是相对路径 `opt/astra/lib`。这样它能在同一个包
里解析到没有 `RUNPATH` 的库（vendored Fast DDS 的 `libfastrtps.so` → `libfastcdr.so`，两者在同一个
`astra-fastdds` 包里），不必把构建树路径写进打包配置。

消息包的 `Depends` 链（`astra_package_depends()` 的原文）：

    astra-builtin-interfaces → astra-rcutils
    astra-std-msgs           → astra-builtin-interfaces, astra-rcutils
    astra-geometry-msgs      → astra-std-msgs, astra-builtin-interfaces, astra-rcutils
    astra-sensor-msgs        → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces, astra-rcutils
    astra-nav-msgs           → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces, astra-rcutils
    astra-stereo-msgs        → astra-std-msgs, astra-sensor-msgs, astra-builtin-interfaces, astra-rcutils
    astra-trajectory-msgs    → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces, astra-rcutils
    astra-visualization-msgs → astra-std-msgs, astra-geometry-msgs, astra-sensor-msgs,
                               astra-builtin-interfaces, astra-rcutils
    astra-shape-msgs         → astra-geometry-msgs, astra-builtin-interfaces, astra-rcutils
    astra-diagnostic-msgs    → astra-std-msgs, astra-builtin-interfaces, astra-rcutils

后五条同样是**照 include 关系核对的**，不是按目录猜的：`stereo_msgs/msg/DisparityImage.idl`
include 了 `sensor_msgs/msg/Image.idl`、`sensor_msgs/msg/RegionOfInterest.idl` 与
`std_msgs/msg/Header.idl`；`trajectory_msgs` 的 `MultiDOFJointTrajectoryPoint.idl` include 了
`geometry_msgs/msg/Transform.idl`/`Twist.idl`，每个点还 include `builtin_interfaces/msg/Duration.idl`；
`visualization_msgs/msg/Marker.idl` 是唯一同时踩到三个上游包的（`CompressedImage` → sensor）；
`shape_msgs` 只碰 geometry（`Mesh` → `Point`、`SolidPrimitive` → `Polygon`），一个 std_msgs
的头都不 include，所以它的 `Depends` 里没有 `astra-std-msgs`；`diagnostic_msgs` 只 include
`std_msgs/msg/Header.idl`。builtin_interfaces 在每个包里都出现，因为它要么被直接 include，
要么是上游包生成头的传递依赖。每个消息包还依赖 `astra-rcutils`，因为生成的 schema 表/编解码桥
直接链它（这一条 ELF 里看得见，但同一条表里也写着，保持一致）。

其余两条纯 Python 的：`astra-rclpy` 没有 ELF 文件（`Depends` 为空），`astra-tools` 只需要
`astra-rclpy`。

### 4.1 上传到 apt 仓库（--upload）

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
dpkg-deb -f build/astra-rclcpp-*.deb Depends       # 控制字段与 Depends
dpkg-deb -c build/astra-rclcpp-*.deb               # 文件清单
dpkg-deb -c build/astra-*.deb | grep setup         # ./opt/astra/setup.{sh,bash,zsh}，元包才有
dpkg-deb -f build/astra-sensor-msgs-*.deb Depends  # 类型层面依赖：必须含 std/geometry/builtin
dpkg-deb -I build/astra-typesupport-*.deb          # Version/Maintainer/Section/Description
```

更彻底的一次性验证：把所有 `.deb` 解包到一个假根目录，再用这个目录当 `CMAKE_PREFIX_PATH` 去构建
`examples/external_consumer`——能构建、能跑，说明包的划分与 CMake 配置都是自洽的：

```bash
root=$(mktemp -d)
for deb in build/*.deb; do dpkg-deb -x "$deb" "$root"; done
cmake -S examples/external_consumer -B /tmp/consumer -G Ninja \
      -DCMAKE_PREFIX_PATH="$root/opt/astra"
cmake --build /tmp/consumer
```

## 6. 已知限制

- **没有拆 `-dev` 包**：头文件与共享库在同一个包里（初版简化）。若要让运行环境只装库，需要再拆一次。
- 没有仓库索引（`apt-ftparchive`/`reprepro`）、没有签名、没有 `lintian` 检查（本机未安装）。
- 元包是唯一提供 `find_package(astra)` 配置的包：只装模块包而不装元包时，CMake 配置缺失。
- **归档层面的细节**与"用 DESTDIR 手工组装 + `dpkg-deb -b`"的旧产物不同，但不影响载荷：
  data.tar 仍是 zstd（`CPACK_DEBIAN_COMPRESSION_TYPE`），control.tar 是 gzip；data.tar 里没有
  根条目 `./`；目录权限位来自 `cmake --install`（0755），旧流程按 umask 建（0775）。
  文件条目本身（路径、模式、大小、内容哈希、符号链接目标）逐包一致。
- **空目录会被保留**：CPackDeb 保留安装规则建出的目录，而旧 python 流程只拷文件、把空目录丢掉了。
  两个例子：`install(DIRECTORY python/<pkg> FILES_MATCHING PATTERN "*.py")` 会带出源码树里
  （git 忽略的）`__pycache__/`（`astra-rclpy` / `astra-tools`）；`astra_rmw/include/astra/rmw/dds/`
  里只有 `wire_message.idl`，不在 `*.hpp/*.h` 的安装模式里，于是留下一个空目录（`astra-rmw`）。
  要彻底消掉，在前者的 install 规则上加 `PATTERN "__pycache__" EXCLUDE`。
- 新增模块的清单：`install(... COMPONENT <模块名>)` 一条（`astra_add_module` 已经带），
  在 `packaging/cpack.cmake` 的 `astra_package_depends()` / `astra_package_description()` 各加一行。
  消息包还要把它加进 `_astra_message_components`。
