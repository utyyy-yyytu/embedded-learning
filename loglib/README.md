# loglib

通用多线程异步日志组件（C++11 / Linux），面向嵌入式现场日志场景。

> 路径 B 的阶段已完成：Step 1–6、SPSC 对照、spdlog 对照 benchmark 和工程化收尾。主日志路径仍是多生产者安全的 mutex + 条件变量 RingBuffer；另提供单生产者单消费者无锁 `SpscQueue` 作为对照，不替换主队列。崩溃处理仍是 best-effort：handler 只用 `write` 写标记和当前 64KB 缓冲快照，不获取锁、不分配内存。

## 构建与测试

在 Ubuntu 的 `loglib/` 目录执行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

验收标准是 `100% tests passed, 0 tests failed out of 13`。十三条自动测试覆盖日志格式、默认 `stderr`、64KB 输出缓冲、4 线程 Block 反压、后台自动写日志、Discard 丢弃计数、RingBuffer 四个场景、滚动连续性和旧档清理，以及 SPSC 队列的正确性。崩溃 demo 是单独运行的手工验收，不计入 CTest 的 13 条。

### CMake 选项

- `LOGLIB_ENABLE_ASAN=ON`：使用 `-fsanitize=address,undefined -fno-sanitize-recover=all` 并保留 frame pointer；
- `LOGLIB_ENABLE_TSAN=ON`：使用 `-fsanitize=thread` 并保留 frame pointer；
- 两个 sanitizer 选项互斥；
- `LOGLIB_BUILD_SPDLOG_BENCH=ON`：额外构建 `loglib_bench_vs_spdlog`，需要 `LOGLIB_SPDLOG_INCLUDE_DIR` 指向包含 `spdlog/spdlog.h` 的目录；
- GCC/Clang 下默认启用 `-Wall -Wextra -Wpedantic`。

```bash
# AddressSanitizer + UndefinedBehaviorSanitizer
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
    -DLOGLIB_ENABLE_ASAN=ON
cmake --build build-asan --parallel
ctest --test-dir build-asan --output-on-failure

# ThreadSanitizer（本机需借 setarch -R 规避 ASLR 兼容问题）
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
    -DLOGLIB_ENABLE_TSAN=ON
cmake --build build-tsan --parallel
setarch "$(uname -m)" -R ctest --test-dir build-tsan --output-on-failure
```

### 工具目标

默认构建还会生成：

- `loglib_bench_async`：完整 Logger 的入队开销基准；
- `loglib_spsc_bench`：mutex+cv / SPSC / 对齐 SPSC 的队列原语对照；
- `loglib_crash_demo`：故意空指针崩溃的手工验收程序。

可选的 spdlog 对照基准不把第三方源码放进仓库：

```bash
# 先在仓库外准备 spdlog v1.17.0
git clone --depth 1 --branch v1.17.0 \
    https://github.com/gabime/spdlog.git /tmp/spdlog-1.17.0

cmake -S . -B build-spdlog \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DBUILD_TESTING=OFF \
    -DLOGLIB_BUILD_SPDLOG_BENCH=ON \
    -DLOGLIB_SPDLOG_INCLUDE_DIR=/tmp/spdlog-1.17.0/include
cmake --build build-spdlog --target loglib_bench_vs_spdlog --parallel
```

GitHub Actions 的 `loglib CI` 运行 Debug CTest 和 `LOGLIB_ENABLE_ASAN=ON` 的 ASan+UBSan job；本地的 TSan 和 Valgrind 结果见下。

## 验证记录

测试环境：Ubuntu 24.04、GCC 13.3.0、Valgrind 3.22.0。

- Debug CTest：13/13 通过。
- ASan + UBSan（通过 `LOGLIB_ENABLE_ASAN=ON`）：13/13 通过，无 Sanitizer 报告。
- TSan（通过 `LOGLIB_ENABLE_TSAN=ON`）：13/13 通过，无数据竞争报告。
- Valgrind：13 个 CTest 场景均 0 errors，退出时 0 bytes in use。
- `test_spsc`：普通布局和 64 字节对齐布局都通过单线程 FIFO/满/空/回绕，以及一对生产者消费者各 20 万条的顺序与校验检查。
- `loglib_bench_vs_spdlog` 通过可选的 CMake 目标编译；spdlog 为 v1.17.0，commit `79524ddd08a4ec981b7fea76afd08ee05f83755d`。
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

