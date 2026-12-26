#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
CLI="$PROJECT_DIR/build/yaza-llvm"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/f5_dx.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

export YAZA_STDLIB_DIR="$PROJECT_DIR/std"
export YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime"
export YAZA_ARGON2_ROOT=/opt/homebrew/opt/argon2

echo "=== 1. ffi_open clean C-string error message ==="
cat > "$WORK/ffi_err.yz" <<'EOF'
use "std/ffi"
start:
    let r: Result[FfiLib, Text] = ffi_open("/nonexistent/libnope_yaza_f5.dylib")
    if result_is_ok(r):
        fail("expected ffi_open failure")
    let msg: Text = result_unwrap_error(r)
    say "ffi_err=" + msg
    if text_length(msg) < 5 or text_find(msg, "no such file") < 0 and text_find(msg, "not found") < 0 and text_find(msg, "image not found") < 0 and text_find(msg, "dlopen") < 0 and text_find(msg, "No such file") < 0:
        fail("unexpected garbled ffi_open error: " + msg)
EOF
"$CLI" build --release "$WORK/ffi_err.yz" -o "$WORK/ffi_err"
"$WORK/ffi_err"

echo "=== 2. DWARF --debug + LLDB breakpoint ==="
cat > "$WORK/dbg.yz" <<'EOF'
fn add_two(x: Number) -> Number:
    return x + 2

start:
    say number_text(add_two(40))
EOF
"$CLI" build --debug "$WORK/dbg.yz" -o "$WORK/dbg"
LLDB_OUT=$(/usr/bin/lldb -b -o "breakpoint set -n main" -o "run" -o "bt 3" -o "continue" "$WORK/dbg" 2>&1)
echo "$LLDB_OUT" | grep -E "Breakpoint 1:|stop reason = breakpoint|42" | head -n 10
echo "$LLDB_OUT" | grep -q "42"
echo "  [PASS] DWARF --debug + LLDB hit"

echo "=== 3. LLVM Source Coverage --coverage ==="
"$CLI" build --coverage "$WORK/dbg.yz" -o "$WORK/cov"
LLVM_PROFILE_FILE="$WORK/cov.profraw" "$WORK/cov" >/dev/null
xcrun llvm-profdata merge -sparse "$WORK/cov.profraw" -o "$WORK/cov.profdata"
xcrun llvm-cov report "$WORK/cov" -instr-profile="$WORK/cov.profdata" | head -n 12
echo "  [PASS] LLVM --coverage report"

echo "=== 4. yaza fmt & yaza lint ==="
printf 'fn messy() -> Number:   \r\n\tlet x: Number = 1   \r\n\r\n\r\n\r\n\treturn x\r\n' > "$WORK/messy.yz"
if "$CLI" fmt --check "$WORK/messy.yz" >/dev/null 2>&1; then
    echo "FAIL: fmt --check should fail on unformatted file" >&2
    exit 1
fi
"$CLI" fmt "$WORK/messy.yz"
"$CLI" fmt --check "$WORK/messy.yz"
if "$CLI" lint "$WORK/messy.yz" >/dev/null 2>&1; then
    echo "FAIL: lint should flag tab inside messy.yz" >&2
    exit 1
fi
"$CLI" lint "$WORK/dbg.yz"
echo "  [PASS] fmt & lint"

echo "=== 5. yaza pkg init/add/list/lock/verify + tamper detection ==="
mkdir -p "$WORK/pkgproj" "$WORK/pkgproj/deps/mylib"
printf 'fn helper() -> Number:\n    return 7\n' > "$WORK/pkgproj/deps/mylib/lib.yz"
(
    cd "$WORK/pkgproj"
    "$CLI" pkg init
    "$CLI" pkg add mylib ./deps/mylib
    "$CLI" pkg list
    "$CLI" pkg verify
    printf '\n# tampered\n' >> ./deps/mylib/lib.yz
    if "$CLI" pkg verify >/dev/null 2>&1; then
        echo "FAIL: pkg verify missed tampered dependency!" >&2
        exit 1
    fi
    "$CLI" pkg lock
    "$CLI" pkg verify
)
echo "  [PASS] pkg SHA-256 lock + tamper detection"

echo "=== 6. Live JSON-RPC 2.0 yaza lsp ==="
cat > "$WORK/lsp_test.mjs" <<'EOF'
import { spawn } from "child_process";
import fs from "fs";
import path from "path";
import { pathToFileURL } from "url";

