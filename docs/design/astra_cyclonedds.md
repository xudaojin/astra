# astra_cyclonedds 模块详细设计

> 状态：M3 交付稿（vendored 构建 + 安装包 + 两条发现路径实测）。
> 上游契约：`docs/06-install-layout.md`（vendored DDS 的安装布局、包名 `cyclone_dds`、一条 `CMAKE_PREFIX_PATH`）、
> `docs/00-system-architecture.md` §3（依赖矩阵）、`docs/03-decisions.md` D2（后端不依赖 astra_logging）。
> 下游消费者：`astra_rmw_cyclonedds_cpp`（当前唯一）。
> 评审顺序：§1 边界 → §3 契约（目标名/包名）→ §4.3 为什么不是 add_subdirectory → §7 检查项 → §8 可执行验收命令。

## 1. 定位与边界

### 1.1 一句话定位

`astra_cyclonedds` 把 Cyclone DDS 11.0.1 作为**本仓库的源码**构建、安装并给出 CMake 契约：
树内消费者拿到 `cyclone_dds::cyclone_dds` / `cyclone_dds::idlc`，安装后的消费者拿到 `find_package(cyclone_dds)`。

### 1.2 做什么（5 条）

| 编号 | 职责 | 落点 |
|----|------|------|
| R1 | 用**嵌套 CMake 工程 + ExternalProject_Add** 构建 vendored Cyclone DDS，只出 `libddsc` 与 `idlc` | `CMakeLists.txt`（`ExternalProject_Add(astra_cyclonedds_vendored ...)`） |
| R2 | 把构建期的 stage 目录包装成消费目标：`cyclone_dds::cyclone_dds`（接口）、`cyclone_dds::ddsc`（库）、`cyclone_dds::idlc`（编译器） | 同上，`add_library(... IMPORTED GLOBAL)` + ALIAS |
| R3 | 把整个 stage 按**一个 component** `astra_cyclonedds` 装进 Astra 前缀（`bin/idlc`、`lib/libddsc.so*`、`include/dds/…`） | `install(DIRECTORY <stage>/ DESTINATION . COMPONENT astra_cyclonedds USE_SOURCE_PERMISSIONS)` |
| R4 | 提供安装后的 CMake 包 `cyclone_dds`：转发上游 `CycloneDDS` 配置并重命名目标 | `cmake/cyclone_dds-config.cmake`（安装到 `share/astra/cmake` 与 `lib/cmake/cyclone_dds`） |
| R5 | 让下游只需要认三个目标名，不关心"vendored 还是安装包" | `astra_rmw_cyclonedds_cpp/CMakeLists.txt` 的 `if (TARGET cyclone_dds::cyclone_dds)` |

### 1.3 不做什么（防职责膨胀）

1. **不改上游源码**：`third_party/cyclonedds` 是只读副本，补丁会随下次升级静默丢失；升级只换 tag（§6.1）。
2. **不提供 Astra 自己的头文件**：本模块没有 `include/` 目录，也不导出任何 `astra::` 目标；C 语言可见的 API 就是上游 `<dds/dds.h>`。
3. **不构建上游的测试 / 示例 / ddsperf / security / TLS / LTO / iceoryx / iceoryx2**：它们引入 iceoryx2、OpenSSL 等非必需依赖，且都不出包。
4. **不实现 rmw 后端**：插件 `libastra_rmw_cyclonedds_cpp.so` 属于 `astra_rmw_cyclonedds_cpp`，本模块只提供它需要的库与编译器（`docs/00` §11）。
5. **不与 ROS 发生关系**：不出现 `/opt/ros`、`rclcpp`、`ament`、`rosidl`、`find_package(CycloneDDS)` 之外的任何发行版假设。
6. **不做交叉编译工具链配置**：本模块假设宿主机构建（上游的 `BUILD_IDLC` 在交叉编译下默认关闭，本模块显式打开；交叉编译是后续工作，见 §8.5）。

### 1.4 依赖方向（与 `docs/00` §3 一致）

```text
astra_rmw_cyclonedds_cpp --> cyclone_dds::cyclone_dds   (库，PRIVATE)
                         --> cyclone_dds::idlc          (构建期工具，产出 wire_message.{c,h})
astra_cyclonedds        --> CMake + C/C++ 编译器 + Threads（无 Astra 依赖，无第三方 discovery）
```

