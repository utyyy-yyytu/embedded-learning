# loglib

通用多线程异步日志组件（C++11 / Linux），面向嵌入式现场日志场景。

> 当前完成 Step 6 崩溃安全：安装 `SIGSEGV`、`SIGABRT`、`SIGFPE`、`SIGBUS` 的 `sigaction` 处理器；handler 只用 `write` 写 `[崩溃] 信号 <编号>` 和当前 64KB 缓冲快照，再恢复默认处置并重新触发信号生成 core。崩溃处理是最佳努力（best-effort），不获取锁、不分配内存，也不保证抢救 RingBuffer 中尚未读出的记录。

## 构建与测试

在 Ubuntu 的 `loglib/` 目录执行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

验收标准是 `100% tests passed, 0 tests failed out of 12`。十二条自动测试覆盖日志格式、默认 `stderr`、64KB 输出缓冲、4 线程 Block 反压、后台自动写日志、Discard 丢弃计数、RingBuffer 四个场景，以及滚动连续性和旧档清理。崩溃 demo 是单独运行的手工验收，不计入 CTest 的 12 条。

## 验证记录

测试环境：Ubuntu 24.04、GCC 13.3.0、Valgrind 3.22.0。

- Debug CTest：12/12 通过。
- ASan + UBSan：12/12 通过，无 Sanitizer 报告。
- TSan：12/12 通过，无数据竞争报告（本机需用 `setarch "$(uname -m)" -R ...` 运行）。
- Valgrind：12 个 CTest 场景均为 0 errors，退出时 0 bytes in use。
- 滚动 `continuity`：文件阈值 1MiB，写 5000 条带 900 字节填充的记录，出现多个 `app.log.*` 归档；按归档名排序并接上活动文件后，`ROT` 序号从 0 到 4999 连续、无缺失和重复。
- 滚动 `cleanup`：阈值 64KiB、最多保留 2 个归档，写 1000 条带 512 字节填充的记录；最终归档数量正好为 2，最旧保留归档的首条序号大于 0，说明更旧的归档确实被删除。
- 手工崩溃验收（普通 Debug 构建，`-g -O0`）：
  - 运行 `crash_demo` 后退出码为 `139`（128 + SIGSEGV）；
  - `app.log` 保留崩溃前的两条正常日志，并追加 `[崩溃] 信号 11`；
  - 生成 `core.3754`（约 10MB）；
  - `gdb -batch -ex bt` 显示 `Program terminated with signal SIGSEGV`，栈顶为 `main` 的 `loglib/tools/crash_demo.cpp:23`，即 `*p = 42;`；
  - 验收后已将临时修改的 `/proc/sys/kernel/core_pattern` 恢复为原来的 apport 配置。
- Step 2 阶段的无锁反例（旧同步实现，只在 `/tmp` 副本中删去 `lock_guard`，不提交）：TSan 报告 3 个 data race；一次运行中测试只得到 1580/4000 行，并报告 69 条坏行、3105 个计数异常。

## 特性进度

按路径 B 的编号推进；SPSC、benchmark 和工程化是后面的收尾/增项。

- [x] Step 0：仓库骨架、CMake/CTest 空壳、环境自检与 CI
- [x] Step 1：最简同步日志
- [x] Step 2：线程安全（mutex + 缓冲批量写）
- [x] Step 3：有界异步队列
- [x] Step 4：有界 RingBuffer，固定内存、热路径零分配
- [x] Step 5：按大小滚动归档
- [x] Step 6：`sigaction` 崩溃安全与 core dump
- [ ] v4.1：SPSC 无锁对照与 acquire/release 内存序
- [ ] 收尾：benchmark vs spdlog
- [ ] 收尾：CMake/ctest/Sanitizer/Valgrind/GitHub Actions/README 完整交付

## 架构图

正常路径（Step 5/6）：业务线程 → RingBuffer（默认 1MiB，Block / Discard）→ worker → 64KB 输出缓冲 → 活动文件；达到阈值时 worker 归档并重开活动文件。

崩溃路径（Step 6）：SIGSEGV / SIGABRT / SIGFPE / SIGBUS → signal handler（不加锁）→ `write` 崩溃标记和当前输出缓冲 → `raise` → core dump。

> TODO（收尾时补完整图）：把滚动归档、信号路径和 SPSC 对照统一画入架构图。
>
> 当前可看：[项目思维导图](docs/project-mindmap.md)

## 崩溃安全

