# astra_fastdds 模块详细设计

> 状态：M4 交付件。本文与实现不一致时先改本文（docs/03 D6）；本文标注"实测"的结论都对应
> 一条可重跑的命令或一个测试用例。

## 1. 定位与边界

### 1.1 一句话定位

把 **Fast DDS 2.14.7** 变成 Astra 树内的一个 CMake 目标（`fast_dds::fast_dds`）和一个可
`find_package` 的安装包（`fast_dds`），使 astra_rmw_fastrtps_cpp 不再依赖"机器上恰好装过
Fast DDS"。

### 1.2 做什么（5 条）

1. **vendor 源码**：`astra_fastdds/third_party/` 下放三个上游工程（§2.1），版本与许可证入文档。
2. **嵌套工程构建**：用 `ExternalProject_Add` 把 Fast-CDR → foonathan_memory → Fast DDS 依序
   编译并安装到 build-tree 的 stage 目录（`<build>/third_party/fastdds`）。**不用**
   `add_subdirectory`（§4.2）。
3. **本树消费者接口**：INTERFACE 目标 `fast_dds::fast_dds`（头文件目录 + 库目录 +
   `libfastrtps`/`libfastcdr`），并带 `add_dependencies` 保证"Fast DDS 先建、后端后编"。
4. **安装**：`install(DIRECTORY <stage>/ DESTINATION . COMPONENT astra_fastdds)`，整个 stage
   原样落进 Astra 前缀；打 deb 仍然只需 `cmake --install --build-dir ... --component astra_fastdds`
   （docs/05）。
5. **生成包**：`fast_dds-config.cmake` + `fast_dds-config-version.cmake` 装到
   `${ASTRA_CMAKE_INSTALL_DIR}`（= `share/astra/cmake`）与
   `${CMAKE_INSTALL_LIBDIR}/cmake/fast_dds`（CMake 标准搜索位置，§3.2），转发上游
   `fastrtps` 包并提供 `fast_dds::fast_dds` 别名。

### 1.3 不做什么（防职责膨胀）

1. **不实现任何 DDS API 封装**：这里没有一个 C/C++ 源文件，没有 `include/`、没有 `src/`。
   适配 Fast DDS 的代码全部在 astra_rmw_fastrtps_cpp。
2. **不生成类型支持**：不调用 `fastddsgen`，不产出 IDL 生成物。信封类型由后端手写
   `TopicDataType`（astra_rmw_fastrtps_cpp 的职责，docs/02 §2）。
3. **不编 tools / tests / examples**：只出库（§4.2 的 `COMPILE_TOOLS=OFF` 等）。Fast DDS 的
   `fast-discovery-server`、`fastdds` CLI、python 辅助脚本都不进 Astra 前缀。
4. **不依赖也不探测任何 ROS 前缀**：代码与 CMake 里没有 `/opt/ros`、`rclcpp`、`ament`。
   从前的 `/opt/ros/*` 探测已删除（§4.5）。
5. **不做上游 CMake 的二次开发**：不 patch 上游 CMakeLists。上游的构建缺陷（如 tools 由
   `COMPILE_TOOLS` 而非 `INSTALL_TOOLS` 控制）用上游提供的开关绕开，不改源码。

## 2. 依赖

### 2.1 vendored 依赖（源码在本仓库，随 Astra 一起版本化）

| 组件 | 版本（tag） | 许可证 | 为什么 vendor |
|---|---|---|---|
| Fast DDS | 2.14.7（`v2.14.7`） | Apache-2.0 | 本模块存在的原因本身；与 ROS Jazzy deb 同版本，行为可对照 |
| Fast-CDR | 2.2.8（`v2.2.8`） | Apache-2.0 | Fast DDS 2.x 要求 `fastcdr` ≥ 2.0（`eprosima_find_package(fastcdr 2 REQUIRED)`），且**共享** Fast DDS 不能链静态 Fast-CDR |
| foonathan_memory | 0.7.3（`v0.7-3`） | zlib | Fast DDS 的 `find_package(foonathan_memory REQUIRED)` 无条件要求；共享内存传输的分配器 |

