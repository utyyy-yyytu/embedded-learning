
## 项目索引

- [loglib](loglib/)：通用多线程异步日志组件（C++11 / Linux）。面向嵌入式现场日志场景，按路径 B 完成同步日志 → 有界异步 RingBuffer → 滚动归档 → 崩溃安全，并包含 SPSC 无锁对照与 spdlog benchmark；构建、测试和各阶段说明见子项目 README。