# Clock

## 1. 定位

统一时间抽象模块。

这个模块非常重要，因为通信中间件不只是需要获取系统时间，还需要处理不同时间源。
系统时间、稳态时钟、仿真时钟、时间源抽象

## 2. 主要职责

| 功能               | 具体内容     |
|------------------|----------|
| System Clock     | 系统时钟     |
| Steady Clock     | 单调时钟     |
| ROS-like Clock   | 可切换的逻辑时钟 |
| Simulation Clock | 仿真时间     |
| Timestamp        | 时间戳表示    |
| Clock Source     | 时间源抽象    |
| Time Conversion  | 时间单位转换   |
| Clock Event      | 时间源变化通知  |