vendor 后两者的判断依据（**实测**，本机）：

```bash
ls /usr/lib/x86_64-linux-gnu/libfastcdr*            # 无输出
find / -name foonathan_memory-config.cmake          # 只有 /opt/ros/jazzy/lib/foonathan_memory/cmake
```

也就是说这两个依赖只存在于某个**第三方发行版前缀**里。而本模块的两条硬约束是：
(a) 安装后的 `libfastrtps.so.2.14.7` 必须能从 **Astra 前缀**解析 `libfastcdr.so.2`；
(b) CMake 里不允许出现那个前缀。两条同时成立只剩一条路：把它们编进同一个 stage。
版本选择对齐本机 ROS Jazzy 的 Fast DDS 2.14.7 组合（Fast-CDR 2.2.8 + foonathan_memory 0.7.3），
保证 vendor 结果与"机器上原本能用的那一套"二进制行为可比。

### 2.2 系统依赖（不 vendor，从系统取）

| 依赖 | 本机实测版本 | 用途 | 缺了会怎样 |
|---|---|---|---|
| TinyXML2 | 2.6.2（`/usr/lib/x86_64-linux-gnu/cmake/tinyxml2`） | XML 配置 profile 解析 | 可选：Fast DDS 只警告 |
| Asio | 1.28.1（`/usr/include/asio.hpp`，header-only） | TCP 传输 | 必需：`FindAsio.cmake` 找不到直接 FATAL_ERROR |
| Boost | 1.83 头文件 | 共享内存传输的 `boost::interprocess` | 可选：`FindThirdpartyBoost.cmake` 的 try_compile 失败则关闭 SHM 传输 |
| OpenSSL | 3.0.13 | TLS 传输 | 可选：`SECURITY=OFF` + `NO_TLS=OFF` 时存在即启用 |
| SQLite3 | 系统 | 持久化 QoS profile | 上游默认 `SQLITE3_SUPPORT=ON` |
| Threads / dl / rt | glibc | Fast DDS 内部线程与符号解析 | 必需 |

第三方探测全部落在**嵌套工程的 configure** 里（上游自己的 `Find*.cmake`），本模块不写探测代码，
因此系统库的查找规则与上游文档完全一致。

### 2.3 依赖方向

```
astra（顶层）
└── astra_fastdds（本模块，**不依赖任何 Astra 模块**，是叶子）
    ├── fastcdr            (vendored, 共享库)
    ├── foonathan_memory   (vendored, 静态 + PIC)
    └── fastdds            (vendored, 共享库)
            └── 系统: Asio / TinyXML2 / Boost / OpenSSL / SQLite3 / Threads

astra_rmw_fastrtps_cpp ──link──> fast_dds::fast_dds   (本树内)
                       └─fallback─> find_package(fast_dds REQUIRED)  (只装本模块的外部消费者)
```

**不允许**反向依赖：astra_fastdds 不 `find_package(astra)`、不链接任何 `astra::*`，也不被
astra_rmw / astra_rcl / astra_typesupport 依赖（docs/00 §3 的分层里它和 astra_cyclonedds 同级）。

## 3. 对外接口契约

### 3.1 本树内消费者（build tree）

| 名字 | 类型 | 语义 |
|---|---|---|
| `fast_dds::fast_dds` | ALIAS → INTERFACE 目标 | `INTERFACE_INCLUDE_DIRECTORIES = <stage>/include`；`INTERFACE_LINK_DIRECTORIES = <stage>/lib`；链接 `fastrtps` 与 `fastcdr`；`add_dependencies` 到嵌套安装 |
| `ASTRA_FASTDDS_LIB_DIR` | GLOBAL 属性 | `<stage>/lib`。astra_rmw_fastrtps_cpp 读它给测试设 `LD_LIBRARY_PATH`（§4.4） |

