#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
COMPILER=${YAZA_LLVM_COMPILER:-"$ROOT/build/yaza-llvm"}
WORK=$(mktemp -d "${TMPDIR:-/tmp}/yaza-frontend-sugar.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM
cd "$ROOT"
export YAZA_STDLIB_DIR="$ROOT/std"
export YAZA_RUNTIME_DIR="$ROOT/runtime"

for fixture in core-json-literal-smoke core-list-try-sugar-smoke http-json-status-smoke; do
    "$COMPILER" emit-llvm "examples/$fixture.yz" -o "$WORK/$fixture.ll"
    for mode in debug release sanitized; do
        set -- -O0
        if [ "$mode" = release ]; then set -- -O2; fi
        if [ "$mode" = sanitized ]; then
            set -- -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
        fi
        clang "$@" -Wno-override-module -std=c11 -pthread "$WORK/$fixture.ll" \
            runtime/src/yaza_runtime_v1.c -Iruntime/include -lm -o "$WORK/run"
        ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 "$WORK/run" > "$WORK/output"
        test "$(cat "$WORK/output")" = "$fixture: PASS"
        printf '%s (%s): PASS\n' "$fixture" "$mode"
    done
done

check_error() {
    if "$COMPILER" emit-yir "examples/$1.yz" -o "$WORK/error.yir" > "$WORK/error" 2>&1; then
        printf 'ERROR: accepted negative fixture %s\n' "$1"
        exit 1
    fi
    if ! grep -F "$2" "$WORK/error" >/dev/null; then
        cat "$WORK/error"
        exit 1
    fi
    printf '%s: PASS\n' "$1"
}
check_error core-list-inference-empty-errors 'empty collection literal requires'
check_error core-list-inference-mixed-errors 'does not match expected Number'
check_error core-prefix-try-return-errors 'only valid in a function returning Result'
check_error core-prefix-try-operand-errors 'requires a typed Result'
check_error core-json-literal-untyped-errors 'JSON literal requires a List[JsonField] or JsonObject target type annotation'
check_error core-json-literal-value-errors 'unsupported JSON literal value type Bytes'
check_error core-prefix-try-error-type-errors 'error type must match the enclosing Result error type'
check_error core-json-literal-target-errors 'JSON literal requires a List[JsonField] or JsonObject target type annotation'
# Physical source coordinates must survive multiline folding.
check_error core-json-literal-value-errors 'at line 5, column 14'
printf 'frontend-sugar-focused-validation-ok\n'