依赖方向单一：本模块不认识任何 `astra_*` 模块，任何 `astra_*` 模块都不被它依赖；反过来它也**不得被** `astra_rmw`
（抽象层）依赖——否则抽象层就绑定了具体 DDS（`docs/00` §11）。

## 2. 依赖

### 2.1 依赖清单

| 依赖 | 传递方式 | 用途 | 若不满足 |
|---|---|---|---|
| CMake ≥ 3.16 | 构建期 | `ExternalProject_Add`、`install(DIRECTORY)`、`IMPORTED GLOBAL` + ALIAS | configure 直接停 |
| C11 / C++14 编译器 | 构建期 | 上游 ddsc（C）与 idlc（C++） | 嵌套工程构建失败，日志在 `<build>/astra_cyclonedds/astra_cyclonedds_vendored-prefix/src/astra_cyclonedds_vendored-stamp/*-err.log` |
| `Threads` | 上游内部 | ddsc 的线程与时钟 | 嵌套工程 configure 失败 |
| 系统头 `socket`/`pthread` | 上游内部 | UDP、条件变量 | 同上 |
| Astra 模块 | 无 | —— | —— |

上游依赖面被本模块**收紧**到只剩 C 库与编译器：`-DENABLE_SECURITY=OFF`、`-DENABLE_SSL=OFF`、`-DENABLE_ICEORYX=OFF`、
`-DENABLE_ICEORYX2=OFF`、`-DENABLE_LTO=OFF`、`-DBUILD_TESTING=OFF`、`-DBUILD_EXAMPLES=OFF`、`-DBUILD_DDSPERF=OFF`
（`SECURITY`/`DDSPERF`/`LTO` 在上游默认是**开**的，必须显式关）。

### 2.2 谁依赖本模块

| 消费者 | 需要什么 | 拿到什么 |
|---|---|---|
| `astra_rmw_cyclonedds_cpp` | 链接 `libddsc`；构建期运行 `idlc -l c` 生成线协议类型 | `cyclone_dds::cyclone_dds`、`cyclone_dds::idlc`（树内）；同样两个名字（安装后） |
| 外部消费者 | 只用 DDS C API | `find_package(cyclone_dds REQUIRED)` |

### 2.3 本机现状（已核实，不是假设）

| 事实 | 证据 |
|---|---|
| vendored 源码就是上游 tag `11.0.1`（`project(CycloneDDS VERSION 11.0.1 LANGUAGES C CXX)`），26 MB，`.git` 已删 | `grep '^project(' astra_cyclonedds/third_party/cyclonedds/CMakeLists.txt`、`du -sh` |
| 工具链：CMake 3.28.3、Ninja 1.11.1、gcc 9.5.0、32 核 | `cmake --version`、`ninja --version`、`nproc` |
| 构建机 `/opt` 不可写（无 sudo），验证一律用 `-DCMAKE_INSTALL_PREFIX=<tmp>/opt/astra` | 安装到 `/usr/local` 时实测 `file cannot create directory: /usr/local/lib/cmake/CycloneDDS`（§5.3） |
| 需要 `idlc` 的 IDL 只有一份：`astra_rmw/include/astra/rmw/dds/wire_message.idl` | `docs/02-wire-protocol.md` §2 |

### 2.4 不得依赖 / 不得被依赖

- **不得依赖**：任何 `astra_*` 模块、ROS 的任何包、iceoryx/iceoryx2、OpenSSL（关掉 `ENABLE_SSL`/`ENABLE_SECURITY` 后不需要）、
  `ddsperf`/`ddsperf` 的依赖面。
- **不得被依赖**：`astra_rmw`（抽象层）、`astra_typesupport`；它们出现 DDS 符号即破坏"后端可插拔"。

## 3. 对外接口契约

本模块的"接口"是 CMake 契约（没有头文件，也没有自己的符号）。**目标名与包名就是 API**，改名等于破坏契约。

### 3.1 三个目标（树内，`astra_cyclonedds` 被配置时存在）

