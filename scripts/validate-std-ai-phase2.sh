#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
YAZA_BIN=${YAZA_TEST_CLI:-"$PROJECT_DIR/build/yaza"}
TEMP_ROOT=${TMPDIR:-/tmp}
TEMP_ROOT=${TEMP_ROOT%/}
WORK_DIR=$(mktemp -d "$TEMP_ROOT/yaza-std-ai-p2.XXXXXX")
trap 'rm -rf "$WORK_DIR"' EXIT HUP INT TERM

export YAZA_STDLIB_DIR="$PROJECT_DIR/std"
export YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime"

printf '==> std/ai phase2 Gate 1: Emitting LLVM IR for std-ai-phase2-smoke...\n'
"$YAZA_BIN" emit-llvm "$PROJECT_DIR/examples/std-ai-phase2-smoke.yz" -o "$WORK_DIR/ai-p2.ll"

printf '==> std/ai phase2 Gate 2: Compiling & running in debug, -O2, and ASan/UBSan...\n'
clang -Wno-override-module -std=c11 -O0 -g "$WORK_DIR/ai-p2.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/ai-p2-debug"
clang -Wno-override-module -std=c11 -O2 "$WORK_DIR/ai-p2.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/ai-p2-release"
clang -Wno-override-module -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer "$WORK_DIR/ai-p2.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/ai-p2-asan"

for mode in debug release asan; do
  OUT=$("$WORK_DIR/ai-p2-$mode")
  if [ "$OUT" != "YAZA_STD_AI_PHASE2_SMOKE: PASS" ]; then
    printf 'error: unexpected output in %s mode: %s\n' "$mode" "$OUT" >&2
    exit 1
  fi
  printf '  [%s] std-ai-phase2-smoke: PASS\n' "$mode"
done

printf 'std-ai-phase2-validation-ok\n'
