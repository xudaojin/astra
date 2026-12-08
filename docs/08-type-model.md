# 类型模型（IR）契约 —— IDL 生成器 ↔ 运行时

本文是 D18（IDL-first）的核心契约：astra_idl 的代码生成器产出什么、astra_typesupport 和两个 DDS 后端消费什么。
冻结它的目的：让 S1（生成器）与 S2（CDR / 类型支持）可以并行开发，两边都只依赖本文，而不是互相等待。

## 1. 三层与职责

    .idl  ──[idlc AST 或自有解析器]──►  类型模型（TypeDescriptor 树）
                                           │
                         ┌─────────────────┴─────────────────┐
                         ▼                                   ▼
               C++ 类型（用户看到的结构体）        运行时 schema 表（C++ 常量）
                         │                                   │
                         └──────────► astra_typesupport ◄────┘
                                           │  CDR 编解码 + 类型注册
                                           ▼
                               Cyclone 描述符 / Fast DDS 通用 TopicDataType

唯一真源是 .idl；TypeDescriptor 是生成产物，不入库、不手写、跨版本不保证 ABI。

## 2. TypeDescriptor（生成器输出，运行时消费）

    namespace astra::typesupport
    {
        enum class FieldKind : uint8_t
        {
            kBool, kInt8, kUInt8, kInt16, kUInt16, kInt32, kUInt32, kInt64, kUInt64,
            kFloat32, kFloat64, kChar8, kString8, kEnum, kStruct, kUnion,
            kSequence, kArray, kMap
        };

        enum class Extensibility : uint8_t { kFinal, kAppendable, kMutable };

        struct FieldDescriptor
        {
            const char* name;               // IDL 成员名
            uint32_t id;                    // @id；auto 时取声明序号（从 0 起）
            FieldKind kind;
            bool is_optional;               // @optional 存在性（见 §5）
            int32_t bound;                  // sequence/array/map 上界；无界为 -1
            const TypeDescriptor* element;  // sequence/array 元素；map 的 key
            const TypeDescriptor* next;     // map 的 value；其它为 nullptr
        };

        struct TypeDescriptor
        {
            const char* full_name;          // 例：aos::status::msg::StatusSnapshot（即 DDS type_name）
            Extensibility extensibility;
            bool is_enum;
            const FieldDescriptor* fields;  // 结构体/联合体成员表
            size_t field_count;
            const char* const* literal_names;   // 枚举字面量
            const int32_t* literal_values;
            size_t literal_count;
            FieldKind discriminator_kind;   // 联合体判别式类型
        };
    }

## 3. 生成的 C++ 类型（用户 API）

采用 ROS 2 风格：公开成员结构体（不再是 protobuf 的 setter/getter）：

    namespace aos::status::msg
    {
        struct DeviceInfo
        {
            std::string model;
            int32_t cores = 0;
            float usage_percent = 0.0F;
            std::vector<float> core_usage_percent;
            // …
        };
    }

    // 三个 ADL 钩子（与 DeviceInfo 同命名空间，S6a 起取代原来的成员别名）：
    //   astra_idl_type_descriptor(const DeviceInfo*)   -> const TypeDescriptor*
    //   astra_idl_dds_descriptor(const DeviceInfo*)    -> const dds_topic_descriptor*
    //   astra_idl_type_support_ops(const DeviceInfo*)  -> IdlTypeSupportOps（编解码函数表）
    // 生成头**不**声明 using TypeSupport = ...（见下）。

### 3.1 为什么生成头里没有 `using TypeSupport = ...`

**答案：不必要。** 码器 `astra::typesupport::TypeSupport<T>` 从生成头里取表靠的是 ADL 钩子，
`astra_idl_type_descriptor(const T*)` 一行就够；`type_support_of<T>()` 也走 ADL
（三分支：`astra_msg_type_support(T*)` / `T::descriptor()` / `astra_idl_type_support_ops`）——
生成头因此不需要写出任何模板名，结构体保持纯数据聚合体，用户写静态断言、聚合初始化、
往 `std::vector<T>` 里装都不必维护一个别名。

