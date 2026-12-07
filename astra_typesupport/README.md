# 类型支持

## 1. 定位

消息类型支持和数据转换。
消息类型支持、序列化、反序列化、类型注册
负责运行时消息类型支持，包括序列化、反序列化、类型注册、类型描述和类型适配。
astra_idl 解决的是消息如何定义和生成；astra_typesupport 解决的是消息在 Astra 运行时如何被识别、序列化和传输。

## 2. 主要职责

| 功能        | 具体内容                     |
|-----------|--------------------------|
| 类型注册      | 注册和查询消息类型                |
| 类型识别      | 类型名称、类型 ID               |
| 类型描述      | Schema、Descriptor        |
| 序列化       | IDL 生成类型 → XCDR1 字节      |
| 反序列化      | XCDR1 字节 → IDL 生成类型      |
| 类型适配      | IdlTypeSupportOps 表 → TypeSupportPtr（S6 起唯一路径） |
| Schema 管理 | 版本、Hash、兼容性检查            |

> **已退场（D22）**：本模块曾同时支持 protobuf（`ProtobufTypeSupport` 模板 + `google::protobuf::Message`）
> 与 IDL 两条路径；S6-2 删除 protobuf 路径后，消息定义只有 IDL 一种
> （`docs/03-decisions.md` D22）。下面关于"统一类型支持接口"的描述仍然是本模块的核心契约，
> 但它的唯一实现是 `astra/typesupport/idl_type_support_bridge.hpp` 的 IDL 适配器。

统一类型支持接口（运行时持有的擦除句柄；用户侧编解码器是类模板
`astra::typesupport::TypeSupport<T>`，`docs/03-decisions.md` D23）：

```c++
class TypeSupportHandle
{
public:
    virtual ~TypeSupportHandle() = default;

    virtual std::string type_name() const = 0;

    virtual bool serialize(
        const void* message,
        std::vector<uint8_t>& buffer) const = 0;

    virtual bool deserialize(
        const std::vector<uint8_t>& buffer,
        void* message) const = 0;
};
```