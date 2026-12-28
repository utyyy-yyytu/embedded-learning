# loglib

通用多线程异步日志组件（C++11 / Linux），面向嵌入式现场日志场景。

> 当前完成 Step 1 最简同步日志：支持日志级别过滤、格式化、写入文件、默认写 `stderr` 和显式 `fsync`。当前没有线程安全、异步队列、滚动归档和崩溃处理。

## 构建与测试

在 Ubuntu 的 `loglib/` 目录执行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

验收标准是 `100% tests passed, 0 tests failed out of 2`。两条测试分别覆盖主要日志行为和未初始化时默认写 `stderr`；它们仍只验证单线程功能，不代表线程安全。

此外，ASan+UBSan 构建下 CTest 2/2 通过，Valgrind 对两个测试均报告 0 errors、退出时 0 bytes in use。

## 特性进度

按路径 B 的编号推进；SPSC、benchmark 和工程化是后面的收尾/增项。

- [x] Step 0：仓库骨架、CMake/CTest 空壳、环境自检与 CI
- [x] Step 1：最简同步日志
- [ ] Step 2：线程安全（mutex + 缓冲批量写）
- [ ] Step 3：有界异步队列
- [ ] Step 4：有界 RingBuffer，固定内存、热路径零分配
- [ ] Step 5：按大小滚动归档
- [ ] Step 6：`sigaction` 崩溃安全与 core dump
- [ ] v4.1：SPSC 无锁对照与 acquire/release 内存序
- [ ] 收尾：benchmark vs spdlog
- [ ] 收尾：CMake/ctest/Sanitizer/Valgrind/GitHub Actions/README 完整交付

## 架构图

> TODO（Step 3-6 完成后回填）：业务线程 → 有界队列 → 后台线程 → 文件滚动；另画崩溃信号路径。
>
> 当前可看：[项目思维导图](docs/project-mindmap.md)

## 性能表

> TODO（benchmark Step 后回填）：测试环境、负载、线程数、消息大小、重复次数、p50/p99、吞吐、CPU、原始数据位置。

## 已知限制

当前实现（Step 1）：

- 没有锁，不能多线程同时调用日志接口或与 `init()` 并发；Step 2 解决。
- 调用线程同步完成格式化和 `write()`；写入慢会拖慢调用线程。
- 消息正文缓冲为 1024 字节，完整记录缓冲为 2048 字节；超长会截断，没有丢弃统计。
- 级别过滤在 `log()` 内部，被过滤日志的参数表达式仍会被求值。
- `FATAL` 只是级别名称，不会终止进程。
- 日志文件只会追加，没有滚动；`init()` 切换文件前也不会自动 `fsync` 旧文件。

后续 Step 还会涉及的边界（TODO）：容量/丢弃策略的后果、SPSC 只能单产单消、崩溃处理是 best-effort、滚动不是断电事务。

## 环境备注

- TSan 在当前 Ubuntu 24.04 虚拟机上直接运行会报 `FATAL: ThreadSanitizer: unexpected memory mapping`。使用 `setarch "$(uname -m)" -R <命令>` 运行后可正常通过冒烟。这是当前内核 ASLR 与 TSan 运行时的兼容性问题，不是日志代码的并发错误。