按路径 B 的编号推进，全部完成。

- [x] Step 0：仓库骨架、CMake/CTest 空壳、环境自检与 CI
- [x] Step 1：最简同步日志
- [x] Step 2：线程安全（mutex + 缓冲批量写）
- [x] Step 3：有界异步队列
- [x] Step 4：有界 RingBuffer，固定内存、热路径零分配
- [x] Step 5：按大小滚动归档
- [x] Step 6：`sigaction` 崩溃安全与 core dump
- [x] v4.1：SPSC 无锁对照与 acquire/release 内存序
- [x] 收尾：benchmark vs spdlog
- [x] 收尾：CMake/ctest/Sanitizer/Valgrind/GitHub Actions/README 完整交付

## 架构图

```text
业务线程 1..N
  LOG_INFO()
    │  级别过滤；栈上格式化整条记录
    ▼
  RingBuffer（默认 1MiB；Block 或 Discard）
  buffer_ / head_ / tail_ / count_（head/tail/count 按 64B 对齐）
  mutex_ + notEmpty_ + notFull_
    │  worker::read()，每次最多 64KiB
    ▼
  worker 的 64KiB 输出缓冲 buffer_
    │  writeAll()
    ▼
  活动文件 app.log（默认参数）或 stderr
    │  fstat 大小 >= maxFileSize
    ▼
  app.log.YYYY-MM-DD_HH-MM-SS-NNNNNN
    │  glob(base + ".*")，按名排序
    ▼
  只保留最新 maxBackupFiles 个归档

崩溃路径（async-signal-safe）
  SIGSEGV / SIGABRT / SIGFPE / SIGBUS
    └─> crashSignalHandler
          ├─ write("\n[崩溃] 信号 <编号>\n")
          ├─ write(buffer_ 当前有效字节，最多 64KiB)
          └─ raise(sig) → 默认动作 → core dump

v4.1 对照（不进入主路径）
  producer ──release tail / acquire head──> SpscQueue ──> consumer
```

当前可看：[项目思维导图](docs/project-mindmap.md)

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

手工复现：

```bash
g++ -std=c++11 -g -O0 -fno-omit-frame-pointer \
    -Wall -Wextra -Wpedantic -pthread -I include \
    src/ring_buffer.cpp src/log.cpp tools/crash_demo.cpp \
    -o /tmp/loglib_crash_demo
```

运行前需要 `ulimit -c unlimited`。本机的 `core_pattern` 原本是 apport 管道，验收时临时改为 `core.%p`，验收后已恢复。

## 滚动归档

- `init()` 的完整参数顺序为：`file, level, policy, ringCapacityBytes, maxFileSizeBytes, maxBackupFiles`，后两个参数都有默认值。
- 达到阈值后的顺序：先 `flushBufferLocked()` 清空输出缓冲，再 `fsync`、`close`，把旧文件重命名为 `app.log.YYYY-MM-DD_HH-MM-SS-NNNNNN`，然后重新打开 base path 作为活动文件。
- 归档名末尾的六位序号用于同一秒内多次滚动时避免重名；序号只在滚动时递增。
- 清理使用 `glob(basePath + ".*")`，按文件名排序后只保留最新的 `maxBackupFiles` 个；活动文件不参与这个数量。
- 滚动只发生在 worker 线程；`flush()` 的字节等待包含对应批次的滚动检查，所以它返回时该批次的归档已经完成。
- 大小检查在每块缓冲写出之后调用 `fstat`；阈值是触发条件，文件可超出阈值最多一个读块（≤64KB）。

## 性能表

### Step 3 → Step 4 入队开销（Step 5/6、v4.1 与收尾改动未重新计时）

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
- Step 5 只增加滚动检查，Step 6 只增加崩溃状态发布，v4.1 不修改主日志路径，收尾只增加 cache line 对齐；都未重新跑这项入队基准。完整 Logger 的 p50/p99 目前**没有测**；有 p50/p99 的是下面单独的 SPSC 队列基准。
- 收尾给 RingBuffer 的 `head_`、`tail_`、`count_` 加了 `alignas(64)`；目前没有对这个改动做前后性能对比，不能声称它提高了吞吐。

复现：