- `Logger` 构造时用 `sigaction` 为 `SIGSEGV`、`SIGABRT`、`SIGFPE`、`SIGBUS` 安装 handler，标志为 `SA_SIGINFO | SA_RESETHAND`，并在 handler 期间用 `sigfillset` 屏蔽其它信号。
- handler 只做异步信号安全的操作：`write`、手写十进制编号转换、`raise`；没有 `printf`/`snprintf`、`new`/`malloc`、mutex 或 `std::string`。
- 崩溃状态保存在：
  - `volatile sig_atomic_t g_crashFd`：当前输出 fd；
  - `volatile sig_atomic_t g_crashBufUsed`：当前 64KB 输出缓冲里的有效字节数；
  - `g_crashBuffer`：指向 `buffer_` 的固定地址。
- `init()`、`rotateLocked()` 切换 fd 时更新 `g_crashFd`；`appendRecordLocked()` 每追加一段更新 `g_crashBufUsed`，`flushBufferLocked()` 写完清零。
- 若 `g_crashFd < 0`（例如正在切换文件的短暂窗口），handler 会尝试写 `STDERR_FILENO`。
- handler 写完标记和缓冲快照后调用 `raise(sig)`；`SA_RESETHAND` 已把处置恢复为默认值，handler 返回后进程按默认动作终止并生成 core（前提是系统的 core 设置允许）。
- 手工复现命令（在 `loglib/` 下）：

  ```bash
  g++ -std=c++11 -g -O0 -fno-omit-frame-pointer \
      -Wall -Wextra -Wpedantic -pthread -I include \
      src/ring_buffer.cpp src/log.cpp tools/crash_demo.cpp \
      -o /tmp/loglib_crash_demo
  ```

  运行前需要 `ulimit -c unlimited`。本机的 `core_pattern` 原本是 apport 管道，验收时临时改为 `core.%p`，验收后已恢复。

## 滚动归档

- `init()` 的完整参数顺序为：`file, level, policy, ringCapacityBytes, maxFileSizeBytes, maxBackupFiles`，新增后两个参数都有默认值。
- 达到阈值后的顺序：先 `flushBufferLocked()` 清空输出缓冲，再 `fsync`、`close`，把旧文件重命名为 `app.log.YYYY-MM-DD_HH-MM-SS-NNNNNN`，然后重新打开 base path 作为活动文件。
- 归档名末尾的六位序号用于同一秒内多次滚动时避免重名；序号只在滚动时递增。
- 清理使用 `glob(basePath + ".*")`，按文件名排序后只保留最新的 `maxBackupFiles` 个；活动文件不参与这个数量。
- 滚动只发生在 worker 线程；`flush()` 的字节等待包含对应批次的滚动检查，所以它返回时该批次的归档已经完成。
- 大小检查在每块缓冲写出之后调用 `fstat`；阈值是触发条件，文件可超出阈值最多一个读块（≤64KB）。

## 性能表

### Step 3 → Step 4 入队开销（Step 5/6 尚未重新计时）

环境：Ubuntu 24.04 虚拟机（VMware），4 个在线逻辑 CPU，Intel i9-13900HX，每核 1 线程，GCC 13.3.0。

负载：`LOG_INFO` 输出到 `/dev/null`；`OverflowPolicy::Block`；预热 2000 条；单线程 100000 条，4 线程各 50000 条；重复 3 次。计时只覆盖 `LOG_INFO` 调用循环，最后的 `flush()` 不计时。Step 3 的队列容量设为 1000000 条，Step 4 的 RingBuffer 容量设为 32MiB，均避免在计时期间因容量不足而阻塞；默认 RingBuffer 容量是 1MiB。

| 指标 | Step 3 均值 | Step 4 均值 | 变化 |
| --- | --- | --- | --- |
| 单线程 ns/次 | 941.4 | 777.7 | -17.4% |
| 4 线程聚合折算 ns/条 | 691.5 | 714.4 | +3.3% |
| 4 线程每线程平均 ns/次 | 2477.1 | 2804.6 | +13.2% |
| 4 线程总吞吐 Mlog/s | 1.45 | 1.40 | -3.2% |

说明：

