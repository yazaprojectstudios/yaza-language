#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CLI="$PROJECT_DIR/build/yazabase-cli"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/yaza-powerloss.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

if [ ! -x "$CLI" ]; then
    echo "error: executable not found: $CLI" >&2
    exit 127
fi

echo "==> Power-Loss / Crash-Recovery Test A: SIGKILL mid-write loop"
mkdir -p "$WORK/db_kill"
"$CLI" init "$WORK/db_kill" crashdb >/dev/null
"$CLI" sql "$WORK/db_kill" crashdb "CREATE TABLE items (id BIGINT PRIMARY KEY, val TEXT)" >/dev/null
# Seed 10 guaranteed-committed rows before mid-write kill test
for i in 1 2 3 4 5 6 7 8 9 10; do
    "$CLI" sql "$WORK/db_kill" crashdb "INSERT INTO items (id, val) VALUES ($i, 'seed-$i')" >/dev/null
done

# Start continuous durable INSERT writer in background and SIGKILL the active process mid-flight
(
    n=11
    while [ "$n" -le 300 ]; do
        "$CLI" sql "$WORK/db_kill" crashdb "INSERT INTO items (id, val) VALUES ($n, 'live-$n')" >/dev/null 2>&1 || exit 0
        n=$((n + 1))
    done
) &
WRITER_PID=$!
sleep 0.4
pkill -9 -P "$WRITER_PID" 2>/dev/null || true
kill -9 "$WRITER_PID" 2>/dev/null || true
wait "$WRITER_PID" 2>/dev/null || true
sleep 0.2

# Reopen DB, verify committed rows >= 10, integrity check, and accept new INSERT
RAW_A=$("$CLI" sql "$WORK/db_kill" crashdb "SELECT COUNT(*) FROM items" 2>&1 || true)
COUNT_A=$(printf '%s\n' "$RAW_A" | sed -n '2p' | tr -d '[:space:]')
if [ -z "$COUNT_A" ] || ! printf '%s' "$COUNT_A" | grep -Eq '^[0-9]+$' || [ "$COUNT_A" -lt 10 ]; then
    echo "FAIL: Test A recovered fewer than 10 committed rows (got '$COUNT_A'); raw=$RAW_A" >&2
    exit 1
fi
NEW_ID=$((COUNT_A + 1000))
"$CLI" sql "$WORK/db_kill" crashdb "INSERT INTO items (id, val) VALUES ($NEW_ID, 'post-kill')" >/dev/null
RAW_A2=$("$CLI" sql "$WORK/db_kill" crashdb "SELECT COUNT(*) FROM items" 2>&1)
COUNT_A2=$(printf '%s\n' "$RAW_A2" | sed -n '2p' | tr -d '[:space:]')
if [ "$COUNT_A2" != "$((COUNT_A + 1))" ]; then
    echo "FAIL: Test A post-kill insert mismatch ($COUNT_A -> $COUNT_A2)" >&2
    exit 1
fi
echo "  [PASS] Test A SIGKILL mid-write recovery (recovered=$COUNT_A, post_kill=$COUNT_A2)"

echo "==> Power-Loss / Crash-Recovery Test B: Torn WAL record at the active frontier"
mkdir -p "$WORK/db_torn"
"$CLI" init "$WORK/db_torn" torndb >/dev/null
"$CLI" sql "$WORK/db_torn" torndb "CREATE TABLE ledger (id BIGINT PRIMARY KEY, amt BIGINT)" >/dev/null
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    "$CLI" sql "$WORK/db_torn" torndb "INSERT INTO ledger (id, amt) VALUES ($i, $((i * 100)))" >/dev/null
done