| 目标 | 类型 | 关键属性 | 作用域 | 构建期 / 安装后 |
|---|---|---|---|---|
| `cyclone_dds::cyclone_dds` | INTERFACE（ALIAS→`cyclone_dds_vendored`） | 只 `INTERFACE_LINK_LIBRARIES cyclone_dds::ddsc`；带 `add_dependencies(... astra_cyclonedds_vendored)` | 全局 | 树内 |
| `cyclone_dds::ddsc` | SHARED IMPORTED GLOBAL（ALIAS→`cyclone_dds_vendored_ddsc`） | `IMPORTED_LOCATION=<stage>/lib/libddsc.so`、`INTERFACE_INCLUDE_DIRECTORIES=<stage>/include` | 全局 | 树内 |
| `cyclone_dds::idlc` | IMPORTED EXECUTABLE GLOBAL | `IMPORTED_LOCATION=<stage>/bin/idlc` | 全局 | 树内 |

契约要点（每一条都有实现依据）：

1. **链接 `cyclone_dds::cyclone_dds` 就够了**：头文件目录、库、**构建顺序**都随它传递。顺序不在每个调用点写
   `add_dependencies`，而是在接口目标上声明一次——CMake 会把 INTERFACE 库的 target-level 依赖传给链接它的目标
   （链接边与属于该目标的自定义命令边都带 `|| astra_cyclonedds_vendored`，实测见 build.ninja）。
2. **`COMMAND cyclone_dds::idlc`** 可以直接写在 `add_custom_command` 里：目标名在生成期展开成绝对路径；安装后由包提供同名目标（§3.3）。
3. `cyclone_dds::ddsc` 与 `cyclone_dds::cyclone_dds` 都指向同一个导入库：前者与上游命名兼容，后者是 Astra 面向名。
4. 导入库路径在建树时**还不存在**（它是嵌套工程 install 的产物），因此 `ExternalProject_Add` 用
   `BUILD_BYPRODUCTS` 声明它，Ninja 才知道"这个文件有规则能生成"，不会报 *missing and no known rule to make it*。

### 3.2 变量（树内，父作用域）

| 变量 | 值 | 何时为空 | 用途 |
|---|---|---|---|
| `ASTRA_CYCLONEDDS_BUILD_TARGET` | `astra_cyclonedds_vendored` | `astra_cyclonedds` 不在本次构建里（`ASTRA_ONLY` 未包含，或用安装包） | 需要在自己某个目标上加 `add_dependencies` 的消费者（如只跑生成器的目标） |
| `ASTRA_CYCLONEDDS_IDLC` | `<stage>/bin/idlc` | 同上 | 需要绝对路径（脚本、`configure_file`）的消费者 |

### 3.3 安装后的 CMake 包 `cyclone_dds`

`find_package(cyclone_dds REQUIRED)` 之后：

| 结果 | 说明 |
|---|---|
| `cyclone_dds_FOUND`、`cyclone_dds_VERSION` | 版本来自 vendored 上游 `project(CycloneDDS VERSION …)`，用 `write_basic_package_version_file` 生成 `cyclone_dds-config-version.cmake`（`SameMajorVersion`） |
| `cyclone_dds_DIR` | 命中的目录：`<prefix>/lib/cmake/cyclone_dds` |
| `cyclone_dds::cyclone_dds`、`cyclone_dds::ddsc` | `INTERFACE IMPORTED`，`INTERFACE_LINK_LIBRARIES` 分别转发 `CycloneDDS::ddsc`；名字与树内完全一致 |
| `cyclone_dds::idlc` | `IMPORTED` 可执行目标，位置由 `CycloneDDS::idlc` 的 `IMPORTED_LOCATION[_<CONFIG>]` 解析（导出目标不是 GLOBAL，无法 ALIAS，只能包装） |
| `CycloneDDS::ddsc`、`CycloneDDS::idlc`、`idlc_generate()` | 一并可用：config 先 `find_dependency(CycloneDDS CONFIG)`，上游包就在同一个前缀里 |

**为什么 config 只是转发层**：Astra 装进前缀的就是上游自己的 `lib/cmake/CycloneDDS`（由嵌套工程 export）。
再导出一份自己的 target set 等于第二份需要跟上游同步的 export 文件；转发则不可能漂移。这也是**没有**改上游包名的原因
（改名会牵动上游的 export 文件名与 `idlc/Generate.cmake` 的自引用）。

**为什么同一份 config 装两处**：

