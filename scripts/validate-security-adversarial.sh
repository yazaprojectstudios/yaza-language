#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
YAZA_BIN=${YAZA_LLVM_BIN:-"$PROJECT_DIR/build/yaza-llvm"}
YAZABASE_BIN=${YAZABASE_BIN:-"$PROJECT_DIR/build/yazabase-cli"}
CLANG_BIN=${LLVM_CLANG:-clang}
TEMP_ROOT=${TMPDIR:-/tmp}
TEMP_ROOT=${TEMP_ROOT%/}
WORK_DIR=$(mktemp -d "$TEMP_ROOT/yaza-sec-adv.XXXXXX")
SRV_PID=""

cleanup() {
  if [ -n "$SRV_PID" ]; then
    kill "$SRV_PID" >/dev/null 2>&1 || true
    wait "$SRV_PID" >/dev/null 2>&1 || true
  fi
  rm -rf "$WORK_DIR"
}
trap cleanup EXIT HUP INT TERM

export YAZA_STDLIB_DIR="$PROJECT_DIR/std"
export YAZABASE_BIN

echo "==> Security Gate 1: Adversarial Parser & PG Wire Fuzzing (--release + ASan/UBSan)"
YAZA_RT_V1_PROCESS_LIMIT_BYTES=${YAZA_COMPILER_PROCESS_LIMIT_BYTES:-68719476736} \
YAZA_RT_V1_MAX_LIST_VECTOR_BYTES=${YAZA_COMPILER_LIST_VECTOR_LIMIT_BYTES:-68719476736} \
YAZA_RT_V1_MAX_LIST_ITEMS=${YAZA_COMPILER_MAX_LIST_ITEMS:-128000000} \
  "$YAZA_BIN" build --release "$PROJECT_DIR/tests/audit/security_fuzz_corpus_smoke.yz" -o "$WORK_DIR/fuzz-rel"
"$WORK_DIR/fuzz-rel"

YAZA_RT_V1_PROCESS_LIMIT_BYTES=${YAZA_COMPILER_PROCESS_LIMIT_BYTES:-68719476736} \
YAZA_RT_V1_MAX_LIST_VECTOR_BYTES=${YAZA_COMPILER_LIST_VECTOR_LIMIT_BYTES:-68719476736} \
YAZA_RT_V1_MAX_LIST_ITEMS=${YAZA_COMPILER_MAX_LIST_ITEMS:-128000000} \
  "$YAZA_BIN" emit-llvm "$PROJECT_DIR/tests/audit/security_fuzz_corpus_smoke.yz" -o "$WORK_DIR/fuzz.ll"