不变式：
- 目标名固定为 `fast_dds::fast_dds`，与安装后的包导出**同名**，所以后端 CMakeLists 不需要
  区分"树内/树外"两套链接语句（这正是 astra_rmw_fastrtps_cpp 现在的写法）。
- 头目录与库目录在 **configure 期**就已确定（文件在 build 期才出现），消费者无需等
  `ExternalProject` 完成即可配置；编译/链接顺序由 `add_dependencies` 传递保证。
- `libfastcdr` 被显式链接：Fast DDS 公开头文件（`SerializedPayload.h` → `fastcdr/FastBuffer.h`）
  在签名里暴露 `fastcdr::` 类型，只链 `libfastrtps` 会缺符号。

### 3.2 安装后消费者（install tree）

```cmake
find_package(fast_dds REQUIRED)     # 包名 fast_dds，版本 2.14.7（SameMajorVersion）
target_link_libraries(app PRIVATE fast_dds::fast_dds)
```

`fast_dds-config.cmake`（生成物）做三件事：

1. `@PACKAGE_INIT@` 由 `configure_package_config_file()` 生成 `PACKAGE_PREFIX_DIR`
   （按各自的安装目录算，不写死层数），再 `list(INSERT CMAKE_PREFIX_PATH 0 ...)`。
   **必须**这么做：`fastrtps-config.cmake` 自己会 `find_package(fastcdr REQUIRED)` /
   `find_package(foonathan_memory REQUIRED)`，而嵌套的 `find_package` 只认项目的搜索路径，
   `HINTS` 传不进去（实测：只给 `HINTS` 时 configure 报 "Could not find fastcdr"）。
2. `find_dependency(fastrtps CONFIG)` 转发上游包，拿到 `fastrtps`（**无命名空间**的 IMPORTED
   SHARED 目标，Fast DDS 2.14.7 的导出事实）以及 `fastrtps_VERSION`。
3. 建 `fast_dds::fast_dds` INTERFACE IMPORTED 别名，链接上游目标（`fastrtps::fastrtps` 若存在，
   否则 `fastrtps`），并设 `fast_dds_VERSION`。

**装两份，内容相同**（都是同一次 `configure_package_config_file` 循环的产物，按目标目录各自
算前缀）：

| 安装位置 | 谁用 |
|---|---|
| `${ASTRA_CMAKE_INSTALL_DIR}` = `share/astra/cmake` | 遵守 docs/06 的"包文件统一放这里"，`CMAKE_PREFIX_PATH=<prefix>/share/astra/cmake` 时命中 |
| `${CMAKE_INSTALL_LIBDIR}/cmake/fast_dds` = `lib/cmake/fast_dds` | `CMAKE_PREFIX_PATH=<prefix>` 时命中：CMake 的 config 模式搜索模式是 `<prefix>/(lib/<arch>\|lib*\|share)/<name>*/…`，`share/astra/cmake` 只对**包名 astra** 成立，对 `fast_dds` 不成立（**实测**：只装第一处时 `find_package(fast_dds)` 报 "Could not find a package configuration file"） |

两个位置都验证过（§8.4 的探针分别用两种 `CMAKE_PREFIX_PATH` 各跑一次，均 `PROBE OK`）。

线程安全：本模块是构建期构件，没有运行时 API 可被多线程调用。安装树是多进程只读的，
`install(DIRECTORY)` 拷贝后前缀只读可用。

## 4. 内部结构

### 4.1 文件划分

| 文件 | 职责 |
|---|---|
| `astra_fastdds/CMakeLists.txt` | 全部逻辑：源码校验 → 版本提取 → 三个 ExternalProject → INTERFACE 目标 → 安装 → 生成 CMake 包 |
| `astra_fastdds/third_party/fastdds/` | Fast DDS 2.14.7 源码（仅 `.git` 被删） |
| `astra_fastdds/third_party/fastcdr/` | Fast-CDR 2.2.8 源码 |
| `astra_fastdds/third_party/foonathan_memory/` | foonathan_memory 0.7.3 源码 |