```bash
cd /home/tips/embedded-learning/loglib
cmake --build build --target loglib_bench_async --parallel
for i in 1 2 3; do
    ./build/loglib_bench_async
done
```

## v4.1 SPSC 对照实验

新增内容：

- `include/spsc_queue.h`：模板 `SpscQueue<T, Capacity, CacheAligned>`；
- `tests/test_spsc.cpp`：FIFO、满/空、回绕、64 字节对齐以及 SPSC 并发顺序验证；
- `tests/spsc_bench.cpp`：队列原语基准。

### 设计

- 生产者只写 `tail_` 和对应槽位，消费者只写 `head_` 和读取对应槽位；
- 生产者用 `release` 发布 `tail_`，消费者用 `acquire` 观察 `tail_`，看到新消息后才读槽位；
- 消费者用 `release` 发布 `head_`，生产者用 `acquire` 观察 `head_`，确认槽位已消费后才可以覆盖；
- 自身计数器读取用 `relaxed`；
- `CacheAligned = true` 时，`buffer_`、`head_`、`tail_` 都按 64 字节对齐，以隔离生产者和消费者分别写入的两个原子变量。

主 `RingBuffer` 的 `head_`、`tail_`、`count_` 也已加 `alignas(64)`；这三个变量在 mutex 保护下，收益是否被锁开销掩盖没有实测，README 不把它当成绩。

SPSC 只允许一个生产者、一个消费者；主 Logger 是多生产者场景，因此 `SpscQueue` 只作对照，不接入主路径。

### 队列原语测量结果

环境与上表相同：4 个在线逻辑 CPU、GCC 13.3.0、`-O2`。每条消息 24 字节，容量 1024 条，每个模式搬 100 万条；1 次预跑加 9 次重复，共 10 次，下表取中位数（吞吐括号内为范围）。

| 模式 | 吞吐中位数（范围） | p50 中位数 | p99 中位数 | CPU 中位数 |
| --- | --- | --- | --- | --- |
| `mutex_cv`（现 loglib RingBuffer） | 5.86（5.37–6.08）Mmsg/s | 101.0µs | 199.7µs | 186.5% |
| `spsc` | 14.99（13.65–17.45）Mmsg/s | 65.8µs | 93.1µs | 200% |
| `spsc_aligned` | 20.53（18.77–23.81）Mmsg/s | 48.8µs | 71.7µs | 200% |
| `mutex_cv_mp`（4 生产者、1 消费者） | 0.085（0.08–0.11）Mmsg/s | 11.63ms | 34.82ms | 109% |

结论：

- 单生产者单消费者下，普通 SPSC 吞吐中位数约为 mutex+cv 的 **2.56 倍**；64 字节对齐 SPSC 约为 mutex+cv 的 **3.50 倍**。
- 对齐版又比普通 SPSC 高约 **37%**；吞吐范围完全不重叠（18.77–23.81 对 13.65–17.45）。在这台机器和该参数下对齐有收益；p50 波动很大（对齐版个别轮次接近 1–2µs），不能只挑最低的一次。
- 三个单生产者模式的中位 CPU 都接近 200%；本实验没有观察到 mutex+cv 因阻塞而节省 CPU。SPSC 的忙等会持续占用两个核。
- 4 生产者场景下，SPSC 的 `tail_` 和槽位会被多个线程同时写，不能用 SPSC 做合法对照，所以只测了 mutex 版本。`mutex_cv_mp` 的吞吐只有约 0.085 Mmsg/s，且延迟很高；可能与满队列时多个生产者被唤醒后争抢锁有关，尚未用 profiler 证实。不能据此声称 mutex 在多生产者下“胜出”，只能说明 SPSC 不满足主 logger 的多生产者需求。
- 这里测的是队列原语，不是完整 Logger。延迟定义为“生产者第一次尝试入队到消费者取出”，包含排队时间；容量只有 1024 条且队列经常满，所以 p50/p99 是积压延迟，不代表单次操作本身耗时。10 次运行的 p50 波动较大。
- v4.1 的数据在 RingBuffer 加 `alignas(64)` 之前采集，不能用来推断该对齐改动的效果。

复现：

```bash
cd /home/tips/embedded-learning/loglib
cmake --build build --target loglib_spsc_bench --parallel
./build/loglib_spsc_bench mutex_cv
./build/loglib_spsc_bench spsc
./build/loglib_spsc_bench spsc_aligned
./build/loglib_spsc_bench mutex_cv_mp
```

