# loglib

通用多线程异步日志组件（C++11 / Linux），面向嵌入式现场日志场景。

> 当前完成 Step 3 有界异步队列：业务线程格式化日志后放入有界队列，后台 worker 批量取出并写入 64KB 输出缓冲区；支持 `Block`、`Discard` 两种队列满策略和 `droppedCount()`。当前队列使用 `std::deque<std::string>`，尚未换成 RingBuffer，也没有滚动归档和崩溃处理。

## 构建与测试

在 Ubuntu 的 `loglib/` 目录执行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

验收标准是 `100% tests passed, 0 tests failed out of 6`。六条测试覆盖日志格式、默认 `stderr`、64KB 输出缓冲区、4 线程 Block 反压、后台自动写日志和 Discard 丢弃计数。

## 验证记录

测试环境：Ubuntu 24.04、GCC 13.3.0、Valgrind 3.22.0。

- Debug CTest：6/6 通过。
- ASan + UBSan：6/6 通过，无 Sanitizer 报告。
- TSan：6/6 通过，无数据竞争报告（本机需用 `setarch "$(uname -m)" -R ...` 运行）。
- Valgrind：六条测试均为 0 errors，退出时 0 bytes in use。
- Step 2 阶段的反例（旧同步实现，只在 `/tmp` 副本中删去 `lock_guard`，不提交）：TSan 报告 3 个 data race；一次运行中测试只得到 1580/4000 行，并报告 69 条坏行、3105 个计数异常。

## 特性进度

按路径 B 的编号推进；SPSC、benchmark 和工程化是后面的收尾/增项。

- [x] Step 0：仓库骨架、CMake/CTest 空壳、环境自检与 CI
- [x] Step 1：最简同步日志
- [x] Step 2：线程安全（mutex + 缓冲批量写）
- [x] Step 3：有界异步队列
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

### Step 3 初步测量（最终 benchmark 待补）

- 环境：Ubuntu 24.04 虚拟机（VMware），4 个在线逻辑 CPU，Intel i9-13900HX，每核 1 线程，GCC 13.3.0。
- 构建：`g++ -std=c++11 -O2 -pthread`。
- 负载：`LOG_INFO` 输出到 `/dev/null`；`OverflowPolicy::Block`，队列容量 1000000 条；预热 2000 条；单线程 100000 条，4 线程各 50000 条；重复 3 次。
- 计时只覆盖 `LOG_INFO` 调用循环，最后的 `flush()` 不计时；不包含程序启动、初始化和预热。

| 指标 | 3 次结果 |
| --- | --- |
| 单线程每次平均 | 850.2 / 899.4 / 1074.5 ns；均值 941.4 ns，中位数 899.4 ns |
| 4 线程聚合折算 | 681.4 / 696.1 / 697.1 ns/条 |
| 4 线程每线程平均 | 2434.4 / 2517.4 / 2479.5 ns/次，约 2.48 µs/次 |
| 4 线程总吞吐 | 1.47 / 1.44 / 1.43 Mlog/s |

说明：

- “4 线程聚合折算”是总墙钟时间除以 200000 条，用于吞吐比较，**不是**单个业务线程调用一次 `LOG_INFO` 的延迟。
- 4 个线程各写 50000 条，按每个线程自己的计时，平均约 2.48 µs/次，未达到每个调用者小于 1 µs 的目标。
- 单线程均值低于 1 µs，但三次中有一次为 1074.5 ns，因此不能称为稳定达标。
- 当前每条日志仍需要构造 `std::string` 并做堆分配，并且所有生产者共用一把队列锁；这是后续 RingBuffer 和锁竞争优化的依据。

复现命令（在 `loglib/` 下执行）：

```bash
g++ -std=c++11 -O2 -pthread \
    -I include src/log.cpp tools/bench_async.cpp \
    -o /tmp/loglib_bench_async
for i in 1 2 3; do
    /tmp/loglib_bench_async
done
```

## 已知限制

当前实现（Step 3）：

- 业务线程仍要格式化并构造 `std::string`，每条日志都有一次堆分配；还不是固定内存、热路径零分配。
- 队列容量 `queueMaxSize` 按记录条数计，不是按字节；默认 8192 条。队列长度有上限，但元素是变长字符串。
- 默认的 `Block` 策略在队列满时阻塞业务线程；`Discard` 不阻塞但会丢日志，丢多少由 `droppedCount()` 累计，重新 `init` 不会清零。
- `log()` 内部做级别过滤，被过滤日志的参数表达式仍会被求值。
- 消息正文缓冲为 1024 字节，完整记录缓冲为 2048 字节；超长会截断，没有丢弃统计。
- `FATAL` 只是级别名称，不会终止进程。
- 只有一个只追加的文件，没有滚动，也没有崩溃安全。
- `init()` 会先 `flush()` 已入队的记录再切换文件，应尽量在启动日志线程前调用。若在持续并发写日志时重设，切换期间到达的少量记录写到旧文件还是新文件取决于 worker 时序。
- `flush()` 等待调用时已经接受的记录全部写完，再对自定义文件执行 `fsync`；不包含之后才接受的记录，也不保证多个生产者之间的输出顺序。
- 4 线程下每个生产者平均调用耗时约 2.48 µs，尚未达到 1 µs 的目标；详见性能表。

后续 Step 还会涉及的边界（TODO）：容量/丢弃策略的后果、SPSC 只能单产单消、崩溃处理是 best-effort、滚动不是断电事务。

## 环境备注

- TSan 在当前 Ubuntu 24.04 虚拟机上直接运行会报 `FATAL: ThreadSanitizer: unexpected memory mapping`。使用 `setarch "$(uname -m)" -R <命令>` 运行后可正常通过冒烟。这是当前内核 ASLR 与 TSan 运行时的兼容性问题，不是日志代码的并发错误。
