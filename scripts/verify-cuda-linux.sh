#!/bin/sh
# Linux NVIDIA CUDA + cuBLAS verification script for YAZA accel_matmul_f64 / accel_matmul_f32_buf.
# Run on a Linux host with libcuda.so.1 and libcublas.so.12 (or libcublas.so) installed.
set -eu

if [ "$(uname -s)" != "Linux" ]; then
    echo "verify-cuda-linux: requires Linux with NVIDIA driver/cuBLAS (current OS: $(uname -s))"
    exit 0
fi

if ! command -v nvidia-smi >/dev/null 2>&1; then
    echo "verify-cuda-linux: nvidia-smi not found; skipping live GPU run"
    exit 0
fi

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$PROJECT_DIR"
nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader

TMP_YZ=$(mktemp "${TMPDIR:-/tmp}/yaza_cuda_chk.XXXXXX.yz")
TMP_BIN=$(mktemp "${TMPDIR:-/tmp}/yaza_cuda_chk.XXXXXX")
trap 'rm -f "$TMP_YZ" "$TMP_BIN"' EXIT HUP INT TERM

cat > "$TMP_YZ" <<'EOF'
use "std/ai/accel"
use "std/ai/tensor"
use "std/data/buffer"
use "std/time"

start:
    say "backend=" + accel_info()
    let n: Number = 512
    let a: Float32Buf = result_unwrap(f32buf_zeros(n * n))
    let b: Float32Buf = result_unwrap(f32buf_zeros(n * n))
    var i: Number = 0
    while i < n * n:
        f32buf_set(a, i, 1.0)
        f32buf_set(b, i, 1.0)
        set i = i + 1
    let t0: Number = monotonic_ns()
    let res: AccelMatmulF32Result = result_unwrap(accel_matmul_f32_buf(a, b, n, n, n, 4))
    let dt_ms: Float64 = float64_from_number(monotonic_ns() - t0) / 1000000.0
    say "f32_512 backend=" + res.backend_name + " ms=" + float64_text(dt_ms) + " c0=" + float64_text(f32buf_get(res.data, 0))
    assert res.backend_code == 3
    assert f32buf_get(res.data, 0) > 511.9 and f32buf_get(res.data, 0) < 512.1
EOF

YAZA_STDLIB_DIR="$PROJECT_DIR/std" YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime" \
    ./build/yaza-llvm build --release "$TMP_YZ" -o "$TMP_BIN"
"$TMP_BIN"
echo "verify-cuda-linux: PASS"