## benchmark vs spdlog

### 测试条件

- spdlog：v1.17.0，commit `79524ddd08a4ec981b7fea76afd08ee05f83755d`，header-only 使用，源码放在仓库外的 `/tmp/spdlog-1.17.0`；
- 环境同上：Ubuntu 24.04 VM、4 个在线逻辑 CPU、GCC 13.3.0、`-O2`；
- 每个场景总共 100000 条；4 线程时每个生产者写 25000 条；
- payload 为 16 / 64 / 256 个 `x`；
- 两边都输出 `/dev/null`，各只有 1 个后台写线程；
- loglib 的 RingBuffer 设为 64MiB，spdlog 的异步队列设为 131072 个槽，均足以容纳该场景全部消息；
- spdlog 用 `SPDLOG_LOGGER_INFO` 以取得调用点文件名/行号，pattern 为 `[%Y-%m-%d %H:%M:%S] [%l] [%s:%#] %v`；loglib 输出 `[时间] [INFO] [文件:行号] 消息`。spdlog 的级别文本是小写 `info`，这是两者的格式差异；
- 不计日志库初始化与生产者线程创建；计从开始发日志到所有生产者结束，再到最后排空完成；
- 排空：loglib 调用 `Logger::flush()`；spdlog 调用 `logger->flush()` 后 `spdlog::shutdown()`。程序也打印 `submit_ms`，但下表按包含排空的 `total_ms` 计算；
- 每个场景跑 3 轮，取中位数。spdlog 的 async 官方 benchmark 常只计提交阶段；本表选择了端到端完成时间，口径不同，不能直接横向引两个表。

### 结果（3 轮中位数）

| 线程 | payload | loglib (Mlog/s) | spdlog (Mlog/s) | 吞吐比 spdlog/loglib | loglib CPU | spdlog CPU |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 16 B | 1.630 | 2.690 | 1.65× | 143% | 178% |
| 1 | 64 B | 1.271 | 2.053 | 1.62× | 130% | 175% |
| 1 | 256 B | 0.849 | 0.924 | 1.09× | 120% | 123% |
| 4 | 16 B | 1.567 | 2.177 | 1.39× | 280% | 232% |
| 4 | 64 B | 1.355 | 1.853 | 1.37× | 260% | 228% |
| 4 | 256 B | 1.037 | 1.425 | 1.37× | 240% | 235% |

### 结论

- 在这 6 个场景中 spdlog 都更快：吞吐高约 **9% 到 65%**。差距最大出现在 1 线程、16B payload；最小在 1 线程、256B。
- loglib 在 256B、1 线程时只慢约 9%，说明大消息下格式化和拷贝开销的差距缩小；其余场景约为 37%–65%。本轮没有 CPU profiler 数据，不能断言差距的具体来源。代码上的候选原因是 loglib 每条日志都做时间格式化、`vsnprintf` + `snprintf` 两次格式化，以及字节环形队列的拷贝；这只是待验证分析。
- CPU 没有显示出 loglib 的优势：4 线程下 loglib 反而用了更多 CPU，但吞吐更低；不能把“bounded queue/少分配”讲成绝对性能优势。
- 因此项目保留 spdlog 作为来自成熟库的 benchmark 与功能参照，不声称性能击败它。loglib 的差异点是崩溃安全、固定容量可预测性、滚动归档、无第三方依赖和设计可解释性；对现有需求，spdlog 仍是更成熟的选择。
- 本次比较只覆盖 x86-64 VM、`/dev/null`、上述 payload/线程数，不是所有场景的结论；未做 ARM/RK3568 实测，也没有完整 Logger 的 p50/p99 数据。

复现：

```bash
cd /home/tips/embedded-learning/loglib

for round in 1 2 3; do
    for lib in loglib spdlog; do
        for threads in 1 4; do
            for payload in 16 64 256; do
                ./build-spdlog/loglib_bench_vs_spdlog \
                    "$lib" "$threads" "$payload"
            done
        done
    done
done
```

## 特性矩阵（定性调研）

下表按各项目官方 README/文档和典型配置做定性比较，**不是**同一环境下的 benchmark；版本/配置不同会改变能力。spdlog 使用本报告实测的 v1.17.0；zlog 和 EasyLogger 以官方仓库文档为准。

