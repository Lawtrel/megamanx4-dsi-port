#!/usr/bin/env bash
# Build and run the host unit tests for native/x5/render/x5_gpu.c.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
BUILD="${X5TEST_BUILD:-/tmp/x5gpu}"
mkdir -p "$BUILD"
cd "$ROOT"
gcc -std=gnu11 -O2 -g -Wall -Wextra -DX5_GPU_HOST_TEST \
    -I native/x5/runtime -I native/x5/render -I native/x5/render/tests \
    native/x5/render/x5_gpu.c \
    native/x5/render/tests/ref_soft.c \
    native/x5/render/tests/test_gpu.c \
    -o "$BUILD/test_gpu"
exec "$BUILD/test_gpu" "${1:-400}" "${2:-0x12345678}"