本模块**没有** C/C++ 源文件，因此不参与 `check_structure.cmake`；许可证守卫对本模块的
三方源的处理见 §5.4 第 3 条。

### 4.2 为什么是"嵌套工程 + ExternalProject"，不是 add_subdirectory

上游这两个工程（Fast DDS、Cyclone DDS）的 `install(EXPORT ...)` 与包配置都假设自己是**顶层**
工程：被 `add_subdirectory` 引入时，导出集会与 Astra 的 `astraTargets` 冲突，Cyclone 那边直接
报 `psmx_iox2 requires ddsc that is not in any export set`。所以本模块：

```
configure 期: 生成 INTERFACE 目标（路径已知，文件未知）
build 期:     ExternalProject: fastcdr(configure→build→install) 
                               foonathan_memory(configure→build→install)  [与上面并行]
                               fastdds(configure→build→install, DEPENDS 上面两个)
install 期:   install(DIRECTORY <stage>/ DESTINATION . COMPONENT astra_fastdds)
```

### 4.3 嵌套工程的开关（实测生效）

| 开关 | 值 | 理由 |
|---|---|---|
| `CMAKE_INSTALL_PREFIX` | `<build>/third_party/fastdds` | stage 目录，安装期整体搬进 Astra 前缀 |
| `BUILD_SHARED_LIBS` | ON | 与 Astra 其它模块一致；共享 Fast DDS 必须配共享 Fast-CDR |
| `BUILD_TESTING` / `COMPILE_EXAMPLES` / `INSTALL_EXAMPLES` | OFF | 只编库 |
| `COMPILE_TOOLS` | **OFF** | 真正的"不要 tools"开关：上游 `INSTALL_TOOLS` 只管 python 辅助目录，`fast-discovery-server` / `fastdds` CLI 由 `COMPILE_TOOLS` 决定是否 `add_subdirectory(tools)` |
| `INSTALL_TOOLS` | OFF | 连带关掉 `tools/` python 目录 |
| `BUILD_DOCUMENTATION` / `CHECK_DOCUMENTATION` | OFF | 不生成 doxygen |
| `SECURITY` | OFF | 不引入 access-control 插件链；TLS 保持上游默认（OpenSSL 在则启用） |
| `THIRDPARTY` / `THIRDPARTY_UPDATE` | OFF | 禁止 `thirdparty/` 子模块拉取：Fast-CDR 与 foonathan_memory 走 stage，其余走系统 |
| `fastcdr_DIR` / `foonathan_memory_DIR` | stage 下的 config 目录 | 显式指定，避免机器上别的 fastcdr 抢在前面（§5.3） |
| install 命令 | `cmake --install <BINARY_DIR> --strip` | 见 §4.6 |

### 4.4 为什么 stage 库目录要显式传给测试

本树消费者是"按库名链接"（`-L <stage>/lib -lfastrtps`），不是全路径，所以构建期可执行文件
拿不到指向 stage 的 rpath；而**构建期 RPATH 只覆盖可执行文件自己的直接依赖，不覆盖依赖的依赖**，
`libfastrtps` 需要的 `libfastcdr` 不会被找到。`set_property(GLOBAL PROPERTY
ASTRA_FASTDDS_LIB_DIR ...)` 就是为了让 astra_rmw_fastrtps_cpp 能给 6 个测试与 2 个互通用例
设 `LD_LIBRARY_PATH`（否则报 `libfastcdr.so.2: cannot open shared object file`）。

### 4.5 与旧发现逻辑的差异