| 位置 | 理由 |
|---|---|
| `<prefix>/share/astra/cmake/` | 本仓库的统一约定（`ASTRA_CMAKE_INSTALL_DIR`），打包与 `find_package(astra)` 都看这里 |
| `<prefix>/lib/cmake/cyclone_dds/` | CMake 前缀搜索只认 `<prefix>/(lib*|share)/<name>*/…`；包名是 `cyclone_dds` 而不是 `astra…`，`share/astra/cmake` 永远匹配不上 |

两处是**同一个文件**（无绝对路径、无 `@PACKAGE_INIT@` 展开），因此 `CMAKE_PREFIX_PATH=/opt/astra` 一条路径即可解析
`find_package(cyclone_dds)`（`docs/06` §1 的承诺，§8.2 实测）。

### 3.4 文件系统契约（安装后）

```text
<prefix>/bin/idlc                                   # 0755，构建期工具
<prefix>/include/dds/{dds.h,ddsi/…,ddsrt/…,…}       # 171 个头，upstream 布局
<prefix>/include/{ddsc,idl,idlc,libidlc}/…          # idlc/idl 的内部头（上游安装规则决定）
<prefix>/lib/libddsc.so -> libddsc.so.11 -> .11.0.1 # 库 + soname 链接
<prefix>/lib/libcycloneddsidl.so*、libcycloneddsidlc.so*
<prefix>/lib/pkgconfig/CycloneDDS.pc
<prefix>/lib/cmake/CycloneDDS/…                     # 上游包（转发目标）
<prefix>/lib/cmake/cyclone_dds/cyclone_dds-config{,-version}.cmake
<prefix>/share/astra/cmake/cyclone_dds-config{,-version}.cmake
```

全部属于 component `astra_cyclonedds`：`cmake --install <build> --component astra_cyclonedds` 一个包一个 component，
并且**上游包与 config 必须在同一个 component**，否则只装 component 会得到"有 config、没有目标"的坏包。

### 3.5 不承诺的部分

- 不承诺自己的 C ABI/ABI 版本：ddsc 的 ABI 就是上游 tag 的 ABI，升级 tag 即升级 ABI（soname `libddsc.so.11`）。
- 不承诺 `cyclone_dds::ddsc` 之外的 cmake 变量命名；除 §3.2 两个变量外没有其他公开变量。

## 4. 内部结构

### 4.1 文件划分

| 文件 | 职责 |
|---|---|
| `astra_cyclonedds/CMakeLists.txt` | 唯一入口：校验 vendored 源码 → 定义嵌套工程 → 定义三个目标 → 生成/安装 config → 安装 stage |
| `astra_cyclonedds/cmake/cyclone_dds-config.cmake` | 安装后的包（手写、可重定位、原样安装，不生成） |
| `astra_cyclonedds/third_party/cyclonedds/` | 上游 11.0.1 源码（只读，26 MB，无 `.git`） |
| `<build>/third_party/cyclone-build/` | 嵌套工程的构建目录（`build-cd/third_party/cyclone-build`） |
| `<build>/third_party/cyclone/` | **stage**：嵌套工程的 `CMAKE_INSTALL_PREFIX`，镜像将来前缀的布局 |

### 4.2 构建图

```text
configure 期                                 build/install 期
──────────────────────────────────────      ─────────────────────────────────────────────
cyclone_dds_vendored (INTERFACE)            [1] astra_cyclonedds_vendored
  │ add_dependencies ───────────────────────────► configure → build → cmake --install
cyclone_dds::ddsc  (IMPORTED, stage 路径)                                 └─► <build>/third_party/cyclone/
cyclone_dds::idlc  (IMPORTED, stage 路径)                                  [2] 消费者（wire_message 生成 + 链接）
                                                                            ◄─ || astra_cyclonedds_vendored
install 期
cmake --install --component astra_cyclonedds  ─► <prefix>/（stage 全量 + config）
```

### 4.3 为什么不是 `add_subdirectory`

上游不能当子目录用，**实测**：它的 `install(EXPORT CycloneDDS …)` 在子项目模式下直接失败
（`psmx_iox2 requires ddsc that is not in any export set`），且它按"自己是顶层工程"设置
`CMAKE_INSTALL_CMAKEDIR`、`CMAKE_RUNTIME_OUTPUT_DIRECTORY` 等全局变量。嵌套工程把这些问题关在独立的
CMake 进程里：它们的全局变量、`include(CTest)`、`enable_testing()` 都不污染 Astra 的命名空间与测试集。

### 4.4 `INSTALL_COMMAND` 与 `BUILD_BYPRODUCTS`

