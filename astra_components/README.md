# 组件管理

## 1. 定位

节点组件化和动态加载系统。
组件注册、动态加载和组件容器

## 2. 主要职责：

- 组件注册。
- 组件导出。
- 动态库加载。
- 动态库卸载。
- 组件实例创建。
- 组件实例销毁。
- 组件容器。
- 组件生命周期管理。
- 组件加载参数传递。

详细设计见 [docs/design/astra_components.md](../docs/design/astra_components.md)。交付布局：

```text
astra_components/
├── include/astra/components/
│   ├── component.hpp            # 生命周期
│   ├── component_registry.hpp   # 进程级注册表 + ASTRA_REGISTER_COMPONENT
│   ├── component_loader.hpp     # 插件 ABI 与动态加载
│   ├── component_container.hpp  # 容器
│   ├── exceptions.hpp
│   └── components.hpp           # 汇总头
└── src/
```

典型使用方式：

```text
astra_component_container
       |
       +---- Load Component A
       |
       +---- Load Component B
       |
       +---- Load Component C
```

**注意：组件系统是可选功能，普通节点程序不应该依赖组件加载机制才能运行。**