| 旧行为 | 新行为 |
|---|---|
| `file(GLOB /opt/ros/*)` + `ASTRA_FASTDDS_PREFIX` / `FASTRTPS_HOME` 提示前缀 | 全部删除：Fast DDS 是本树的 target |
| `find_package(fastdds QUIET)` → `find_package(fastrtps QUIET)` 双包名兼容 | 只剩 `find_package(fast_dds REQUIRED)` 一条回退路径 |
| `ASTRA_BUILD_FASTRTPS=OFF`（默认）→ 整个模块 `return()` | 门控取消：Fast DDS 随树提供，"库缺失就跳过"的前提不存在。变量仍被读取（避免旧脚本触发 CMake 未使用变量告警），显式 ON 时打一行提示 |
| 目标名可能是 `fastrtps` / `fastrtps::fastrtps` / `fastdds::fastdds` | 统一 `fast_dds::fast_dds`（树内与安装后同名） |

### 4.6 为什么安装时 strip

RelWithDebInfo 的 `libfastrtps.so.2.14.7` 是 **260 MB**（大部分是调试信息），strip 后 **9.7 MB**
（§8 实测）。stage 是要进包的三方产物，所以嵌套 install 用 `--strip`；**未 strip** 的副本留在
`<build>/third_party/fastdds-build/fastdds/src/cpp/` 供调试。Astra 自己的模块不 strip（仍是
RelWithDebInfo + 调试信息），两者差异是有意的：本模块不产出"我们的代码"。

### 4.7 stage 目录布局（安装进 Astra 前缀后的形状）

```
<prefix>/
├── include/{fastdds,fastrtps,fastcdr,foonathan_memory}/…
├── lib/libfastrtps.so{,.2.14,.2.14.7}       # strip 过，见 §4.6
├── lib/libfastcdr.so{,.2,.2.2.8}
├── lib/libfoonathan_memory-0.7.3.a           # 静态，无运行期依赖
├── lib/cmake/fastcdr/…                       # 上游 fastcdr 包
├── lib/cmake/fast_dds/fast_dds-config{,-version}.cmake   # 本模块的包（标准位置）
├── lib/foonathan_memory/cmake/…              # 上游 foonathan_memory 包
├── share/fastrtps/cmake/…                    # 上游 fastrtps 包（fast_dds-config 转发的对象）
├── share/{fastRTPS_profiles.xsd,fastdds_static_discovery.xsd}
└── share/astra/cmake/fast_dds-config{,-version}.cmake    # 同一份包文件（Astra 约定位置）
```

安装树里没有 `bin/`，也没有 `tools/`（`COMPILE_TOOLS=OFF`，§4.3）。

## 5. 失败与边界

### 5.1 配置期立即失败（FATAL_ERROR，绝不静默）

| 触发 | 报错 |
|---|---|
| `third_party/{fastcdr,foonathan_memory,fastdds}/CMakeLists.txt` 缺失 | 列出缺失目录 + 指向本文 §2.1（含 tag 与 clone 路径） |
| 从 `third_party/fastdds/CMakeLists.txt` 读不出 `project(fastrtps VERSION X.Y.Z)` | 明确报"无法读取版本"，避免生成版本号为空的包 |
| `astra_rmw_fastrtps_cpp` 既无树内目标又无安装包 | `find_package(fast_dds REQUIRED)` 自身的标准报错 |

### 5.2 安装期边界

- `install(DIRECTORY <stage>/ ...)` 要求 stage 已存在：**`cmake --install` 必须在 build 之后**。
  打包脚本的顺序本来就是 build → install（docs/05），这里只把这个前提写清楚。
- `COMPONENT astra_fastdds` 覆盖了 stage 的全部内容与生成的包文件：一个模块一个 deb，
  与 astra_cyclonedds 一致。
- 幂等：重复 configure/build/install 不产生额外产物；`ExternalProject` 增量构建。

### 5.3 依赖被系统里别的副本"抢走"

