# golden/ —— 生成器输出的基准文件

这里的 `.astra.hpp/.cc` **不是手写代码**，是 `astra_gen` 的逐字节输出基准，
由 CTest `astra_idl.gen_cli` 断言"生成器输出 == 这些文件"。

## 为什么不能格式化它们

本目录有 `.clang-format`（`DisableFormat: true`），防止 IDE / clang-format 改动它们。
原因：一旦被格式化，测试就会失败，而且**无法通过改生成器来修好** ——
clang-format 的换行与对齐（例如长实参列表的续行位置）取决于整行宽度，
靠字符串模板精确复现是不现实的。

## 如何更新

```bash
# 1) 造 fixture descriptor（与 test_gen_cli.cc 的 run_generator 一致）
protoc --descriptor_set_out=/tmp/fixture.pb --include_imports \
  -I astra_idl/test/proto \
  astra_idl/test/proto/{vehicle_state,header,enum_only,no_package}.proto
# 2) 重新生成
<build>/astra_idl/astra_gen /tmp/fixture.pb /tmp/golden_out
# 3) 覆盖基准（只在**有意**改动生成格式时做）
cp /tmp/golden_out/* astra_idl/test/golden/
```

提交前请确认 `ctest -R astra_idl` 全绿。