| 方案 | 后台异步 | 热路径零运行期分配 | 资源占用（数量级） | 平台 | 面向场景 |
| --- | --- | --- | --- | --- | --- |
| **loglib（本项目）** | ✅ 有界 RingBuffer + 1 个 worker | ✅ 生产者热路径；滚动/清理路径会分配（如 glob/vector） | 默认 1MiB RingBuffer + 64KiB 输出缓冲 | Linux | 本项目的嵌入式 Linux 现场日志 |
| [spdlog](https://github.com/gabime/spdlog) | ✅ async logger | ❌ 格式化/异步消息缓冲可能分配，不保证零分配 | 未测；通常显著高于 EasyLogger | 跨平台 | 通用 C++ 服务；本报告的对照基准 |
| [zlog](https://github.com/HardySimpson/zlog) | 否：调用线程同步 `write`；有每线程日志缓冲，未见后台异步队列 | 部分：每线程缓冲可分配/自动扩展，非严格零分配 | 未测 | POSIX | C 多线程/多进程、配置驱动的文件日志 |
| [EasyLogger](https://github.com/armink/EasyLogger) | ✅ 可选（默认同步，支持异步/缓冲输出） | ✅ 核心采用静态缓冲（插件视配置） | 官方标称 ROM < 1.6K、RAM < 0.3K | RTOS / 裸机 / Linux / Windows 等 | 资源极受限 MCU / IoT |

依据：spdlog 的异步队列与 header-only C++11 说明、[zlog README](https://github.com/HardySimpson/zlog)、[zlog User's Guide](https://hardysimpson.github.io/zlog/UsersGuide-EN.html)、[EasyLogger README](https://github.com/armink/EasyLogger)。zlog 的“快速/高性能”官方描述不等于后台异步队列；其指南描述的是每线程缓冲和调用线程里的文件写。EasyLogger 的 ROM/RAM 是官方标称，不是本机实测。

## 设计讨论：如果上无锁 SPSC

- SPSC 的适用前提是 **只有一个生产者、一个消费者**。`tail_` 由生产者独占写、`head_` 由消费者独占写；生产者 release 发布槽位内容，消费者 acquire 观察 `tail_`，消费者 release 发布空位，生产者 acquire 观察 `head_`。这样才能在不加锁的情况下正确建立 happens-before。
- 这个条件对我们当前主路径并不成立：`Logger` 的 API 允许多个业务线程同时调用 `log()`，它们共享一个队列。要换成 SPSC，要么为每个线程建一个队列并由聚合者消费，要么另外设计正确的 MPSC 算法；两者都会改变容量预算、公平性、顺序和退出语义。因此主路径保留 mutex+cv，把 SPSC 做成可验证的对照，而不是为“无锁”而换算法。
- 单生产者时 SPSC 确实更快（本报告 2.56×；对齐后 3.50×），但这是队列原语、满负载下的数字；4 生产者时 SPSC 根本不合法，不能拿它做性能胜负比较。mutex+cv 的 4 生产者饱和小队列也很慢（0.085 Mmsg/s），说明多生产者争用是真实的工程问题；是否值得为它换 MPSC 无锁结构，需要新的正确性证明、内存预算和实测，当前没有这些证据。
- 防伪共享：SPSC 的对齐版本吞吐高约 37%，说明无锁场景下 cache line 共享值得隔离。主 RingBuffer 也把 `head_`、`tail_`、`count_` 按 64B 对齐，但它们始终在 mutex 内，锁的串行化可能掩盖伪共享效应；没有做前后实测，因此不把对齐说成性能提升。
- 取舍顺序是：多生产者正确性、可预测的内存上限、可维护和可解释的故障路径优先；性能优化以可重复测量为准，不替代正确性。

## 踩坑录

1. **信号处理函数里不能拿锁。** 一开始最自然的想法是“崩溃时调用 `flush()` 把日志写出来”，但崩溃线程完全可能正持有 `mutex_`。handler 中拿锁会死锁，进程既没有写出日志也没有 core。最后改成只读预分配的 `buffer_` 快照和 `g_crashFd`，全部用 `write`，接受只抢救部分日志。
2. **handler 里也不能 `snprintf`。** 它看起来像纯格式化，但不是 POSIX 的异步信号安全函数。信号编号改成手写十进制转换并单次 `write`；handler 只调用 `write`、`raise`，不分配、不加锁、不用 iostream。
3. **`SIGSEGV` 后光返回不会生成可分析的 core。** 安装 handler 后若直接返回，处理方式取决于信号来源；最后用 `SA_RESETHAND` 把处置恢复为默认值，再 `raise(sig)`。实测退出码 139、生成 core，gdb 栈顶正是 `crash_demo.cpp` 的空指针赋值行。
4. **`ulimit -c 0` 和 apport 会联合坑掉 core 文件。** 软限制是 0，`core_pattern` 是以 `|` 开头的 apport 管道，所以只看到“核心已转储”却没有本地 core。验收时临时 `ulimit -c unlimited` 并把 `core_pattern` 设为 `core.%p`，跑完立即恢复；README 记录了这个环境依赖。
5. **TSan 的“FATAL”不一定是代码问题。** 本机直接运行 TSan 报 `unexpected memory mapping`，是内核 ASLR 与 TSan 运行时兼容问题。用 `setarch "$(uname -m)" -R` 后测试全部通过；命令写进了 README，防止后续误判。
6. **无锁不等于去掉锁就完事。** 在旧同步实现里删掉 `lock_guard` 的对照得到 3 个 TSan data race、坏行和计数异常。SPSC 必须严格分线程写 `head_`/`tail_`，再用 acquire/release 配对；只是把 mutex 删除不成立。
7. **伪共享会被锁掩盖，也会制造假象。** SPSC 的 64 字节对齐版吞吐高约 37%，但主 RingBuffer 在 mutex 内，对齐有没有收益不能照搬；给字段加 `alignas` 后仍需对应场景的实测，否则只能算设计措施。
8. **多生产者的小队列会被唤醒争抢打穿。** 4 生产者、满队列的 mutex+cv 基准只有约 0.085 Mmsg/s，和单生产者 5.86 Mmsg/s 差很远；可能与 `notify_one`/等待者争抢有关，尚未 profile。它提醒我们：只测单生产者 SPSC 无法代表主 Logger 的真实多生产者负载。
9. **延迟和积压不是一回事。** 容量 1024、生产者远快于消费者时，p50 反映的是队列排空时间，不是单条日志格式化耗时；10 次运行的对齐 SPSC p50 可从 1.2µs 到 57µs。先定义测的是什么，再看数字。
10. **异步库“提交完成”不等于“日志写完”。** benchmark 中 spdlog 1 线程 16B 的 `submit_ms` 约 33ms，`total_ms` 约 40ms；若只看提交会高估端到端吞吐。最终表统一把最后的 `flush`/`shutdown` 排空时间计入，并明确口径。

## 已知限制

当前实现（路径 B 全部阶段）：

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
- `SpscQueue` 只允许单生产者单消费者，`push`/`pop` 非阻塞，要求 `T` 可默认构造；它没有接入主 Logger，也没有用于多生产者场景。
- v4.1 的基准只看队列原语，消息大小、容量和调度都会显著影响数字；缓存行对齐的收益不能直接外推到完整日志库。
- RingBuffer 的 `alignas(64)` 没有做前后性能对比；在 mutex 下是否有效未测。
- spdlog 对比只覆盖 x86-64 VM、`/dev/null`、16/64/256B payload 和 1/4 生产者，不是完整 Logger 的 p50/p99；本次没有 ARM/RK3568 板端数据。
- CI 运行 Debug CTest 与 ASan+UBSan；TSan 和 Valgrind 是本地验证，未放入 GitHub Actions。

尚未做的外部条件项：RK3568（aarch64）板端实测、板上的 alignas 前后对比；需要真实板卡和路径 D 的环境。

## 环境备注

- TSan 在当前 Ubuntu 24.04 虚拟机上直接运行会报 `FATAL: ThreadSanitizer: unexpected memory mapping`。使用 `setarch "$(uname -m)" -R <命令>` 运行后可正常通过冒烟。这是当前内核 ASLR 与 TSan 运行时的兼容性问题，不是日志代码的并发错误。
- spdlog v1.17.0 只克隆在 `/tmp/spdlog-1.17.0` 用于 benchmark，源码不进入本仓库。