#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
OUT_DIR=${YAZA_INPROC_OUT_DIR:-"$PROJECT_DIR/build"}
YAZA_BIN=${YAZA_BIN:-"$PROJECT_DIR/build/yaza-llvm"}

SANITIZE=0
OPT="-O2"
for arg in "$@"; do
  case "$arg" in
    --sanitize)
      SANITIZE=1
      OPT="-O1"
      ;;
    --out-dir)
      ;;
    *)
      OUT_DIR="$arg"
      ;;
  esac
done

HOST_OS=$(uname -s)
case "$HOST_OS" in
  Darwin) LIB_EXT="dylib"; SHARED_FLAGS="-dynamiclib -Wl,-install_name,@rpath/libyazabase_inproc.dylib" ;;
  *) LIB_EXT="so"; SHARED_FLAGS="-shared -Wl,-soname,libyazabase_inproc.so" ;;
esac

ARGON2_ROOT=${YAZA_ARGON2_ROOT:-}
if [ -z "$ARGON2_ROOT" ]; then
  if [ "$HOST_OS" = Darwin ] && command -v brew >/dev/null 2>&1; then
    ARGON2_ROOT=$(brew --prefix argon2 2>/dev/null || true)
  elif [ "$HOST_OS" = Linux ]; then
    ARGON2_ROOT=/usr
  fi
fi

ARGON2_CFLAGS=""
ARGON2_LDFLAGS=""
if [ -n "$ARGON2_ROOT" ] && [ -f "$ARGON2_ROOT/include/argon2.h" ]; then
  if [ -f "$ARGON2_ROOT/lib/libargon2.a" ]; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="$ARGON2_ROOT/lib/libargon2.a"
  elif [ -f "$ARGON2_ROOT/lib/x86_64-linux-gnu/libargon2.a" ]; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="$ARGON2_ROOT/lib/x86_64-linux-gnu/libargon2.a"
  elif [ -f "$ARGON2_ROOT/lib/aarch64-linux-gnu/libargon2.a" ]; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="$ARGON2_ROOT/lib/aarch64-linux-gnu/libargon2.a"
  else
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="-largon2"
  fi
fi

SAN_FLAGS=""
if [ "$SANITIZE" = "1" ]; then
  SAN_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
fi

mkdir -p "$OUT_DIR"
LL_RAW="$OUT_DIR/ydb_inproc_bridge.raw.ll"
LL_PAT="$OUT_DIR/ydb_inproc_bridge.ll"

YAZA_STDLIB_DIR="$PROJECT_DIR/std" \
YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime" \
YAZA_ARGON2_ROOT="$ARGON2_ROOT" \
YAZA_RT_V1_PROCESS_LIMIT_BYTES=34359738368 \
YAZA_RT_V1_MAX_LIST_VECTOR_BYTES=34359738368 \
YAZA_RT_V1_MAX_LIST_ITEMS=32000000 \
  "$YAZA_BIN" emit-llvm "$PROJECT_DIR/yazabase/c_abi_bridge_v1.yz" -o "$LL_RAW"

python3 - "$LL_RAW" "$LL_PAT" <<'PY'
import sys
src_path, dst_path = sys.argv[1], sys.argv[2]
with open(src_path, "r", encoding="utf-8") as f:
    text = f.read()
main_old = "define i32 @main("
main_new = "define internal i32 @__ydb_inproc_unused_main("
loop_old = "define internal i64 @yaza.core.fn.ydb_inproc_engine_loop(i64 %arg0)"
c_main = text.count(main_old)
c_loop = text.count(loop_old)
if c_main != 1:
    raise SystemExit(f"expected exactly 1 occurrence of {main_old!r}, got {c_main}")
if c_loop != 1:
    for line in text.splitlines():
        if "ydb_inproc_engine_loop(" in line and line.startswith("define "):
            print("FOUND:", line, file=sys.stderr)
    raise SystemExit(f"expected exactly 1 occurrence of {loop_old!r}, got {c_loop}")
wrapper = (
    "\ndefine i64 @ydb_inproc_engine_loop(i64 %arg0) {\n"
    "entry:\n"
    "  %r = call i64 @yaza.core.fn.ydb_inproc_engine_loop(i64 %arg0)\n"
    "  ret i64 %r\n"
    "}\n"
)
text = text.replace(main_old, main_new, 1) + wrapper
with open(dst_path, "w", encoding="utf-8") as f:
    f.write(text)
PY

clang -c -fPIC $OPT $SAN_FLAGS -Wno-override-module "$LL_PAT" -o "$OUT_DIR/ydb_inproc_bridge.o"
# shellcheck disable=SC2086
clang -c -std=c11 -fPIC $OPT $SAN_FLAGS -Wall -Wextra -Werror \
  -I"$PROJECT_DIR/runtime/include" $ARGON2_CFLAGS \
  "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" \
  -o "$OUT_DIR/yaza_runtime_v1_inproc.o"
# shellcheck disable=SC2086
clang -c -std=c11 -fPIC $OPT $SAN_FLAGS -Wall -Wextra -Werror -DYAZABASE_INPROC=1 \
  -I"$PROJECT_DIR/runtime/include" \
  "$PROJECT_DIR/runtime/src/yazabase_c_api.c" \
  -o "$OUT_DIR/yazabase_c_api_inproc.o"

rm -f "$OUT_DIR/libyazabase_inproc.a"
ar rcs "$OUT_DIR/libyazabase_inproc.a" \
  "$OUT_DIR/ydb_inproc_bridge.o" \
  "$OUT_DIR/yaza_runtime_v1_inproc.o" \
  "$OUT_DIR/yazabase_c_api_inproc.o"

# shellcheck disable=SC2086
clang $SHARED_FLAGS $OPT $SAN_FLAGS \
  "$OUT_DIR/ydb_inproc_bridge.o" \
  "$OUT_DIR/yaza_runtime_v1_inproc.o" \
  "$OUT_DIR/yazabase_c_api_inproc.o" \
  $ARGON2_LDFLAGS -pthread -lm -ldl \
  -o "$OUT_DIR/libyazabase_inproc.$LIB_EXT"

rm -f "$LL_RAW"
printf 'Built in-process YazaBase C-ABI:\n  %s/libyazabase_inproc.a\n  %s/libyazabase_inproc.%s\n' "$OUT_DIR" "$OUT_DIR" "$LIB_EXT"
