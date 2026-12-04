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
| 序列化       | Protobuf Message → Bytes |
| 反序列化      | Bytes → Protobuf Message |
| 类型适配      | 将不同消息表示映射到统一接口           |
| Schema 管理 | 版本、Hash、兼容性检查            |
| 类型支持插件    | 不同消息类型系统的适配              |

建议抽象出统一的类型支持接口：

```c++
class TypeSupport
{
public:
    virtual ~TypeSupport() = default;

    virtual std::string type_name() const = 0;

    virtual bool serialize(
        const void* message,
        std::vector<uint8_t>& buffer) const = 0;

    virtual bool deserialize(
        const std::vector<uint8_t>& buffer,
        void* message) const = 0;
};
```