D23 之前这条还有一条**硬**理由：运行时那个类型擦除的接口当时也**同名** `astra::typesupport::TypeSupport`，
而任何 `Publisher<IDL 类型>` 的翻译单元都经 `rclcpp.hpp` 看到它，生成头只要写出模板名（哪怕只是别名）
就报 "is not a template"——S6a 实测的第一个编译错误就是这个。D23 把运行时接口改名
`TypeSupportHandle` 之后，两个名字不再冲突（同一个 TU 甚至能同时包含两个头，见
`docs/design/astra_typesupport.md` §9.1 的 `type_support_handle_tu` 用例），所以现在的理由是
「没必要」，不是「不可能」。

- 成员映射：sequence<T> → std::vector<T>；string<n> → std::string；T[N] → std::array<T, N>；
  map<K,V> → std::map<K,V>（S2 先用 std::vector<std::pair<K,V>> 验证，见路线文档风险表）。
- **用户可见的破坏性变化**：message.set_x(...) 变成 msg.x = ...。这是 D18 已承认的成本，
  examples 与文档在 S5 统一改写。

### 3.2 头文件命名：命名空间路径 + rosidl 的 snake_case 文件名

一个类型一个头。**目录部分是类型的命名空间（每一段一级目录）**，**文件名是类型名的
`snake_case` 写法**，与 ROS 2 给同一个类型生成的头文件名逐字一致。

| IDL 类型 | 生成头 |
|---|---|
| `sensor_msgs::msg::Imu` | `sensor_msgs/msg/imu.hpp` |
| `std_msgs::msg::Header` | `std_msgs/msg/header.hpp` |
| `std_msgs::msg::UInt64MultiArray` | `std_msgs/msg/u_int64_multi_array.hpp` |
| `sensor_msgs::msg::PointCloud2` | `sensor_msgs/msg/point_cloud2.hpp` |
| `sensor_msgs::msg::NavSatFix` | `sensor_msgs/msg/nav_sat_fix.hpp` |
| `astra::demo::strings::String` | `astra/demo/strings/string.hpp` |
| `aos::status::msg::StatusSnapshot` | `aos/status/msg/status_snapshot.hpp` |

转换规则就是 rosidl 的 `convert_camel_case_to_lower_case_underscore`，两步正则加小写：

    re.sub("(.)([A-Z][a-z]+)", r"\1_\2", value)    # 词首的大写字母前插下划线
    re.sub("([a-z0-9])([A-Z])", r"\1_\2", value)   # 小写/数字后的大写字母前插下划线
    value.lower()

两处容易写错的就在这里：`UInt64MultiArray` → `u_int64_multi_array`（`U` 与 `Int64` 是两个词），
`PointCloud2` → `point_cloud2`（数字不开新词）。规则由 `astra_idl.idl_header_name` 用表格钉住。

- 消费者写的就是它要的类型：`#include "sensor_msgs/msg/imu.hpp"`。include 根仍是**生成目录**
  （构建树里 `ASTRA_IDL_HEADER_DIRS`，安装后是 `<prefix>/include`），不额外加一层前缀；
  从 ROS 2 移植的程序，`#include` 一行可以逐字照抄。
- 生成头之间的 `#include` 走同一个函数（`header_name_of()`），所以成员类型的头自动跟着改名，
  没有任何手写的 include 串。
- 头文件守卫仍按拍平名生成（`ASTRA_SENSOR_MSGS_MSG_IMU_HPP_`）：它与文件路径无关，只保证唯一。
- **不跟着变的**：`<stem>_types.cc`、`<stem>_type_support.cc`、类型注册表 `types/*.json`、
  `dds/` 下 idlc 写的 C 头（`<stem>.h`）。它们是编译单元/数据文件，不是用户 include 的路径。