- `INSTALL_COMMAND "${CMAKE_COMMAND}" --install ${_astra_cyclone_bin}`：只跑 install，不让 `--target install` 顺带重建；
  前缀由**显式的** `-DCMAKE_INSTALL_PREFIX=<stage>` 给出（`INSTALL_DIR` 只是命令占位符，不传递前缀，见 §5.3）。
- `BUILD_BYPRODUCTS <stage>/lib/libddsc.so <stage>/bin/idlc`：这两个文件在 configure 期不存在，却是链接/命令的输入；
  不声明它们，Ninja 会以 *missing and no known rule to make it* 拒绝生成构建图。
- 顺序最终由 `add_dependencies(cyclone_dds_vendored astra_cyclonedds_vendored)` 保证：byproduct 让 Ninja 知道"有规则"，
  target-level 依赖让 Ninja 知道"先做完整条 configure→build→install"。

### 4.5 install(DIRECTORY) 的两个非默认参数

- `COMPONENT astra_cyclonedds`：与 `astra_add_module` 的"一个模块一个 component"一致，打包脚本不需要维护文件清单。
- `USE_SOURCE_PERMISSIONS`：**不是** `install(DIRECTORY)` 的默认行为。少了它，`<prefix>/bin/idlc` 会变成 `0644`，
  安装后 `find_package` 成功但 `idlc` 运行报 `Permission denied`（§5.6 实测）。

## 5. 失败与边界

### 5.1 vendored 源码缺失

`third_party/cyclonedds/CMakeLists.txt` 不存在 → `FATAL_ERROR`，消息里带重新 vendor 的命令（clone tag `11.0.1` + `rm -rf .git`）。
不允许静默降级到系统 Cyclone DDS：那样"同一份源码构建"的保证就没了。

### 5.2 版本提取失败

`file(STRINGS … REGEX "^project(\\(CycloneDDS VERSION")` 不再匹配 → `FATAL_ERROR`（提示修提取逻辑）。
宁可在 configure 停下，也不要生成一个版本号错误的包。

### 5.3 嵌套工程的安装前缀（实测踩过）

第一版只给了 `INSTALL_DIR`，结果嵌套工程的 install 走进了 `/usr/local`：
`file cannot create directory: /usr/local/lib/cmake/CycloneDDS.  Maybe need administrative privileges.`
结论：**`INSTALL_DIR` 不会传给 `-DCMAKE_INSTALL_PREFIX`**，必须显式传（现实现已传）。

### 5.4 空的 `CMAKE_BUILD_TYPE`

上游有自己的默认值，但显式传 `-DCMAKE_BUILD_TYPE=` 会把它置空 → 无优化库。本模块在 `CMAKE_BUILD_TYPE` 为空时
显式传 `RelWithDebInfo`（与顶层默认一致）。

### 5.5 install 前没有 build

stage 是构建产物：只 `cmake --install` 而不先 build，`install(DIRECTORY <stage>/ …)` 会报 source 目录不存在。
这是"先 build 再 install"的正常约束，不额外做兜底（兜底会掩盖漏构建）。

### 5.6 权限位（实测踩过）

`install(DIRECTORY)` 默认把文件装成 `0644`：`<prefix>/bin/idlc` 因此不可执行，安装树消费者配置期就失败
（`/bin/sh: 1: …/bin/idlc: Permission denied`）。修法是 `USE_SOURCE_PERMISSIONS`（§4.5）。

### 5.7 `/opt` 不可写

默认前缀 `/opt/astra` 在构建机上通常不可写：验证用 `-DCMAKE_INSTALL_PREFIX=<tmp>/opt/astra`，
打包用 `DESTDIR`（`docs/06` §1）。本模块不感知这一点——它只写 build-tree 里的 stage。

### 5.8 幂等性

- 重复 configure：无副作用（config 每次重新 `install(FILES …)`，源文件不变）。
- 重复 build：嵌套工程的 stamp 未失效时三步都是 no-op；stage 内容不重建。
- 重复 install：覆盖同名文件，symlink 链保持（`libddsc.so → libddsc.so.11 → libddsc.so.11.0.1`）。
- 删除 `<build>/third_party/` 后重配：从零构建，不需要清理源码树。

### 5.9 版本升级不兼容的边界