const cli = process.argv[2];
const work = process.argv[3];
const docPath = path.join(work, "lsp_sample.yz");
const docText = "fn greet(x: Number) -> Number:\n    return x + 1\n\nstart:\n\tlet y: Number = greet(41)   \n    say number_text(y)\n";
fs.writeFileSync(docPath, docText);
const uri = pathToFileURL(docPath).toString();

const child = spawn(cli, ["lsp"], { stdio: ["pipe", "pipe", "inherit"] });
let buf = Buffer.alloc(0);
const msgs = [];
child.stdout.on("data", (d) => {
  buf = Buffer.concat([buf, d]);
  while (true) {
    const idx = buf.indexOf("\r\n\r\n");
    if (idx === -1) break;
    const hdr = buf.slice(0, idx).toString("ascii");
    const m = hdr.match(/Content-Length:\s*(\d+)/i);
    const len = Number(m[1]);
    if (buf.length < idx + 4 + len) break;
    msgs.push(JSON.parse(buf.slice(idx + 4, idx + 4 + len).toString("utf8")));
    buf = buf.slice(idx + 4 + len);
  }
});
function send(obj) {
  const s = JSON.stringify(obj);
  child.stdin.write(`Content-Length: ${Buffer.byteLength(s, "utf8")}\r\n\r\n${s}`);
}
function waitFor(pred, label) {
  return new Promise((res, rej) => {
    const t0 = Date.now();
    const iv = setInterval(() => {
      const hit = msgs.find(pred);
      if (hit) { clearInterval(iv); res(hit); }
      else if (Date.now() - t0 > 15000) { clearInterval(iv); rej(new Error("timeout: " + label)); }
    }, 30);
  });
}

send({ jsonrpc: "2.0", id: 1, method: "initialize", params: { rootUri: pathToFileURL(work).toString() } });
const initR = await waitFor((m) => m.id === 1, "initialize");
if (!initR.result.capabilities.definitionProvider) throw new Error("missing definitionProvider");
send({ jsonrpc: "2.0", method: "initialized", params: {} });
send({ jsonrpc: "2.0", method: "textDocument/didOpen", params: { textDocument: { uri, languageId: "yaza", version: 1, text: docText } } });
await waitFor((m) => m.method === "textDocument/publishDiagnostics", "diagnostics");
send({ jsonrpc: "2.0", id: 2, method: "textDocument/documentSymbol", params: { textDocument: { uri } } });
const symR = await waitFor((m) => m.id === 2, "documentSymbol");
if (!symR.result.some((s) => s.name === "greet")) throw new Error("greet symbol missing");
send({ jsonrpc: "2.0", id: 3, method: "textDocument/hover", params: { textDocument: { uri }, position: { line: 4, character: 18 } } });
const hovR = await waitFor((m) => m.id === 3, "hover");
if (!hovR.result || !hovR.result.contents.value.includes("greet")) throw new Error("hover missing greet");
send({ jsonrpc: "2.0", id: 4, method: "textDocument/completion", params: { textDocument: { uri }, position: { line: 4, character: 5 } } });
const cmpR = await waitFor((m) => m.id === 4, "completion");
if (!cmpR.result.some((c) => c.label === "arena_scope")) throw new Error("completion missing arena_scope");
send({ jsonrpc: "2.0", id: 5, method: "textDocument/definition", params: { textDocument: { uri }, position: { line: 4, character: 18 } } });
const defR = await waitFor((m) => m.id === 5, "definition");
if (!defR.result || defR.result.range.start.line !== 0) throw new Error("definition wrong line");
send({ jsonrpc: "2.0", id: 6, method: "textDocument/formatting", params: { textDocument: { uri } } });
const fmtR = await waitFor((m) => m.id === 6, "formatting");
if (!Array.isArray(fmtR.result) || fmtR.result.length === 0) throw new Error("formatting returned no edit");
send({ jsonrpc: "2.0", id: 7, method: "shutdown", params: null });
await waitFor((m) => m.id === 7, "shutdown");
send({ jsonrpc: "2.0", method: "exit" });
await new Promise((r) => child.on("close", r));
console.log("  [PASS] yaza lsp JSON-RPC 2.0 (init/diags/sym/hover/comp/def/fmt/shutdown)");
EOF
node "$WORK/lsp_test.mjs" "$CLI" "$WORK"

echo "=== 7. VS Code extension tests ==="
(cd "$PROJECT_DIR/editors/vscode-yaza" && npm test)

echo "FASE5_DX_SMOKE: PASS (7/7)"
