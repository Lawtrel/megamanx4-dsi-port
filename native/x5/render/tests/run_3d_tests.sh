#!/usr/bin/env bash
# Build and run the host tests for the DS 3D compositor path (x5_3d.c +
# x5_gpu.c with X5_GPU_3D=1 and host mocks).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
BUILD="${X53DTEST_BUILD:-/tmp/x5gpu3d}"
mkdir -p "$BUILD"
cd "$ROOT"
gcc -std=gnu11 -O2 -g -Wall -Wextra \
    -DX5_GPU_HOST_TEST -DX5_GPU_3D=1 -DX5_3D_HOST_TEST \
    -I native/x5/runtime -I native/x5/render -I native/x5/render/tests \
    native/x5/render/x5_gpu.c \
    native/x5/render/x5_3d.c \
    native/x5/render/tests/test_3d.c \
    -o "$BUILD/test_3d"
exec "$BUILD/test_3d" "$@"