## 4. 类型名与类型信息

- type_name = IDL 全限定名（:: 分隔），与 DDS Topics 的命名习惯一致。
- Cyclone：用 idlc -l c 生成的 dds_topic_descriptor_t（含 TypeObject），dds_create_topic 直接使用。
- Fast DDS：由 TypeDescriptor 构造 DynamicPubSubType 或通用 TopicDataType；TypeObject 必须与 Cyclone 侧同源，
  否则跨后端类型匹配会失败（S3 验收项之一）。
- **不再有 schema_hash**：兼容性判断交给 XTypes（@appendable 默认）。信封里的 hash 字段随 S3 退场。

## 5. 编码规则（S2 必须实现的最小集）

| 情形 | 规则 |
|---|---|
| @final / @appendable | XCDR1 紧排（按类型自然对齐）；两者线格式相同，差别在兼容性判定 |
| @mutable | 需 EMHEADER + 长度前缀；**S2 不支持**，生成器遇到直接报错要求改成 final/appendable |
| @optional | XCDR1 下以 member header 表示存在性；S2 支持，须与 Cyclone 字节一致 |
| string | 4 字节长度（含结尾终止符）+ UTF-8 字节 |
| sequence<T> | 4 字节元素个数 + 紧排元素 |
| 枚举 | 按底层整型编码（默认 int32） |
| 联合体 | discriminator + 分支 |

**一致性判据**：同一类型、同一值，我们的编解码结果必须与 Cyclone 的序列化逐字节相同
（现有 wire_codec 已用同样方法验证过信封）。

## 6. 冻结与变更纪律

- 本文的 FieldDescriptor / TypeDescriptor 是**内部 ABI**：只允许在 S2/S3 期间尾部追加字段，不允许改语义。
- 任何破坏它的改动，必须先改本文并在 docs/03-decisions.md 追加一条 ADR。
- 本文不覆盖：服务/动作类型、DDS 键与实例状态、内容过滤 —— 属后续阶段。
## 7. 冻结后的追加（S1 交付时发现，2026-12-05）

### 7.1 `FieldDescriptor.element_kind`（尾部追加，S2 起生效）

原契约里 `element` 是 `const TypeDescriptor*`，而**标量没有描述符**，所以 `sequence<float>` / `float[4]`
的"元素是 float"在 schema 表里不可达——S2 的编码器无法只靠表解码标量序列。按 §6 的"尾部追加"规则补一行：

    struct FieldDescriptor
    {
        const char* name;
        uint32_t id;
        FieldKind kind;
        bool is_optional;
        int32_t bound;
        const TypeDescriptor* element;   // 复合元素类型；标量元素为 nullptr
        const TypeDescriptor* next;      // map 的 value 类型
        FieldKind element_kind;          // 新增：元素的 FieldKind（标量与复合都填）
    };

语义：当 `kind` 是 `kSequence`/`kArray`/`kMap` 时，`element_kind` 描述元素（map 为 key）类型；
若元素是复合类型（`kStruct`/`kEnum`/`kUnion`），`element_kind` 填对应类别且 `element` 指向其描述符；
其它 `kind` 下 `element_kind` 无意义，填 `kBool` 占位即可。
**生成器与测试必须在同一次改动里补上**（golden 随之更新）。

### 7.2 `@id` 唯一性规则

生成器遇到重复 id（显式 `@id` 与隐式序号撞号）必须**报错退出**，报错含文件:行与冲突的两个成员名，
而不是生成一张自相矛盾的表。原因：S2 之后 id 会参与编码/兼容性判断，撞号的表是静默错误。

### 7.3 分层记录

`astra_idl` 从本阶段起有**构建期**依赖：vendored Cyclone 的 `libcycloneddsidl`（仅 `idl_frontend.cc`）。
它不进运行时依赖，也不进 deb 的 `Depends`；`docs/00-system-architecture.md` 的依赖矩阵已补注。