ASAN_OPTIONS=${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=0
export ASAN_OPTIONS
"$CLANG_BIN" -Wno-override-module -fsanitize=address,undefined -fno-omit-frame-pointer \
  "$WORK_DIR/fuzz.ll" "$PROJECT_DIR/runtime/src/yaza_runtime_v1.c" \
  -I"$PROJECT_DIR/runtime/include" -pthread -lm -o "$WORK_DIR/fuzz-asan"
"$WORK_DIR/fuzz-asan"

echo "==> Security Gate 2: Multi-Line YZA-SEC-004 Static SQLi SAST Audit"
mkdir -p "$WORK_DIR/sast_bad/src"
cat <<'EOF' >"$WORK_DIR/sast_bad/src/bad_repo.yz"
use "std/db/yazabase"

fn vulnerable_lookup(conn: YazaBaseConnection, user_input: Text) -> Result[Text, Text]:
    let q: Text = "SELECT row_id, title FROM tasks WHERE title = '" + user_input + "'"
    let p: TextList = text_list()
    return yazabase_query_csv(conn, q, p)
EOF
if (cd "$WORK_DIR/sast_bad" && "$YAZA_BIN" audit --security --format json >"$WORK_DIR/sast_bad.json" 2>&1); then
  echo "error: yaza audit --security failed to detect cross-line SQLi variable" >&2
  cat "$WORK_DIR/sast_bad.json" >&2
  exit 1
fi
grep -q "YZA-SEC-004" "$WORK_DIR/sast_bad.json"
echo "  [PASS] yaza audit --security flagged multi-line tainted SQL query (YZA-SEC-004)"

echo "==> Security Gate 3: Live Fullstack MVC DAST (SQLi, XSS, CSRF, Auth, Traversal, Smuggling)"
DAST_PORT=$(python3 -c '
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
')
(
  cd "$WORK_DIR"
  "$YAZA_BIN" new --fullstack dast_app >/dev/null
  cd "$WORK_DIR/dast_app"
  "$YAZA_BIN" audit --security >/dev/null

  mkdir -p data
  "$YAZABASE_BIN" set-user ./data ybadmin "Dast-Db-Strong-Password-2026!" >/dev/null
  "$YAZA_BIN" build --release src/admin_setup.yz -o "$WORK_DIR/dast_app/admin_setup_dast"
  YAZA_WEB_ADMIN_USER=admin YAZA_WEB_ADMIN_PASSWORD="Dast-Web-Admin-Password-2026!" \
    "$WORK_DIR/dast_app/admin_setup_dast" >/dev/null

  python3 -c '
import sys
p = "yaza.toml"
s = open(p).read().replace("bind = \"127.0.0.1:8080\"", f"bind = \"127.0.0.1:{sys.argv[1]}\"")
open(p, "w").write(s)
' "$DAST_PORT"
  "$YAZA_BIN" build --release src/main.yz -o "$WORK_DIR/dast_app/dast_server"
)

(
  cd "$WORK_DIR/dast_app"
  YAZABASE_USER=ybadmin \
  YAZABASE_PASSWORD="Dast-Db-Strong-Password-2026!" \
  YAZA_AUTH_SECRET="dast-auth-secret-key-minimum-32-bytes-ok" \
    ./dast_server >"$WORK_DIR/server.log" 2>&1
) &
SRV_PID=$!

PORT=""
ATTEMPT=0
while [ "$ATTEMPT" -lt 100 ]; do
  if ! kill -0 "$SRV_PID" >/dev/null 2>&1; then
    echo "error: fullstack DAST server exited early" >&2
    cat "$WORK_DIR/server.log" >&2 || true
    exit 1
  fi
  if python3 -c "import socket, sys; s = socket.create_connection(('127.0.0.1', int(sys.argv[1])), 0.2); s.close()" "$DAST_PORT" 2>/dev/null; then
    PORT="$DAST_PORT"
    break
  fi
  ATTEMPT=$((ATTEMPT + 1))
  sleep 0.1
done

if [ -z "$PORT" ]; then
  echo "error: fullstack DAST server did not open port $DAST_PORT in time" >&2
  cat "$WORK_DIR/server.log" >&2 || true
  exit 1
fi

python3 - "$PORT" <<'PY'
import http.client
import json
import re
import socket
import sys
import urllib.parse

port = int(sys.argv[1])

def raw_send(payload_bytes: bytes) -> bytes:
    with socket.create_connection(("127.0.0.1", port), timeout=5) as s:
        s.sendall(payload_bytes)
        s.shutdown(socket.SHUT_WR)
        chunks = []
        while True:
            try:
                data = s.recv(4096)
                if not data:
                    break
                chunks.append(data)
            except socket.timeout:
                break
        return b"".join(chunks)

# 1. Baseline & unauthenticated redirect
conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
conn.request("GET", "/healthz")
r = conn.getresponse()
body = r.read().decode()
assert r.status == 200 and '"ok"' in body, f"healthz failed: {r.status} {body}"

conn.request("GET", "/dashboard")
r = conn.getresponse()
_ = r.read()
assert r.status in (302, 303), f"unauth dashboard should redirect, got {r.status}"

# 2. SQLi authentication bypass MUST fail closed (401)
for bad_user in ["admin' OR '1'='1", "' OR TRUE --", "admin'; DROP TABLE tasks; --"]:
    form = urllib.parse.urlencode({"username": bad_user, "password": "wrong"})
    conn.request("POST", "/login", body=form, headers={"Content-Type": "application/x-www-form-urlencoded"})
    r = conn.getresponse()
    _ = r.read()
    assert r.status == 401, f"SQLi login bypass unexpected status {r.status} for {bad_user!r}"

# 3. Valid login -> HttpOnly cookie + CSRF extraction
valid_form = urllib.parse.urlencode({"username": "admin", "password": "Dast-Web-Admin-Password-2026!"})
conn.request("POST", "/login", body=valid_form, headers={"Content-Type": "application/x-www-form-urlencoded"})
r = conn.getresponse()
_ = r.read()
assert r.status == 303, f"valid login failed: {r.status}"
set_cookie = r.getheader("Set-Cookie") or ""
assert "HttpOnly" in set_cookie and "SameSite=Lax" in set_cookie, f"weak cookie flags: {set_cookie}"
cookie_kv = set_cookie.split(";", 1)[0]

conn.request("GET", "/dashboard", headers={"Cookie": cookie_kv})
r = conn.getresponse()
dash_html = r.read().decode()
assert r.status == 200, f"dashboard failed: {r.status}"
m = re.search(r'name="_csrf"\s+value="([^"]+)"', dash_html)
assert m, "CSRF token missing from dashboard HTML"
csrf_token = m.group(1)

# 4. CSRF rejection on JSON & Form mutations
conn.request("POST", "/api/v1/tasks", body=json.dumps({"title": "no-csrf"}), headers={
    "Cookie": cookie_kv, "Accept": "application/json", "Content-Type": "application/json"
})
r = conn.getresponse()
_ = r.read()
assert r.status == 403, f"missing CSRF should 403, got {r.status}"

conn.request("POST", "/api/v1/tasks", body=json.dumps({"title": "bad-csrf"}), headers={
    "Cookie": cookie_kv, "Accept": "application/json", "Content-Type": "application/json", "X-CSRF-Token": "tampered"
})
r = conn.getresponse()
_ = r.read()
assert r.status == 403, f"tampered CSRF should 403, got {r.status}"

# 5. Live SQLi + XSS Stored Payload Tests (must be parameterized & HTML-escaped)
sqli_xss_payloads = [
    "x'; DROP TABLE tasks; --",
    "' OR '1'='1",
    "' UNION SELECT 1,2,3,4,5,6,7 --",
    "<script>alert('xss')</script><img src=x onerror=alert(1)>",
]
for idx, payload in enumerate(sqli_xss_payloads):
    conn.request("POST", "/api/v1/tasks", body=json.dumps({"title": payload, "priority": "high"}), headers={
        "Cookie": cookie_kv,
        "Accept": "application/json",
        "Content-Type": "application/json",
        "X-CSRF-Token": csrf_token,
    })
    r = conn.getresponse()
    res_txt = r.read().decode()
    assert r.status == 201, f"task create #{idx} failed: {r.status} {res_txt}"

conn.request("GET", "/api/v1/tasks", headers={"Cookie": cookie_kv, "Accept": "application/json"})
r = conn.getresponse()
tasks_json = r.read().decode()
assert r.status == 200
parsed_tasks = json.loads(tasks_json)
titles = [t["title"] for t in parsed_tasks]
for p in sqli_xss_payloads:
    assert p in titles, f"payload {p!r} lost or altered in DB: {titles}"

conn.request("GET", "/dashboard", headers={"Cookie": cookie_kv})
r = conn.getresponse()
dash_after = r.read().decode()
assert r.status == 200
assert "<script>alert(" not in dash_after, "Unescaped <script> tag found in SSR output!"
assert "<img src=x onerror=" not in dash_after, "Unescaped onerror XSS payload found in SSR output!"
assert "&lt;script&gt;alert(" in dash_after, "Expected HTML-escaped script tag in SSR output"

# 6. Login brute-force rate limit enforcement (429)
got_429 = False
for attempt in range(25):
    bf = urllib.parse.urlencode({"username": "brute_target_user", "password": f"bad-{attempt}"})
    conn.request("POST", "/login", body=bf, headers={"Content-Type": "application/x-www-form-urlencoded"})
    r = conn.getresponse()
    _ = r.read()
    if r.status == 429:
        got_429 = True
        break
assert got_429, "Brute-force login attempts did not trigger 429 rate limit"

# 7. Path Traversal over raw TCP (bypassing client URL normalization)
for trav_path in ["/public/../../yaza.toml", "/public/%2e%2e/%2e%2e/yaza.toml", "/media/..%2f..%2fyaza.toml"]:
    resp_raw = raw_send(f"GET {trav_path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nConnection: close\r\n\r\n".encode())
    assert b"[database]" not in resp_raw and b"[api]" not in resp_raw, f"Traversal leaked yaza.toml on {trav_path}!"
    assert resp_raw.startswith(b"HTTP/1.1 400") or resp_raw.startswith(b"HTTP/1.1 403") or resp_raw.startswith(b"HTTP/1.1 404"), f"Unexpected status for {trav_path}: {resp_raw[:40]!r}"

# 8. HTTP Request Smuggling over raw TCP
smug_cl_te = b"POST /api/v1/tasks HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n\r\n"
resp_smug = raw_send(smug_cl_te)
assert b"400" in resp_smug[:32] or resp_smug == b"", f"CL+TE smuggling accepted: {resp_smug[:80]!r}"

bare_lf = b"GET /healthz HTTP/1.1\nHost: 127.0.0.1\r\n\r\n"
resp_lf = raw_send(bare_lf)
assert b"400" in resp_lf[:32] or resp_lf == b"", f"Bare LF accepted: {resp_lf[:80]!r}"

bad_hdr_space = b"GET /healthz HTTP/1.1\r\nHost: 127.0.0.1\r\nX Bad: 1\r\nConnection: close\r\n\r\n"
resp_bhs = raw_send(bad_hdr_space)
assert b"400" in resp_bhs[:32] or resp_bhs == b"", f"Space in header name accepted: {resp_bhs[:80]!r}"

# Verify server stays healthy after all attacks
conn2 = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
conn2.request("GET", "/healthz")
r2 = conn2.getresponse()
assert r2.status == 200 and b'"ok"' in r2.read()

print("FULLSTACK_DAST_SECURITY_SUITE: PASS (SQLi, Stored XSS, CSRF, Rate-Limit 429, Traversal, CL+TE Smuggling)")
PY
echo "adversarial-security-validation-ok"
