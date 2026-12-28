# loglib

通用多线程异步日志组件（C++11 / Linux），面向嵌入式现场日志场景。

> 当前完成 Step 2 线程安全（mutex + 缓冲批量写）：共享日志缓冲区由 `std::mutex` 保护，级别变量使用 `std::atomic`，多条记录先进入 64KB 缓冲区再批量写出。仍是同步日志，尚无后台线程、异步队列、滚动归档和崩溃处理。

## 构建与测试

在 Ubuntu 的 `loglib/` 目录执行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

验收标准是 `100% tests passed, 0 tests failed out of 4`。四条测试分别覆盖基本日志格式、未初始化时默认写 `stderr`、缓冲区行为和 4 线程并发写日志。

## 验证记录

测试环境：Ubuntu 24.04、GCC 13.3.0、Valgrind 3.22.0。

- Debug CTest：4/4 通过。
- ASan + UBSan：4/4 通过，无 Sanitizer 报告。
- TSan：4/4 通过，无数据竞争报告（本机需用 `setarch "$(uname -m)" -R ...` 运行）。
- Valgrind：四条测试均为 0 errors，退出时 0 bytes in use。
- 不加锁反例（只在 `/tmp` 副本中删去 `lock_guard`，不提交）：TSan 报告 3 个 data race；一次运行中测试只得到 1580/4000 行，并报告 69 条坏行、3105 个计数异常。

## 特性进度

按路径 B 的编号推进；SPSC、benchmark 和工程化是后面的收尾/增项。

- [x] Step 0：仓库骨架、CMake/CTest 空壳、环境自检与 CI
- [x] Step 1：最简同步日志
- [x] Step 2：线程安全（mutex + 缓冲批量写）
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

当前实现（Step 2）：

- 仍是同步日志：格式化在锁外，但向缓冲区追加、缓冲区满时的 `write()` 都在锁内；写入慢时其他线程要等锁。
- 缓冲区未满时，日志可能暂时留在内存中，直到缓冲区满、显式 `flush()` 或正常退出析构时写出；没有后台定时刷新。
- 消息正文缓冲为 1024 字节，完整记录缓冲为 2048 字节；超长会截断，没有丢弃统计。
- 级别过滤在 `log()` 内部，被过滤日志的参数表达式仍会被求值。
- `FATAL` 只是级别名称，不会终止进程。
- 日志文件只会追加，没有滚动；`init()` 切换文件前会刷出旧缓冲，但不会自动 `fsync` 旧文件。
- 线程之间的日志顺序不保证；保证单条记录完整、不丢、不重复（由并发测试覆盖）。
- 并发测试目前只覆盖 4 个线程同时 `log()`；`init()`、`flush()` 与日志并发虽有锁保护，但没有单独压测。

后续 Step 还会涉及的边界（TODO）：容量/丢弃策略的后果、SPSC 只能单产单消、崩溃处理是 best-effort、滚动不是断电事务。

## 环境备注

- TSan 在当前 Ubuntu 24.04 虚拟机上直接运行会报 `FATAL: ThreadSanitizer: unexpected memory mapping`。使用 `setarch "$(uname -m)" -R <命令>` 运行后可正常通过冒烟。这是当前内核 ASLR 与 TSan 运行时的兼容性问题，不是日志代码的并发错误。
