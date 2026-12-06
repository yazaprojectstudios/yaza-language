#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
BUILD_DIR="$PROJECT_DIR/build"

SANITIZE=0
OPT="-O2"
for arg in "$@"; do
  case "$arg" in
    --sanitize)
      SANITIZE=1
      OPT="-O1"
      ;;
    --debug)
      OPT="-O0"
      ;;
    *)
      printf 'Usage: %s [--sanitize] [--debug]\n' "$0" >&2
      exit 1
      ;;
  esac
done

HOST_OS=$(uname -s)
case "$HOST_OS" in
  Darwin) OUT_LIB="$BUILD_DIR/libyaza_core.dylib" ;;
  *) OUT_LIB="$BUILD_DIR/libyaza_core.so" ;;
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
  if [ "$HOST_OS" = Linux ] && { [ -f "$ARGON2_ROOT/lib/x86_64-linux-gnu/libargon2.so" ] || [ -f "$ARGON2_ROOT/lib/aarch64-linux-gnu/libargon2.so" ] || [ -f "$ARGON2_ROOT/lib/libargon2.so" ]; }; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="-largon2"
  elif [ -f "$ARGON2_ROOT/lib/libargon2.a" ]; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="$ARGON2_ROOT/lib/libargon2.a"
  elif [ -f "$ARGON2_ROOT/lib/x86_64-linux-gnu/libargon2.a" ]; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="$ARGON2_ROOT/lib/x86_64-linux-gnu/libargon2.a"
  elif [ -f "$ARGON2_ROOT/lib/aarch64-linux-gnu/libargon2.a" ]; then
    ARGON2_CFLAGS="-DYAZA_RT_V1_WITH_ARGON2=1 -I$ARGON2_ROOT/include"
    ARGON2_LDFLAGS="$ARGON2_ROOT/lib/aarch64-linux-gnu/libargon2.a"
  fi
fi

OPENSSL_ROOT=${YAZA_OPENSSL_ROOT:-}
if [ -z "$OPENSSL_ROOT" ]; then
  if [ "$HOST_OS" = Darwin ] && command -v brew >/dev/null 2>&1; then
    OPENSSL_ROOT=$(brew --prefix openssl@3 2>/dev/null || brew --prefix openssl 2>/dev/null || true)
  elif [ "$HOST_OS" = Linux ]; then
    OPENSSL_ROOT=/usr
  fi
fi

OPENSSL_CFLAGS=""
OPENSSL_LDFLAGS=""
if [ -n "$OPENSSL_ROOT" ] && [ -f "$OPENSSL_ROOT/include/openssl/evp.h" ]; then
  if [ -f "$OPENSSL_ROOT/lib/libcrypto.a" ]; then
    OPENSSL_CFLAGS="-DYAZA_CORE_WITH_OPENSSL=1 -I$OPENSSL_ROOT/include"
    OPENSSL_LDFLAGS="$OPENSSL_ROOT/lib/libcrypto.a"
  elif [ -f "$OPENSSL_ROOT/lib/x86_64-linux-gnu/libcrypto.so" ] || [ -f "$OPENSSL_ROOT/lib/aarch64-linux-gnu/libcrypto.so" ] || [ -f "$OPENSSL_ROOT/lib/libcrypto.so" ]; then
    OPENSSL_CFLAGS="-DYAZA_CORE_WITH_OPENSSL=1 -I$OPENSSL_ROOT/include"
    OPENSSL_LDFLAGS="-lcrypto"
  fi
fi

mkdir -p "$BUILD_DIR"

SAN_FLAGS=""
if [ "$SANITIZE" = "1" ]; then
  SAN_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
fi

RPATH_FLAG=""
if [ "$HOST_OS" = Darwin ]; then
  RPATH_FLAG="-Wl,-install_name,@rpath/libyaza_core.dylib"
else
  RPATH_FLAG="-Wl,-soname,libyaza_core.so"
fi

# Compile runtime + unified backend core cleanly into one shared library
# shellcheck disable=SC2086
clang -std=c11 -fPIC -shared $OPT $SAN_FLAGS \
  -Wall -Wextra -Werror \
  -I"$PROJECT_DIR/runtime/include" \
  $ARGON2_CFLAGS \
  $OPENSSL_CFLAGS \
  "$PROJECT_DIR/runtime/src/yaza_core_v1.c" \
  "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" \
  $ARGON2_LDFLAGS \
  $OPENSSL_LDFLAGS \
  $RPATH_FLAG \
  -pthread -lm \
  -o "$OUT_LIB"

printf 'Built YAZA Backend Server Core: %s\n' "$OUT_LIB"
