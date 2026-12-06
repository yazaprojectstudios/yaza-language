#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
NODE_BINDING_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$NODE_BINDING_DIR/../.." && pwd)
BUILD_OUT="$NODE_BINDING_DIR/build/yaza_node_native.node"
CORE_BUILD_DIR="$PROJECT_DIR/build"

NODE_BIN=${NODE:-$(command -v node || true)}
if [ -z "$NODE_BIN" ]; then
  printf 'error: node binary not found\n' >&2
  exit 127
fi

NODE_PREFIX=$("$NODE_BIN" -p "const path = require('path'); path.resolve(path.dirname(process.execPath), '..')")
NODE_INC="$NODE_PREFIX/include/node"
if [ ! -f "$NODE_INC/node_api.h" ]; then
  printf 'error: node_api.h not found at %s\n' "$NODE_INC" >&2
  exit 1
fi

HOST_OS=$(uname -s)
case "$HOST_OS" in
  Darwin)
    CORE_LIB="$CORE_BUILD_DIR/libyaza_core.dylib"
    ;;
  *)
    CORE_LIB="$CORE_BUILD_DIR/libyaza_core.so"
    ;;
esac

if [ ! -f "$CORE_LIB" ]; then
  "$PROJECT_DIR/scripts/build-backend-core.sh"
fi

mkdir -p "$NODE_BINDING_DIR/build"
cp "$CORE_LIB" "$NODE_BINDING_DIR/build/"

if [ "$HOST_OS" = Darwin ]; then
  clang -std=c11 -O2 -fPIC -shared \
    -Wall -Wextra -Werror \
    -I"$NODE_INC" \
    -I"$PROJECT_DIR/runtime/include" \
    "$NODE_BINDING_DIR/native/yaza_node_native.c" \
    "$CORE_LIB" \
    -Wl,-undefined,dynamic_lookup \
    -Wl,-rpath,@loader_path \
    -Wl,-rpath,"$CORE_BUILD_DIR" \
    -o "$BUILD_OUT"
else
  clang -std=c11 -O2 -fPIC -shared \
    -Wall -Wextra -Werror \
    -I"$NODE_INC" \
    -I"$PROJECT_DIR/runtime/include" \
    "$NODE_BINDING_DIR/native/yaza_node_native.c" \
    "$CORE_LIB" \
    "-Wl,-rpath,\$ORIGIN" \
    -Wl,-rpath,"$CORE_BUILD_DIR" \
    -o "$BUILD_OUT"
fi

printf 'Built YAZA Node.js N-API native addon: %s\n' "$BUILD_OUT"
