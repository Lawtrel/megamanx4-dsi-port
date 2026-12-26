#!/usr/bin/env bash
# Build and run the host synthetic microbenchmark for x5_gpu.c.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
BUILD="${X5BENCH_BUILD:-/tmp/x5gpu}"
mkdir -p "$BUILD"
cd "$ROOT"
gcc -std=gnu11 -O2 -g -Wall -Wextra -DX5_GPU_HOST_TEST \
    -I native/x5/runtime -I native/x5/render -I native/x5/render/tests \
    native/x5/render/x5_gpu.c \
    native/x5/render/tests/bench_gpu.c \
    -o "$BUILD/bench_gpu"
exec "$BUILD/bench_gpu" "${1:-2000}"