嵌套工程显式收到 `-Dfastcdr_DIR=<stage>/lib/cmake/fastcdr`、
`-Dfoonathan_memory_DIR=<stage>/lib/foonathan_memory/cmake`，因此即使 `CMAKE_PREFIX_PATH`
里存在别的 Fast-CDR（例如某个 ROS 前缀），也不影响构建结果。系统库（Asio/TinyXML2/Boost/
OpenSSL）按上游 `Find*.cmake` 的规则来，本模块不干预。

### 5.4 已知限制（不是 bug，但要写下来）

1. **安装树没有 rpath**：上游 install 把 RUNPATH 清空，`libfastrtps.so` 只在 `<prefix>/lib`
   找到兄弟库。使用前缀的程序需要 `ldconfig`（deb 的 `/etc/ld.so.conf.d`）或
   `LD_LIBRARY_PATH=/opt/astra/lib`。docs/06 已规定"一条 `CMAKE_PREFIX_PATH=/opt/astra`",
   运行时那条路径不在本模块边界内。
2. **`COMPILE_TOOLS=OFF` 是可选的**：`fast-discovery-server` 在 server-discovery 模式下才需要，
   Astra 用默认的简单发现，故不装。
3. **许可证守卫与第三方源**：`cmake/check_license_header.cmake` 递归扫描
   `astra_*/*.{c,cc,hpp}`，当前已排除 `/third_party/`（守卫第 25 行），因此本模块引入的
   1479 个三方源文件不参与；`astra.style.license_header` 与 `astra.structure.no_headers_in_src`
   实测均通过（§8.5 的 34/34）。本模块自身没有 C/C++ 源文件，因此本来就不在守卫范围内。
4. **`ASTRA_BUILD_FASTRTPS` 的文档残留**：`docs/00`、`docs/04`、`docs/05` 与
   `astra_rmw_fastrtps_cpp/README.md` 仍按"默认 OFF、库缺失自动关闭"描述该选项；这些文件
   不在本模块边界内，实现已按 §4.5 更新。
5. **vendored Fast-CDR 的 1 条编译告警**：`src/cpp/Cdr.cpp:391`（`int` → `unsigned char`
   的 `-Wconversion`）。该告警来自 Fast-CDR **自己的**严格告警集
   （`fastcdr/cmake/common/check_configuration.cmake:204` 的 `-Wconversion -Wsign-conversion`），
   不是 Astra 的编译选项；零告警契约覆盖的是本仓库拥有的代码（与 astra_rmw_cyclonedds_cpp 对
   生成代码的约定一致）。不 patch 上游源码（§1.3 第 5 条）。
6. **SHM 传输在受限沙箱里不可用**：`/dev/shm` 不可写时 Fast DDS 打一条
   `Unable to Register SHM Transport` 并回退 UDP，功能不受影响（§8.4 实测）。

## 6. 扩展点

1. **升级 Fast DDS**：删目录 → `git clone --depth 1 --branch <tag>` → `rm -rf .git`。
   `fast_dds` 的版本号从 `third_party/fastdds/CMakeLists.txt` 的 `project(fastrtps VERSION ...)`
   读取，不需要改本模块任何一行；只需同步本文 §2.1 的 tag 与许可证表。
2. **换/加系统依赖**：本模块只暴露上游开关。例如要让 SHM 传输用项目自带的 Boost：
   `-DTHIRDPARTY_BOOST_INCLUDE_DIR=<dir>`；要彻底关 SHM：让 `FindThirdpartyBoost` 的
   try_compile 失败即可（无 Boost 头文件的机器天然如此）。
3. **新增一个 RMW 后端**：不需要改本模块。任何后端只要
   `target_link_libraries(... fast_dds::fast_dds)` 即可；安装后消费者用
   `find_package(fast_dds REQUIRED)` 得到同名目标。
4. **不变量**（由 §8 的验收命令守住）：`fast_dds::fast_dds` 的**名字**在树内与安装后一致；
   安装前缀内的 Fast DDS 文件全部来自 `COMPONENT astra_fastdds`；本模块不产出 `bin/`。

