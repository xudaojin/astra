# golden/idl/ —— IDL 生成路径的基准文件

这里的 `.hpp` / `.cc` **不是手写代码**，是 `idl_msgs_gen` 的逐字节输出基准，
由 CTest `astra_idl.idl_golden` 断言"生成器输出 == 这些文件"。

两批输入，各一批基准：

- 根目录：`spike/idl_first/status.idl`（S0 侦察的 `aos.status.msg` 迁移输入），
  生成 10 个文件：9 个类型头 + `status_types.cc`（schema 表）+ `status_type_support.cc`
  （TypeSupportPtr 适配的 ops 表，S6a 新增，见 `docs/design/astra_typesupport.md` §9.10）。
- `annotated/`：`astra_idl/test/idl/annotated.idl`（成员形状 fixture：`@id`、`@optional`、
  定长数组、枚举成员与枚举元素、`typedef`），生成 2 个类型头 + `annotated_types.cc` +
  `annotated_type_support.cc`。
  定长数组的 `{}` 默认成员初始化与 `FieldDescriptor::element_kind` 槽位（`docs/08-type-model.md`
  §7.1）在这批基准里可见；`status.idl` 没有定长数组，只有它看不出 `{}`。

## 为什么不能格式化它们

本目录沿用上级 `test/golden/.clang-format`（`DisableFormat: true`），
防止 IDE / clang-format 改动它们。一旦被格式化，
`astra_idl.idl_golden` 就会失败，而且**无法通过改生成器来修好** ——
clang-format 的换行与对齐取决于整行宽度，靠字符串模板精确复现是不现实的。

## 如何更新

    cmake --build <build> --target idl_msgs_gen
    <build>/astra_idl/idl_msgs_gen -o astra_idl/test/golden/idl spike/idl_first/status.idl
    <build>/astra_idl/idl_msgs_gen -o astra_idl/test/golden/idl/annotated astra_idl/test/idl/annotated.idl

头文件按命名空间分层，所以更新时旧的扁平文件（`aos_status_msg_*.hpp`）要先删掉，
否则 golden 目录会同时留着两套名字。生成器也会写 `types/`（注册表 JSON），
基准只收 `.hpp` / `.cc`，那份 JSON 不要提交进本目录。

只在**有意**改动生成格式（或有意改 `status.idl`）时做。提交前确认
`ctest -R astra_idl` 全绿。

## 这些文件长什么样

- `<命名空间路径>/<snake_case>.hpp`：一个类型的 C++ 结构体。目录是类型的命名空间，文件名是
  类型名的 rosidl snake_case 写法（`aos::status::msg::DeviceInfo` → `aos/status/msg/device_info.hpp`，
  见 `docs/08-type-model.md` §3.2）。内容（**没有** `using TypeSupport = ...` 成员别名，S6a 移除，
  D23 之后的原因是「不必要」——见 `docs/08-type-model.md` §3.1）+
  `extern const ::astra::typesupport::TypeDescriptor <Type>_descriptor;` +
  描述符的 ADL 访问器 `astra_idl_type_descriptor(const <Type>*)`
  （`astra::typesupport::TypeSupport<T>` 的默认构造经它取表）+
  ops 表的 `extern` 声明与访问器 `astra_idl_type_support_ops(const <Type>*)`。
- `*_types.cc`：上述类型的字段表与描述符**定义**，字段按 IDL 声明顺序
  （契约见 `docs/08-type-model.md` §2 与 §7.1 的 `element_kind`，实现说明见
  `docs/design/astra_idl.md` §9）。
