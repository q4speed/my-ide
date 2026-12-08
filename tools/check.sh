#!/usr/bin/env bash
set -euo pipefail
project=$(cd "$(dirname "$0")/.." && pwd)
cd "$project"
build_dir=${1:-build}
python3 tools/check-architecture.py
cmake -S . -B "$build_dir" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --parallel 4
ctest --test-dir "$build_dir" --output-on-failure
if [[ "${IDE_BENCHMARK:-0}" == 1 ]]; then
  cmake --build "$build_dir" --target health_benchmark --parallel 4
  for count in 1000 10000 30000; do
    QT_QPA_PLATFORM=offscreen "$build_dir/health_benchmark" "$count"
  done
fi