上游大版本升级（例如 11 → 12）会改 soname 与 CMake 包内部结构；本模块只保证 **目标名/包名/component 名**不变。
升级后必须重跑 §8.2 的全部命令。

## 6. 扩展点

### 6.1 升级 vendored 版本（不改一行 CMake）

```bash
cd astra_cyclonedds/third_party
rm -rf cyclonedds
git clone --depth 1 --branch <新 tag> https://github.com/eclipse-cyclonedds/cyclonedds.git
rm -rf cyclonedds/.git
```

版本号自动跟随（§5.2 的提取），无需改 CMakeLists.txt；只需在本文 §2.3 更新事实行。

### 6.2 新增一个树内消费者

```cmake
if (NOT TARGET cyclone_dds::cyclone_dds)   # 安装树 / 该模块未配置
    find_package(cyclone_dds REQUIRED CONFIG)
endif ()
target_link_libraries(<你的目标> PRIVATE cyclone_dds::cyclone_dds)
```

生成的代码用 `COMMAND cyclone_dds::idlc …`；需要在自己目标上单独排顺序时用 `ASTRA_CYCLONEDDS_BUILD_TARGET`。

### 6.3 新增第二个 vendored DDS（镜像本模块）

`astra_fastdds` 与本模块同构（嵌套工程 + stage + INTERFACE 目标 + 转发 config，见 `docs/06` §2）。
新增同类实现**不需要**修改本模块任何文件。

### 6.4 不变量（改代码前先守住）

1. 目标名 `cyclone_dds::cyclone_dds` / `cyclone_dds::ddsc` / `cyclone_dds::idlc` 在树内与安装后**必须一致**——
   这是 `astra_rmw_cyclonedds_cpp` 能"优先 vendored、否则安装包"的前提。
2. 包名 `cyclone_dds`、config 文件名 `cyclone_dds-config.cmake`、component 名 `astra_cyclonedds` 不可变。
3. 上游包 `CycloneDDS`（`lib/cmake/CycloneDDS`）必须与 config 同 component。
4. 树内消费者代码里不得出现 `find_package(CycloneDDS)` 与 `/opt/ros`（§8.4 有 grep 命令守住）。

## 7. 测试策略

本模块没有自己的 C/C++ 代码，"单测"由**可执行检查**替代；行为正确性由下游的集成测试间接覆盖。

### 7.1 检查清单（6 条，均可直接执行）

| 编号 | 检查 | 断言 |
|---|---|---|
| T1 | configure（子集，树内 vendored） | 退出码 0；日志出现 `astra_cyclonedds: vendored Cyclone DDS 11.0.1` 与 `Cyclone DDS from vendored target of astra_cyclonedds` |
| T2 | build（子集） | 退出码 0；外层与嵌套工程日志 `grep -c 'warning:'` 均为 0 |
| T3 | `ctest`（子集） | 后端契约 `astra_rmw_cyclonedds_cpp.backend_contract`、真实收发 `dds_round_trip`/`cross_process`、`plugin_load`、`lifecycle` 全绿（§7.3 的既有失败项除外） |
| T4 | `cmake --install --component astra_cyclonedds` | 安装树出现 `bin/idlc`（0755）、`lib/libddsc.so`、两处 `cyclone_dds-config.cmake` |
| T5 | 安装树消费者 `find_package(cyclone_dds REQUIRED)` | 配置成功；`cyclone_dds::idlc` 有位置；用该 `idlc` 生成的类型能编译、链接、运行出 participant |
| T6 | fallback 路径（`ASTRA_ONLY` 不含 `astra_cyclonedds` + `CMAKE_PREFIX_PATH=<prefix>`） | 日志出现 `Cyclone DDS from package …/lib/cmake/cyclone_dds`；`ctest -R 'backend_contract|cross_process'` 绿 |

### 7.2 覆盖到的失败路径

缺失源码（§5.1）、版本提取失败（§5.2）、前缀错误（§5.3）、权限位（§5.6）都在开发期被实际触发并修正；
它们无法在 ctest 里复现（都要改构建配置），因此以本文的记录 + §8.2 的命令作为回归依据。

### 7.3 已知失败项（不属于本模块边界）

