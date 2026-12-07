# astra_rclpy

astra_rcl C ABI 之上的 Python 客户端，对标 `rclpy`。设计文档：`docs/design/astra_rclpy.md`。

```python
import astra_rclpy as astra
from chatter import Chatter          # astra_idl_gen --python-out 生成的类

astra.init(domain_id=42, backend="fastrtps")
node = astra.create_node("talker")
pub = node.create_publisher(Chatter, "/chatter", 10)
pub.publish(Chatter(content="hello", count=1))
astra.spin(node)
```

## 构成

| 文件 | 作用 |
|---|---|
| `rcl.py` | ctypes 直连 `libastra_rcl.so`（惰性 dlopen），C ABI 的一比一镜像 |
| `registry.py` | 读安装好的类型注册表（`share/astra/types/*/index.json`） |
| `codec.py` | schema 驱动的 XCDR1 **编码 + 解码**（与 `astra_typesupport` 逐字节一致） |
| `message.py` | 生成的消息类的基类（`to_dict`/`from_dict`/`encode`/`decode`/反射） |
| `qos.py` | `QoSProfile` 与 rclpy 命名的三个策略枚举 |
| `node.py` | `Context` / `Node` / `Publisher` / `Subscription` / `Timer` |
| `executor.py` | `Executor` / `SingleThreadedExecutor` / `MultiThreadedExecutor` / `spin` |

## 安装与使用

```bash
# 随整个栈安装（deb 或 cmake --install）到 <prefix>/share/astra/python/astra_rclpy
export PYTHONPATH=<prefix>/share/astra/python:$PYTHONPATH
python3 -c "import astra_rclpy; print(astra_rclpy.__version__)"
```

`import astra_rclpy` 本身不加载中间件：只有 `Context`（或 `library_path()`）才会 `dlopen`  `libastra_rcl.so`，
所以只做离线编解码的进程不需要装运行时。

## 消息类从哪来

```bash
astra_idl_gen -o /tmp/chatter -I examples/python --python-out /tmp/chatter/py \
    --python-module chatter examples/python/chatter.idl
PYTHONPATH=/tmp/chatter/py python3 examples/python/talker.py --count 3
```

## 测试

```bash
ctest --test-dir build -R '^astra_rcl(py)?\.' --output-on-failure
```

| 用例 | 覆盖 |
|---|---|
| `astra_rcl.publish_serialized` | C 层字节通路与类型守卫 |
| `astra_rclpy.python_codec` / `.python_registry` / `.python_message` | 编解码、注册表、生成类的形状 |
| `astra_rclpy.python_cross_language` | C++ ↔ Python **双向**一致（含字节完全相同） |
| `astra_rclpy.python_node` | 真实中间件上的收发、定时器、图查询、错误路径 |
| `astra_rclpy.python_examples` | `examples/python/{talker,listener}.py` 两进程 |