## 7. 测试策略

本模块没有自己的单元测试（它不含可执行代码）。它的正确性由**构建产物 + 下游 ctest**覆盖：

### 7.1 冒烟验证（本模块自身）

| 检查 | 命令 | 断言的不变量 |
|---|---|---|
| 配置 | §8.1 的 `cmake` | 三个 vendored 源被找到，版本被解析，INTERFACE 目标存在 |
| 构建 | §8.2 | 三个嵌套工程按序完成，Astra 模块零警告 |
| 安装 | §8.3 | stage 原样进入前缀，三个上游包 + `fast_dds` 包都在 |
| `find_package` | §8.4 | 外部工程 `find_package(fast_dds REQUIRED)` + 编译链接一个真实 Fast DDS 调用 |
| 无 tools | §8.3 的 `ls <prefix>/bin` | 本模块不往 `bin/` 放东西 |

### 7.2 下游覆盖（astra_rmw_fastrtps_cpp）

`ctest -R fastrtps` 跑 8 个套件（§8.5），其中与本模块强相关的是：

- `wire_codec`：CDR 字节级对比（Fast DDS 序列化结果 == Cyclone 生成类型的序列化结果）；
- `interop_cyclone_to_fastdds` / `interop_fastdds_to_cyclone`：两个进程、两个后端、
  各 5 个样本逐字段校验（第一次跨后端校验的是**本模块编出来的** `libfastrtps`）；
- `backend_contract`：astra_rmw 的 11 条契约用例跑在链本模块的插件上。

### 7.3 mock

无。第三方 DDS 栈就是被测对象，不 mock：mock 只会把"版本/ABI 不匹配"这类真实故障藏起来。

## 8. 验收标准

### 8.1 配置

```bash
cmake -S . -B build-fd -G Ninja \
  -DASTRA_ONLY="astra_cyclonedds;astra_fastdds;astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rmw_fastrtps_cpp" \
  -DCMAKE_INSTALL_PREFIX=<tmp>/opt/astra
```

`astra_cyclonedds` 必须在 `ASTRA_ONLY` 里：`astra_rmw_cyclonedds_cpp` 优先链接树内
`cyclone_dds::cyclone_dds`，没有它才会退到 `find_package(cyclone_dds)`。期望输出：

```
-- astra_cyclonedds: vendored Cyclone DDS 11.0.1 -> <build>/third_party/cyclone (...)
-- astra_fastdds: vendored Fast DDS 2.14.7 -> <build>/third_party/fastdds (target fast_dds::fast_dds)
-- astra_rmw_fastrtps_cpp: Cyclone envelope available, CDR byte parity test enabled
-- Configuring done
```

### 8.2 构建：零警告

```bash
cmake --build build-fd --parallel
grep -c "warning:" <build-log>     # 实测 0（Astra 自己的 189 个构建步骤）
for f in $(find build-fd/astra_fastdds -name '*.log'); do grep -ciE 'warning:|error:' "$f"; done
```

嵌套工程日志（`build-fd/astra_fastdds/*-stamp/*.log`）实测：Fast DDS 与 foonathan_memory
的 configure/build/install 全部 0 条；Fast-CDR 有 1 条上游自身告警（`Cdr.cpp:391`，
见 §5.4 第 5 条）。

### 8.3 安装树

```bash
cmake --install build-fd --component astra_fastdds
ls <tmp>/opt/astra/lib/libfastrtps.so* <tmp>/opt/astra/share/astra/cmake/fast_dds-config.cmake
```

实测（strip 后的产物）：

| 文件 | 大小 |
|---|---|
| `lib/libfastrtps.so.2.14.7` | 10,159,704 字节（嵌套构建树里未 strip 是 260 MB，§4.6） |
| `lib/libfastcdr.so.2.2.8` | 101,288 字节 |
| `lib/libfoonathan_memory-0.7.3.a` | 8,276,720 字节 |
| `share/astra/cmake/fast_dds-config{,-version}.cmake` | 存在 |
| `lib/cmake/fast_dds/fast_dds-config{,-version}.cmake` | 存在 |
| `bin/` | **不存在**（tools 未编） |

