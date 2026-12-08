# 类型注册表（Type Registry）契约 —— 让工具不依赖用户代码就能解码

## 1. 为什么需要它

`ros2 topic echo` 之所以能打印任意消息，是因为**消息包已安装**：ROS 2 通过 rosidl 的 introspection typesupport 在运行期拿到字段布局。
我们没有 rosidl，但已有 IDL 的 schema 表（docs/08-type-model.md）。把同一份模型以 JSON 随包安装，任何进程（含 Python 工具）都能解码，
**不需要链接用户的 C++ 类型**。这就是"安装消息包"在 Astra 里的等价物。

## 2. 目录布局（随 astra_idl 安装）

    <prefix>/share/astra/types/
    └── <package>/                     # 一个消息包一个目录，互不覆盖
        ├── index.json                 # type_name -> 相对路径
        └── <idl-stem>/
            └── <mangled_type_name>.json   # 每类型一个

**为什么按包分目录**：如果所有包共用一份 `types/index.json`，每个生成器调用都会为它发一条
`install` 规则，CMake 只会拷贝先到的那一份（实测窄构建里装出来的 index.json 混进了测试夹具的类型）。
按包分目录后，工具在加载时扫描 `types/*/index.json` 并合并。

index.json：

    {
      "schema_version": 1,
      "types": {
        "aos::status::msg::DeviceInfo": "status/aos_status_msg_DeviceInfo.json"
      }
    }

## 3. 单类型文件（与 TypeDescriptor 同构）

    {
      "schema_version": 1,
      "type_name": "aos::status::msg::DeviceInfo",
      "idl_file": "status.idl",
      "extensibility": "appendable",
      "fields": [
        {"name": "model", "id": 0, "kind": "string"},
        {"name": "cores", "id": 1, "kind": "int32"},
        {"name": "core_usage_percent", "id": 3, "kind": "sequence", "element_kind": "float32", "bound": -1},
        {"name": "gpu", "id": 2, "kind": "struct", "type": "aos::status::msg::GpuInfo"},
        {"name": "color", "id": 4, "kind": "enum", "type": "demo::Color"},
        {"name": "grid", "id": 5, "kind": "array", "element_kind": "float32", "bound": 4},
        {"name": "note", "id": 6, "kind": "string", "optional": true}
      ]
    }

枚举类型额外带：`"underlying": "int32"` 与 `"literals": [{"name": "Red", "value": 0}, ...]`。

kind 取值（小写，与 FieldKind 一一对应）：
`bool` `int8` `uint8` `int16` `uint16` `int32` `uint32` `int64` `uint64` `float32` `float64` `char8`
`string` `enum` `struct` `union` `sequence` `array` `map`。

- `optional`：缺省等价 false。
- `bound`：容器上界，无界为 -1。
- `element_kind`：容器元素（map 为 key）的 kind；复合元素另带 `type`。
- `type`：struct/enum/union 引用的类型全限定名（跨文件解析用）。

## 3.1 schema_hash 的推导（三方必须同数）

IDL 类型没有 protobuf 那样的描述符哈希，但 rcl 的订阅端仍按 `type_name + schema_hash` 逐字节比对
（`astra_rcl/src/subscription.cc`），所以必须有一个 C++/Python/工具三方一致的值：

    schema_hash = hex_lower(sha256(render_type_document(type, idl_file = "")))[0:32]

即"把该类型的注册表文档里的 `idl_file` 字段置空后做 SHA-256，取前 32 个十六进制字符"。
同一算法在 `astra_idl` 里只有一个实现（`detail::type_schema_hash()`），三处消费：

| 消费方 | 形态 |
|---|---|
| C++ | 生成的 `TypeDescriptor::schema_hash` |
| 注册表 JSON | 不存储，由工具按同一算法推导（或直接读 C++ 侧写入的值） |
| Python 消息类 | `__astra_schema_hash__` |

一致性由 CTest 守住（`astra_idl.type_registry` 的 `SchemaHashAgreesBetweenSchemaTableRegistryJsonAndPythonClass`）。

## 4. 一致性规则

1. 注册表是 TypeDescriptor 的**投影**，不是第二真源：生成器从同一份 TypeModel 同时产出 C++ 头、schema 表与 JSON。
2. 版本纪律：`schema_version` 只允许追加字段；破坏性改动必须升版本并保留旧读端。
3. 工具找不到类型时，必须给出可操作提示（"该类型的消息包未安装，或用 --raw 看字节"），**不得**静默打印原始字节。
4. **注册表按声明包切分，跨包引用靠合并解析**：一个包的 `index.json` 与 `types/<idl-stem>/` 只包含
   **声明在该包输入 `.idl` 里的**类型（生成器按 `declared_in` 是否落在本次输入集合判断）。只被
   `#include` 拉进来的类型不写进本包，它的条目归声明它的那个包——所以同一类型只会有一个包描述，
   合并时不会出现"重复条目、保留第一个并告警"。消费方必须扫描 `types/*/index.json` 并合并，
   缺一个包就缺该包声明的类型（`Header` 的嵌套 `stamp` 需要 `builtin_interfaces` 的注册表；
   `docs/design/astra_common_interfaces.md` §6 是这条路在五个消息包上的实测）。
   被裁的只有注册表：C++ 头、schema 表与 `TypeDescriptor` 仍按归属输入生成，跨包成员照常编译与编解码。

## 5. 工具行为（对照 ros2）

| 命令 | ROS 2 | Astra |
|---|---|---|
| `echo` | 默认 YAML（反序列化后） | 默认 YAML；`--raw` 才是字节/hex（ROS 2 也有 `--raw`） |
| `echo --field X` | 只打印某字段 | 后续实现（同语义） |
| `hz` | 不需要类型 | 同 |
| 找不到类型 | 提示装消息包 | 提示装类型注册表（或 `--raw`） |

## 6. 实现分工

- 生成与安装：`astra_idl`（同一份 TypeModel → JSON + index.json → `share/astra/types/`）。
- 消费：`astra_tools`（Python，ctypes 走 `astra_rcl` C ABI）+ schema 驱动的 XCDR1 解码器。
- 防漂移：同一条 payload 必须由 Python 解码器与 C++ `TypeSupport<T>::Deserialize` 解出相同字段值，由 CTest 守住。