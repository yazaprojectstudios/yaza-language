#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
YAZA_BIN=${YAZA_TEST_CLI:-"$PROJECT_DIR/build/yaza"}
TEMP_ROOT=${TMPDIR:-/tmp}
TEMP_ROOT=${TEMP_ROOT%/}
WORK_DIR=$(mktemp -d "$TEMP_ROOT/yaza-std-all-industry.XXXXXX")
trap 'rm -rf "$WORK_DIR"' EXIT HUP INT TERM

export YAZA_STDLIB_DIR="$PROJECT_DIR/std"
export YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime"

printf '==> All-Industry Stdlib Gate 1: Emitting LLVM IR for std-all-industry-smoke...\n'
"$YAZA_BIN" emit-llvm "$PROJECT_DIR/examples/std-all-industry-smoke.yz" -o "$WORK_DIR/all-smoke.ll"

printf '==> All-Industry Stdlib Gate 2: Compiling & running in debug, -O2, and ASan/UBSan...\n'
clang -Wno-override-module -std=c11 -O0 -g "$WORK_DIR/all-smoke.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/all-smoke-debug"
clang -Wno-override-module -std=c11 -O2 "$WORK_DIR/all-smoke.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/all-smoke-release"
clang -Wno-override-module -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer "$WORK_DIR/all-smoke.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/all-smoke-asan"

for mode in debug release asan; do
  OUT=$("$WORK_DIR/all-smoke-$mode")
  if [ "$OUT" != "YAZA_STD_ALL_INDUSTRY_SMOKE: PASS" ]; then
    printf 'error: unexpected output in %s mode: %s\n' "$mode" "$OUT" >&2
    exit 1
  fi
  printf '  [%s] std-all-industry-smoke: PASS\n' "$mode"
done

printf 'std-all-industry-validation-ok\n'
