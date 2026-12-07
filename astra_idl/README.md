# 消息定义和代码生成

## 1. 定位

消息接口定义和代码生成系统。
消息接口定义与代码生成：管理 `.idl` 文件、调用 `astra_idl_gen`、生成 Astra 所需的消息类型、schema 表和类型注册表。
这是 Astra 的消息定义入口，而且自 S6-2 起是**唯一**的入口（`docs/03-decisions.md` D22）：protobuf 路径
（`astra_gen` / `astra_generate_messages()` / `.proto`）已经退场，消息定义只有 IDL 一种。

## 2. 主要职责

| 功能    | 具体内容                          |
|-------|-------------------------------|
| 消息定义  | 管理 `.idl` 文件                   |
| 代码生成  | 调用 `astra_idl_gen`              |
| 类型元信息 | 生成 `TypeDescriptor` schema 表     |
| 类型注册  | 生成 `types/` 注册表 JSON + Python 投影 |
| 版本管理  | 消息 Schema 版本与 schema hash      |
| 依赖管理  | 处理 IDL `#include`              |
| 构建集成  | 提供 `astra_generate_idl_types()` CMake 函数 |

## 3. 生成路径

模块有一条生成路径（详细设计见 `docs/design/astra_idl.md`）：`astra_idl_gen` + `astra_generate_idl_types()`。

| 入口 | 产物 |
|---|---|
| `astra_idl_gen` + `astra_generate_idl_types()` | 每类型一个 `<full::name>.hpp`（公开成员结构体 + 三个 ADL 钩子：`astra_idl_type_descriptor` / `astra_idl_dds_descriptor` / `astra_idl_type_support_ops`）+ 每输入一份 `<stem>_types.cc`（`astra::typesupport::TypeDescriptor` schema 表，含 `schema_hash`）+ `types/` 类型注册表 JSON。**不生成 `using TypeSupport = …` 别名**（与运行时那个同名 `class TypeSupport` 冲突，见 `docs/08-type-model.md` §3.1） |

protobuf 路径（`astra_gen` / `astra_generate_messages()` / `.proto` / `google/protobuf`）已在 S6-2 删除，
`docs/03-decisions.md` D22 记录了判据；`docs/design/astra_idl.md` 保留历史章节。

IDL 路径用 vendored Cyclone 的 IDL AST 解析 `.idl`（仅 `src/idl_frontend.cc` 接触该 API），
因而是本模块唯一的**构建期**模块依赖（`astra_cyclonedds` 的 stage，见设计文档 §2.4）。
用 `-DASTRA_IDL_CYCLONE_STAGE=<prefix>` 可以改用已安装的 Cyclone DDS；
这条依赖不可关闭（公开头 `idl_generator.hpp` 必须有实现）。