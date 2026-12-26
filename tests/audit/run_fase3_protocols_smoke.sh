#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/fase3_proto.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

# Generate temporary CA, Server cert (with SAN IP:127.0.0.1), valid Client cert, and Rogue CA+Client cert
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj "/CN=YazaTestCA" \
  -keyout "$WORK/ca.key" -out "$WORK/ca.crt" >/dev/null 2>&1

cat > "$WORK/srv.ext" <<'EXT'
basicConstraints=CA:FALSE
keyUsage=digitalSignature,keyEncipherment
extendedKeyUsage=serverAuth
subjectAltName=IP:127.0.0.1,DNS:localhost
EXT

openssl req -newkey rsa:2048 -nodes -subj "/CN=127.0.0.1" \
  -keyout "$WORK/srv.key" -out "$WORK/srv.csr" >/dev/null 2>&1
openssl x509 -req -days 1 -in "$WORK/srv.csr" -CA "$WORK/ca.crt" -CAkey "$WORK/ca.key" \
  -CAcreateserial -extfile "$WORK/srv.ext" -out "$WORK/srv.crt" >/dev/null 2>&1

cat > "$WORK/cli.ext" <<'EXT'
basicConstraints=CA:FALSE
keyUsage=digitalSignature,keyEncipherment
extendedKeyUsage=clientAuth
EXT

openssl req -newkey rsa:2048 -nodes -subj "/CN=yaza-client" \
  -keyout "$WORK/cli.key" -out "$WORK/cli.csr" >/dev/null 2>&1
openssl x509 -req -days 1 -in "$WORK/cli.csr" -CA "$WORK/ca.crt" -CAkey "$WORK/ca.key" \
  -CAcreateserial -extfile "$WORK/cli.ext" -out "$WORK/cli.crt" >/dev/null 2>&1

openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj "/CN=RogueCA" \
  -keyout "$WORK/rogue_ca.key" -out "$WORK/rogue_ca.crt" >/dev/null 2>&1
openssl req -newkey rsa:2048 -nodes -subj "/CN=rogue-client" \
  -keyout "$WORK/rogue.key" -out "$WORK/rogue.csr" >/dev/null 2>&1
openssl x509 -req -days 1 -in "$WORK/rogue.csr" -CA "$WORK/rogue_ca.crt" -CAkey "$WORK/rogue_ca.key" \
  -CAcreateserial -extfile "$WORK/cli.ext" -out "$WORK/rogue.crt" >/dev/null 2>&1

mkdir -p "$WORK/uploads"

cd "$PROJECT_DIR"
export YAZA_STDLIB_DIR="$PROJECT_DIR/std"
export YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime"

build/yaza-llvm emit-llvm tests/audit/fase3_protocols_smoke.yz -o "$WORK/p3.ll"

echo "=== FASE3 PROTOCOLS RELEASE (-O2) ==="
clang -Wno-override-module -std=c11 -O2 -pthread "$WORK/p3.ll" runtime/src/yaza_runtime_v1.c \
  -Iruntime/include -lm -o "$WORK/p3_rel"
"$WORK/p3_rel" "$WORK/ca.crt" "$WORK/srv.crt" "$WORK/srv.key" \
  "$WORK/cli.crt" "$WORK/cli.key" "$WORK/rogue.crt" "$WORK/rogue.key" "$WORK/uploads"

rm -rf "$WORK/uploads" && mkdir -p "$WORK/uploads"
echo "=== FASE3 PROTOCOLS ASAN+UBSAN ==="
clang -Wno-override-module -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
  "$WORK/p3.ll" runtime/src/yaza_runtime_v1.c -Iruntime/include -lm -o "$WORK/p3_asan"
ASAN_OPTIONS=detect_leaks=0 "$WORK/p3_asan" "$WORK/ca.crt" "$WORK/srv.crt" "$WORK/srv.key" \
  "$WORK/cli.crt" "$WORK/cli.key" "$WORK/rogue.crt" "$WORK/rogue.key" "$WORK/uploads"