# wal_tool <db_dir> <mode> : mode=torn writes a 128-byte partial record at the frontier;
# mode=rot injects 8 non-zero bytes 4096 bytes past the frontier (inside the zero tail).
wal_tool() {
    python3 - "$1" "$2" <<'PY'
import os, re, struct, sys
root, mode = sys.argv[1], sys.argv[2]
segs = []
for d, _, files in os.walk(root):
    for f in files:
        m = re.match(r'ydb-wal-.*-seg-(\d+)\.yzw$', f)
        if m and os.path.getsize(os.path.join(d, f)) > 0:
            segs.append((int(m.group(1)), os.path.join(d, f)))
if not segs:
    sys.exit("no non-empty YazaBase WAL segment (*.yzw) found")
path = max(segs)[1]
with open(path, 'r+b') as fh:
    data = fh.read()
    off = 0
    while off + 4 <= len(data):
        n = int.from_bytes(data[off:off + 4], 'little')
        if n == 0:
            break
        if n < 40 or off + n > len(data):
            sys.exit("unexpected WAL record length %d at %d" % (n, off))
        off += n
    frontier = off
    if frontier <= 0 or frontier + 4104 > len(data):
        sys.exit("bad frontier %d (size %d)" % (frontier, len(data)))
    if any(data[frontier:]):
        sys.exit("zero tail is not clean before injection")
    if mode == 'torn':
        rec = struct.pack('<I', 128) + b'\xde\xad\xbe\xef' + struct.pack('<Q', frontier) + b'\x5a' * 32 + b'\x00' * 80
        assert len(rec) == 128
        fh.seek(frontier); fh.write(rec)
    else:
        fh.seek(frontier + 4096); fh.write(b'\xde\xad\xbe\xef\xca\xfe\xba\xbe')
    fh.flush(); os.fsync(fh.fileno())
print("%s frontier=%d size=%d file=%s" % (mode, frontier, len(data), os.path.basename(path)))
PY
}

wal_tool "$WORK/db_torn" torn
RAW_B=$("$CLI" sql "$WORK/db_torn" torndb "SELECT COUNT(*) FROM ledger" 2>&1) || { echo "FAIL: Test B reopen after torn write failed: $RAW_B" >&2; exit 1; }
COUNT_B=$(printf '%s\n' "$RAW_B" | sed -n '2p' | tr -d '[:space:]')
if [ "$COUNT_B" != "20" ]; then
    echo "FAIL: Test B torn WAL tail expected 20 committed rows, got '$COUNT_B'; raw=$RAW_B" >&2
    exit 1
fi
"$CLI" sql "$WORK/db_torn" torndb "INSERT INTO ledger (id, amt) VALUES (21, 2100)" >/dev/null
COUNT_B2=$("$CLI" sql "$WORK/db_torn" torndb "SELECT COUNT(*) FROM ledger" | sed -n '2p' | tr -d '[:space:]')
if [ "$COUNT_B2" != "21" ]; then
    echo "FAIL: Test B post-recovery insert expected 21, got '$COUNT_B2'" >&2
    exit 1
fi
echo "  [PASS] Test B torn WAL record repaired (committed=20 intact, post_recovery=21)"

echo "==> Power-Loss / Crash-Recovery Test C: Fail-closed corruption past the WAL frontier"
mkdir -p "$WORK/db_corrupt"
"$CLI" init "$WORK/db_corrupt" corruptdb >/dev/null
"$CLI" sql "$WORK/db_corrupt" corruptdb "CREATE TABLE ledger (id BIGINT PRIMARY KEY, amt BIGINT)" >/dev/null
for i in 1 2 3 4 5; do
    "$CLI" sql "$WORK/db_corrupt" corruptdb "INSERT INTO ledger (id, amt) VALUES ($i, $((i * 10)))" >/dev/null
done
wal_tool "$WORK/db_corrupt" rot
set +e
RAW_C=$("$CLI" sql "$WORK/db_corrupt" corruptdb "SELECT COUNT(*) FROM ledger" 2>&1)
STATUS_C=$?
set -e
if [ "$STATUS_C" -eq 0 ]; then
    echo "FAIL: Test C corrupted WAL opened silently (status 0); raw=$RAW_C" >&2
    exit 1
fi
if ! printf '%s' "$RAW_C" | grep -q 'non-zero bytes after its valid record prefix'; then
    echo "FAIL: Test C unexpected error text (status $STATUS_C): $RAW_C" >&2
    exit 1
fi
echo "  [PASS] Test C fail-closed WAL corruption detection (status=$STATUS_C)"
echo "validate-powerloss-crash: PASS"