- “4 线程聚合折算”是总墙钟时间除以 200000 条，用于吞吐比较，**不是**单个业务线程调用一次 `LOG_INFO` 的延迟。
- Step 4 单线程三次都低于 1µs，均值比 Step 3 降低约 17.4%，符合去掉每条日志 `std::string` 堆分配的预期。
- 4 线程每个调用者平均约 2.80µs，仍高于 1µs 目标，比 Step 3 的约 2.48µs 更慢；总吞吐也略降。从代码路径看，Step 4 在 RingBuffer 锁内复制整条约 70–80 字节的记录，锁持有时间比移动字符串指针更长；这是代码分析，尚未用 CPU profiler 证实。
- Step 5 只在 worker 的每个读块后增加文件大小检查，Step 6 只增加崩溃状态发布；都没有改变 `LOG_INFO` 的生产者热路径，本轮未重新跑入队基准。最终会与 spdlog 一起统一重测，并补 p50/p99。

复现命令（在 `loglib/` 下执行）：

```bash
g++ -std=c++11 -O2 -pthread \
    -I include src/ring_buffer.cpp src/log.cpp tools/bench_async.cpp \
    -o /tmp/loglib_bench_async
for i in 1 2 3; do
    /tmp/loglib_bench_async
done
```

## 已知限制

当前实现（Step 6）：

- 崩溃 handler 用普通内存读写读取输出缓冲快照，最多只能抢救 64KB `buffer_` 中尚未写出的字节；**RingBuffer 中尚未被 worker 读出的记录不会进入崩溃转储**。若崩溃时 fd 正在切换，可能只能退化写到 `stderr`。
- handler 与 worker 可能同时操作缓冲，崩溃快照可能包含重复或截断的部分记录；这是无锁 best-effort 的代价。
- 信号处理只覆盖 `SIGSEGV`、`SIGABRT`、`SIGFPE`、`SIGBUS`，不处理 `SIGTERM`/`SIGINT` 优雅退出，也没有备用的信号栈来处理栈溢出；`SIGKILL` 不可捕获。
- `Logger` 构造时会安装这些 handler，并覆盖进程原有的对应 handler；目前没有保存和恢复旧的处置。
- core 是否生成取决于 `ulimit -c`、`kernel.core_pattern` 和系统策略；本机验证时临时把 `core_pattern` 从 apport 管道改成了 `core.%p`，验证后已恢复。
- 崩溃转储不保证“所有已提交日志”都存在：只有已经写入 fd 或仍在 64KB 输出缓冲中的记录有机会保留。
- 热路径不再构造 `std::string` 或 `std::deque` 元素，但 `log()` 仍在业务线程完成时间格式化与 `vsnprintf`；单线程 3 次均值约 0.78µs，4 线程每个调用者约 2.80µs。
- RingBuffer 的容量单位是字节，默认 1MiB，且 `init()` 要求至少 2048 字节；原来的 `queueMaxSize`（按记录条数）参数和对应的 `queueMaxSize_` 成员已删除。
- `init()` 会先 `flush()` 旧队列，再在 RingBuffer 为空时调整容量；应在启动日志线程前调用。若调整时仍有数据，`init()` 会报错并保留原配置。
- 默认 `Block` 在空间不足时阻塞生产者；`Discard` 直接拒绝新记录并累计 `droppedCount()`，重新 `init` 不清零。
- `log()` 内部做级别过滤，被过滤日志的参数表达式仍会被求值。
- 消息正文缓冲为 1024 字节，完整记录缓冲为 2048 字节；超长会截断，没有丢弃统计。
- `FATAL` 只是级别名称，不会终止进程。
- `flush()` 等待调用时已经成功写入 RingBuffer 的字节全部由 worker 写出，再对自定义文件执行 `fsync`；不包含之后新写入的记录，也不保证多个生产者之间的输出顺序。
- 滚动阈值按实际文件大小检查，但检查点在每块输出之后，所以单个归档可以比阈值多至一个 64KB 读块。
- 归档清理的 glob 模式是 `basePath + ".*"`；同目录中如果存在其他前缀相同的文件，也可能被当成归档参与计数和删除。
- 归档使用 `rename` 和重新 `open`，这两个操作不是一个事务；崩溃或掉电可能落在两者之间，当前仍不是断电事务。

后续待做：SPSC 无锁对照、benchmark vs spdlog，以及最终工程化收尾。

## 环境备注

- TSan 在当前 Ubuntu 24.04 虚拟机上直接运行会报 `FATAL: ThreadSanitizer: unexpected memory mapping`。使用 `setarch "$(uname -m)" -R <命令>` 运行后可正常通过冒烟。这是当前内核 ASLR 与 TSan 运行时的兼容性问题，不是日志代码的并发错误。