`astra.style.license_header` 在当前树上失败，offenders 全部位于 **vendored 目录**：
`astra_cyclonedds/third_party/` 486 个 + `astra_fastdds/third_party/` 1479 个，**第一方文件 0 个**
（`check_license_header.cmake` 的 glob 是 `astra_*/*.{c,cc,hpp}`，会扫进 `third_party/`）。
本模块不新增任何 C/C++ 文件，故该失败与本次改动无关，修复点是 `cmake/check_license_header.cmake`
加一条 `list(FILTER … EXCLUDE REGEX "/third_party/")`——它在本模块的改动边界之外。

## 8. 验收标准

### 8.1 硬性判据

1. 子集 configure/build 成功且**零警告**（外层 + 嵌套工程）。
2. 子集 `ctest` 中后端契约与真实收发全绿（§7.3 的既有项除外）。
3. `--component astra_cyclonedds` 安装后：`<prefix>/bin/idlc`（可执行）与 `<prefix>/lib/libddsc.so` 存在。
4. 安装树里 `find_package(cyclone_dds REQUIRED)` 成功，且 `cyclone_dds::cyclone_dds`/`::idlc` 可用。
5. `astra_rmw_cyclonedds_cpp` 里不再有 `find_package(CycloneDDS)`、不再有 `/opt/ros`。

### 8.2 Reviewer 可直接执行的命令（本机实测，逐条已跑通）

```bash
# 0) 边界检查：两处都不允许出现
cd /home/waytous/workspace/astra
grep -rn 'find_package(CycloneDDS)\|/opt/ros' astra_rmw_cyclonedds_cpp/CMakeLists.txt && echo BAD || echo "ok: no CycloneDDS find_package, no /opt/ros"

# 1) 子集 configure（期望：两行 astra_cyclonedds / astra_rmw_cyclonedds_cpp 的 STATUS）
cmake -S . -B build-cd -G Ninja \
  -DASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp" \
  -DCMAKE_INSTALL_PREFIX=/tmp/astra-cd/opt/astra
#   -- astra_cyclonedds: vendored Cyclone DDS 11.0.1 -> <build>/third_party/cyclone (targets cyclone_dds::cyclone_dds, cyclone_dds::idlc)
#   -- astra_rmw_cyclonedds_cpp: Cyclone DDS from vendored target of astra_cyclonedds

# 2) 构建（期望：0 条 warning）
cmake --build build-cd | tee /tmp/build-cd.log >/dev/null
grep -c 'warning:' /tmp/build-cd.log          # 期望 0
grep -c 'warning:' build-cd/astra_cyclonedds/astra_cyclonedds_vendored-prefix/src/astra_cyclonedds_vendored-stamp/*-err.log  # 期望 0

# 3) 测试（期望：backend_contract / dds_round_trip / cross_process 等全绿）
ctest --test-dir build-cd --output-on-failure

# 4) 只装本模块的 component
rm -rf /tmp/astra-cd
cmake --install build-cd --component astra_cyclonedds --prefix /tmp/astra-cd/opt/astra
ls -l /tmp/astra-cd/opt/astra/bin/idlc            # -rwxr-xr-x
ls -l /tmp/astra-cd/opt/astra/lib/libddsc.so      # -> libddsc.so.11
find /tmp/astra-cd/opt/astra -name 'cyclone_dds-config.cmake'   # share/astra/cmake 与 lib/cmake/cyclone_dds 各一份

# 5) 安装树里 find_package：最小消费者 = 用安装的 idlc 生成类型 + 链接 ddsc + 真跑一个 participant
mkdir -p /tmp/cd-consumer && cd /tmp/cd-consumer
cat > CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.16)
project(cyclone_dds_consumer C CXX)
find_package(cyclone_dds REQUIRED)
message(STATUS "cyclone_dds_VERSION = ${cyclone_dds_VERSION}")
get_target_property(_idlc cyclone_dds::idlc IMPORTED_LOCATION)
message(STATUS "cyclone_dds::idlc = ${_idlc}")
file(WRITE "${CMAKE_BINARY_DIR}/hello.idl" "struct Hello { long a; string<16> b; };\n")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/hello.c" "${CMAKE_BINARY_DIR}/hello.h"
    COMMAND cyclone_dds::idlc -l c -o "${CMAKE_BINARY_DIR}" "${CMAKE_BINARY_DIR}/hello.idl")
add_executable(consumer main.c "${CMAKE_BINARY_DIR}/hello.c")
target_include_directories(consumer PRIVATE "${CMAKE_BINARY_DIR}")
target_link_libraries(consumer PRIVATE cyclone_dds::cyclone_dds)
EOF
cat > main.c <<'EOF'
#include <stdio.h>
#include "dds/dds.h"
#include "hello.h"
int main(void)
{
  dds_entity_t pp = dds_create_participant(DDS_DOMAIN_DEFAULT, NULL, NULL);
  dds_entity_t tp = dds_create_topic(pp, &Hello_desc, "Hello", NULL, NULL);
  printf("cyclone_dds ok: participant=%d topic=%d\n", (int) pp, (int) tp);
  dds_delete(pp);
  return (pp < 0 || tp < 0);
}
EOF
cd - >/dev/null
cmake -S /tmp/cd-consumer -B /tmp/cd-consumer/build -G Ninja -DCMAKE_PREFIX_PATH=/tmp/astra-cd/opt/astra
cmake --build /tmp/cd-consumer/build && /tmp/cd-consumer/build/consumer

# 6) fallback：不让 astra_cyclonedds 参与构建，只靠安装包
cmake -S . -B build-cd-fallback -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp" \
  -DCMAKE_PREFIX_PATH=/tmp/astra-cd/opt/astra -DCMAKE_INSTALL_PREFIX=/tmp/astra-cd-fb/opt/astra
#   -- astra_rmw_cyclonedds_cpp: Cyclone DDS from package /tmp/astra-cd/opt/astra/lib/cmake/cyclone_dds
cmake --build build-cd-fallback
ctest --test-dir build-cd-fallback -R 'backend_contract|cross_process|dds_round_trip|plugin_load'
```

