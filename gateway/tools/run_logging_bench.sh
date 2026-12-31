#!/usr/bin/env bash
set -euo pipefail

BIN="${1:-./build-release/bench_logging}"
OUT="${2:-./logging-bench.txt}"

: > "$OUT"

for spec in "10 30" "100 10"; do
    set -- $spec
    hz="$1"
    seconds="$2"
    for mode in baseline sync async; do
        log_file="/tmp/gateway_logging_bench_${mode}_${hz}.log"
        rm -f "$log_file"
        "$BIN" --mode "$mode" --hz "$hz" --seconds "$seconds" \
            --log-file "$log_file" | tee -a "$OUT"
    done
done