### 8.4 安装后 `find_package(fast_dds REQUIRED)`

```bash
cmake -S <probe> -B <probe>/build -G Ninja -DCMAKE_PREFIX_PATH=<tmp>/opt/astra
cmake --build <probe>/build          # 真实编译 + 链接一个 Fast DDS 调用
LD_LIBRARY_PATH=<tmp>/opt/astra/lib <probe>/build/probe   # 运行
```

探针工程只做三件事：`find_package(fast_dds REQUIRED)`、`target_link_libraries(probe PRIVATE
fast_dds::fast_dds)`、在 `main()` 里 `DomainParticipantFactory::get_instance()` +
`create_participant(42, qos)` + `delete_participant()`。实测输出：

```
-- PROBE fast_dds_VERSION=2.14.7 fast_dds_DIR=<tmp>/opt/astra/lib/cmake/fast_dds
PROBE OK: Fast DDS participant created in domain 42
```

`LD_LIBRARY_PATH=<prefix>/lib ldd <probe>` 显示 `libfastrtps.so.2.14` 与 `libfastcdr.so.2`
**都**解析到 `<prefix>/lib`（即 §2.1 的 vendor 目标达成：不依赖任何外部前缀）。
把 `CMAKE_PREFIX_PATH` 换成 `<prefix>/share/astra/cmake` 也一样通过（§3.2 的两份包文件）。

### 8.5 测试全绿

```bash
ctest --test-dir build-fd -R fastrtps --output-on-failure   # 实测 8/8
ctest --test-dir build-fd                                   # 实测 34/34
```

`ctest -R fastrtps` 实测（8/8，含两个方向的跨后端互通）：

```
astra_rmw_fastrtps_cpp.topic_naming                  Passed
astra_rmw_fastrtps_cpp.qos_mapping                   Passed
astra_rmw_fastrtps_cpp.wire_codec                    Passed   # CDR 字节对比，非 skip
astra_rmw_fastrtps_cpp.lifecycle                     Passed
astra_rmw_fastrtps_cpp.backend_contract              Passed   # 契约 11 例
astra_rmw_fastrtps_cpp.plugin_load                   Passed
astra_rmw_fastrtps_cpp.interop_cyclone_to_fastdds    Passed   # Cyclone -> 本模块编的 Fast DDS
astra_rmw_fastrtps_cpp.interop_fastdds_to_cyclone    Passed   # 反向
100% tests passed, 0 tests failed out of 8
```

`wire_codec` 的 CDR 对比用例**不是 skip 状态**（`ASTRA_FASTRTPS_HAVE_CYCLONE_WIRE=1` 已定义，
configure 输出 `CDR byte parity test enabled`）。全量 `ctest` 34/34 也通过，其中包含
`astra.structure.no_headers_in_src` 与 `astra.style.license_header` 两个守卫。

### 8.6 回退路径：不选 `astra_fastdds` 时

```bash
cmake -S . -B /tmp/fd-fallback -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_fastrtps_cpp" \
  -DCMAKE_PREFIX_PATH=<tmp>/opt/astra
cmake --build /tmp/fd-fallback --parallel
ctest --test-dir /tmp/fd-fallback -R fastrtps --output-on-failure
```

期望：configure 打一条 `using the installed Fast DDS (find_package(fast_dds))`，编译链接到
**安装前缀**里的 `libfastrtps`（不再编 vendored 栈），6 个单元/契约套件全绿；`wire_codec` 的
CDR 对比用例按名 skip（本构建里没有 Cyclone 信封），互通用例不注册（没有 Cyclone 后端）。
这条路径就是 §3.2 生成的 `fast_dds` 包被下游工程使用的形式。
