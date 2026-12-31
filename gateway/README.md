# Gateway

RK3568 multi-sensor data acquisition and reporting gateway. C++11 / Linux.

## Current state

Step 1 built the Mock three-stage pipeline; Step 2 added the `DataSource`
interface and composite fault isolation; Step 3 linked the gateway to the
original async loglib from project 1; Step 4 measured logging overhead.
Step 5 added an epoll-based HTTP ingress (`GET /health`, `POST /ingest`).
WebSocket, real hardware sources, and MQTT are added in later steps.

## Architecture

```
[10 Hz Mock producer] --push----\
                                +--> BoundedQueue<ReadingBatch> -> WindowAggregator
[HTTP POST /ingest] ---tryPush--/        -> BoundedQueue<Report> -> reporter / async loglib
```

The two queues are business-data queues. The log queue is loglib's own
`RingBuffer`; it is not reused for sensor data.

## Build and test

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The debug build runs six CTest cases: `bounded_queue`, `window_aggregator`,
`data_source`, `logging`, `http_ingest`, `http_server`.

Run the Mock pipeline:

```
./build/gateway --run-seconds 25
```

`--log-file PATH` overrides the default `/tmp/gateway.log`. Without
`--run-seconds`, the process runs until SIGINT/SIGTERM.

### ThreadSanitizer

```
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan -j
setarch "$(uname -m)" -R ctest --test-dir build-tsan --output-on-failure
```

`setarch -R` disables ASLR for that command only. On Ubuntu 24.04 with GCC 13,
the TSan runtime can otherwise stop with
`FATAL: ThreadSanitizer: unexpected memory mapping` before any test starts.

## HTTP ingress

The HTTP server uses level-triggered epoll (`EPOLLIN`/`EPOLLOUT`, no
`EPOLLET`), non-blocking sockets, one server thread, and an eventfd wake-up
for `HttpServer::stop()`. Each response uses `Connection: close`.

Defaults are `127.0.0.1:8080`; `--http-port` and `--http-bind` override them,
and `--http-port 0` disables HTTP. Limits: 8 KiB request headers, 4 KiB
body, 128 connections, and a 5 second idle timeout.

- `GET /health` returns `200 OK` with body `ok`.
- `POST /ingest` expects `application/x-www-form-urlencoded` with
  `source`, `metric`, and `value`. A valid request adds one `Reading` to the
  same `sensor_queue` used by the Mock producer and returns `202 Accepted`.
  Invalid bodies return 400; queue-full or stopped is 503. The HTTP handler
  uses `tryPush`, so a full queue never blocks the epoll thread.

Example (run from the gateway directory; a second terminal or background job
must be running the gateway with `--http-port 18080`):

```
python3 tools/http_smoke.py
```

The smoke client posts `source=http.sensor&metric=temperature&value=26.5`
and then calls `/health`. The next 10 second window report contains
`http.sensor.temperature n=1 mean=26.500 ...`, and the async log records
`http ingest accepted`.

## Logging benchmark

Measured on 2026-12-31 with Ubuntu 24.04, GCC 13.3.0, Release build,
one run per mode. The three modes use the same schedule:

- `baseline`: sampling only, no logging;
- `sync`: `snprintf` + direct `write()` per record, no buffer or lock;
- `async`: original loglib with `LOG_INFO` plus every tenth sample `LOG_DEBUG`,
  `OverflowPolicy::Block`.

Each sample interval is measured with `steady_clock` between consecutive
sample timestamps. A logging call longer than the period pushes the next
sample to `now + period`; missed samples are not replayed. `p99` uses the
nearest-rank definition.

| Rate x duration | Mode | Samples | Interval p50 (ms) | p99 (ms) | max (ms) | Logcall p50 (us) | p99 (us) | max (us) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 10 Hz x 30 s | baseline | 300 | 100.000 | 100.249 | 100.274 | 0 | 0 | 0 |
| 10 Hz x 30 s | sync | 300 | 100.001 | 100.246 | 100.291 | 67 | 134 | 177 |
| 10 Hz x 30 s | async | 300 | 100.004 | 100.265 | 100.596 | 46 | 103 | 118 |
| 100 Hz x 10 s | baseline | 1000 | 9.999 | 10.238 | 10.382 | 0 | 0 | 0 |
| 100 Hz x 10 s | sync | 1000 | 10.000 | 10.234 | 10.341 | 26 | 72 | 106 |
| 100 Hz x 10 s | async | 1000 | 10.004 | 10.226 | 10.325 | 42 | 89 | 356 |

All runs had `overrun_gt_1p1x_pct=0.000` and `log_dropped=0`. The sync and
async log files had the same line counts: 330 lines at 10 Hz x 30 s and
1100 lines at 100 Hz x 10 s.

**Honest conclusion:** at these rates and on this VM, the sampling-interval
p99 spread across baseline/sync/async is only 0.019 ms at 10 Hz and 0.012 ms
at 100 Hz. This single-run data does not show a clear async advantage in
sampling jitter; it should not be written as "async reduced jitter" from this
experiment. Max values include single-run scheduler outliers. The async
design still decouples file IO from the calling thread, but a slow-IO
scenario is needed to show that benefit.

Reproduce:

```
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build-release -j
bash tools/run_logging_bench.sh ./build-release/bench_logging /tmp/gateway-logging-bench.txt
```

The sync formatter is intentionally minimal and does not include loglib's
timestamp/context prefix; this is a limitation of the comparison, not hidden
in the conclusion.