### 8.3 本次实测记录

| 项 | 结果 |
|---|---|
| configure（T1） | 成功；`vendored Cyclone DDS 11.0.1` + `Cyclone DDS from vendored target of astra_cyclonedds` |
| 构建（T2） | 129 个外层目标 + 嵌套工程全部成功；外层 0 警告，嵌套 0 警告 |
| `ctest`（T3） | 26 个用例中 25 通过；`backend_contract` 0.51s、`dds_round_trip` 0.01s、`cross_process` 1.15s、`plugin_load` 0.01s 全通过；唯一失败是 §7.3 的既有 `astra.style.license_header` |
| 安装（T4） | 185 个文件 / 13 MB；`bin/idlc` 0755；`lib/libddsc.so -> libddsc.so.11 -> libddsc.so.11.0.1`；`include/dds` 171 个头；`lib/cmake/{CycloneDDS,cyclone_dds}` + `share/astra/cmake` |
| 安装树 `find_package`（T5） | `cyclone_dds_VERSION = 11.0.1`、`cyclone_dds_DIR = /tmp/astra-cd/opt/astra/lib/cmake/cyclone_dds`、`cyclone_dds::idlc = /tmp/astra-cd/opt/astra/bin/idlc`；生成的 `hello.c` 编译链接后运行：`cyclone_dds ok: participant=948169042 topic=172406245` |
| fallback（T6） | 配置/构建成功；`Cyclone DDS from package …/lib/cmake/cyclone_dds`；`100% tests passed, 0 tests failed out of 5`；测试二进制 `RUNPATH` 含 `/tmp/astra-cd/opt/astra/lib` |

### 8.4 边界检查（源码树不得膨胀）

```bash
# 本模块只有 3 个自己的文件（其余是 vendored 源码）
git status --porcelain astra_cyclonedds | head
find astra_cyclonedds -maxdepth 1 -type f        # CMakeLists.txt
ls astra_cyclonedds/cmake                        # cyclone_dds-config.cmake
# 下游只改了"依赖发现方式"
git diff --stat astra_rmw_cyclonedds_cpp/CMakeLists.txt
```

### 8.5 未覆盖 / 后续

1. 交叉编译（`BUILD_IDLC` 在上游交叉编译时默认关闭；本模块显式打开，交叉场景未验证）。
2. 多配置生成器（`Ninja Multi-Config`）：导入目标只给了单一 `IMPORTED_LOCATION`，未做 `_<CONFIG>` 变体。
3. `ddsperf`/`security`/`iceoryx2` 明确不出包；若将来要出，需要重新评估依赖面（OpenSSL、iceoryx2）与包拆分。
4. Windows/macOS 未验证（本模块的 stage 布局与 `libddsc.so` 断言都基于 Linux）。
