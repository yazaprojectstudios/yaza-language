#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
COMPILER=${YAZA_LLVM_COMPILER:-"$PROJECT_DIR/build/yaza-llvm"}
WORK_DIR=$(mktemp -d "${TMPDIR:-/tmp}/yaza-profile-switch.XXXXXX")
SERVER_PID=""

cleanup() {
  if [ -n "$SERVER_PID" ]; then
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
  fi
  rm -rf "$WORK_DIR"
}
trap cleanup EXIT HUP INT TERM

if [ ! -x "$COMPILER" ]; then
  printf 'error: compiler not found: %s\n' "$COMPILER" >&2
  exit 127
fi

cd "$PROJECT_DIR"
SERVER_BIN=${YAZA_PREBUILT_SERVER_BIN:-"$WORK_DIR/server_bin"}
if [ -z "${YAZA_PREBUILT_SERVER_BIN:-}" ]; then
  printf '==> Step 1: Compiling single release server binary (compiled ONCE)...\n'
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime" \
    "$COMPILER" build --release tests/stdlib/toml_profile_switch_server.yz -o "$SERVER_BIN"
fi

cat <<'EOF' > "$WORK_DIR/verify_profile.py"
import concurrent.futures
import http.client
import json
import os
import subprocess
import sys
import time
import urllib.request

server_bin = sys.argv[1]
work_dir = sys.argv[2]
toml_path = os.path.join(work_dir, "yaza.toml")
ready_path = os.path.join(work_dir, "ready.port")

def start_with_toml(toml_text, env_extra=None):
    if os.path.exists(ready_path):
        os.remove(ready_path)
    with open(toml_path, "w") as f:
        f.write(toml_text)
    env = os.environ.copy()
    env["YAZA_CONFIG_PATH"] = toml_path
    env["YAZA_READY_FILE"] = ready_path
    env["YAZA_TEST_HOLD_MS"] = "300"
    if env_extra:
        env.update(env_extra)
    proc = subprocess.Popen([server_bin], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    for _ in range(100):
        if os.path.exists(ready_path):
            raw = open(ready_path).read().strip()
            if raw.isdigit():
                return proc, int(raw)
        if proc.poll() is not None:
            out, err = proc.communicate()
            raise RuntimeError(f"Server exited early ({proc.returncode}): {out.decode()} {err.decode()}")
        time.sleep(0.05)
    proc.kill()
    raise RuntimeError("Timeout waiting for YAZA_READY_FILE")

def stop_server(proc, port):
    try:
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=2)
        conn.request("GET", "/shutdown")
        conn.getresponse().read()
        conn.close()
    except Exception:
        pass
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        proc.terminate()
        proc.wait(timeout=3)

def http_req(port, method, path, body=b"", timeout=4):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)
    hdrs = {"Connection": "close"}
    if body:
        hdrs["Content-Length"] = str(len(body))
    conn.request(method, path, body=body, headers=hdrs)
    resp = conn.getresponse()
    data = resp.read()
    hdr_map = {k.lower(): v for k, v in resp.getheaders()}
    conn.close()
    return resp.status, hdr_map, data.decode("utf-8", errors="replace")

def bench_keepalive(port, total_reqs=600, concurrency=8):
    per = total_reqs // concurrency
    t0 = time.perf_counter()
    def worker(_):
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
        ok = 0
        for _ in range(per):
            conn.request("GET", "/ok", headers={"Connection": "keep-alive"})
            r = conn.getresponse()
            r.read()
            if r.status == 200:
                ok += 1
        conn.close()
        return ok
    with concurrent.futures.ThreadPoolExecutor(max_workers=concurrency) as ex:
        counts = list(ex.map(worker, range(concurrency)))
    dt = time.perf_counter() - t0
    assert sum(counts) == per * concurrency
    return (per * concurrency) / dt

# ==============================================================================
# Case 1: low_memory profile
# ==============================================================================
p1, port1 = start_with_toml("""
[api]
bind = "127.0.0.1:19991"
max_request_body_bytes = 32768
[api.resources]
profile = "low_memory"
worker_threads = "auto"
reactor_threads = 2
""")
try:
    st, _, body = http_req(port1, "GET", "/info")
    assert st == 200
    info = json.loads(body)
    assert info["profile"] == "low_memory"
    assert info["arena_mode"] == "fixed"
    assert info["max_in_flight"] == 8
    assert info["worker_threads"] <= 8
    assert info["reactor_threads"] == 2
    assert info["req_budget"] == 8388608
    assert info["render_budget"] == 262144
    assert info["process_arena_limit"] == 134217728

    st_m, _, prom = http_req(port1, "GET", "/metrics")
    assert st_m == 200
    assert "yaza_reactor_threads 2" in prom
    assert "yaza_reactor_max_in_flight 8" in prom

    # Body > 32KiB -> early 413
    st_413, _, _ = http_req(port1, "POST", "/ok", body=b"x" * 40000)
    assert st_413 == 413

    # Concurrency > max_in_flight (8): 12 simultaneous held requests -> some must hit 503
    with concurrent.futures.ThreadPoolExecutor(max_workers=12) as ex:
        futs = [ex.submit(http_req, port1, "GET", "/ok?hold=1") for _ in range(12)]
        statuses = [f.result()[0] for f in futs]
    assert 503 in statuses and 200 in statuses, f"Expected 503 under low_memory burst, got {statuses}"
    rps1 = bench_keepalive(port1, 600, 8)
    print(f"[PASS] Case 1 (low_memory)      : workers={info['worker_threads']}, reactors={info['reactor_threads']}, max_in_flight={info['max_in_flight']}, req_arena=8MiB, statuses_under_12={statuses.count(200)}x200/{statuses.count(503)}x503, keepalive={rps1:,.0f} req/s")
finally:
    stop_server(p1, port1)

# ==============================================================================
# Case 2: balanced profile (SAME binary, NO recompile)
# ==============================================================================
p2, port2 = start_with_toml("""
[api]
bind = "127.0.0.1:19992"
max_request_body_bytes = 1048576
[api.resources]
profile = "balanced"
worker_threads = "auto"
reactor_threads = "auto"
""")
try:
    st, _, body = http_req(port2, "GET", "/info")
    assert st == 200
    info = json.loads(body)
    assert info["profile"] == "balanced"
    assert info["arena_mode"] == "adaptive"
    assert info["max_in_flight"] == 32
    assert info["req_budget"] == 67108864
    assert info["render_budget"] == 1048576
    assert info["process_arena_limit"] == 536870912

    st_m, _, prom = http_req(port2, "GET", "/metrics")
    assert f"yaza_reactor_threads {info['reactor_threads']}" in prom
    assert "yaza_reactor_max_in_flight 32" in prom

    # Same 40KB body that returned 413 in Case 1 now passes with 200 OK
    st_200, _, b200 = http_req(port2, "POST", "/ok", body=b"x" * 40000)
    assert st_200 == 200 and json.loads(b200)["body_len"] == 40000

    # Same 12 simultaneous held requests now ALL pass 200 OK (0 x 503!)
    with concurrent.futures.ThreadPoolExecutor(max_workers=12) as ex:
        futs = [ex.submit(http_req, port2, "GET", "/ok?hold=1") for _ in range(12)]
        statuses = [f.result()[0] for f in futs]
    assert statuses.count(200) == 12, f"Expected all 12 200 OK under balanced, got {statuses}"
    rps2 = bench_keepalive(port2, 600, 8)
    print(f"[PASS] Case 2 (balanced)        : workers={info['worker_threads']}, reactors={info['reactor_threads']}, max_in_flight={info['max_in_flight']}, req_arena=64MiB, 12xHold=12x200/0x503, keepalive={rps2:,.0f} req/s")
finally:
    stop_server(p2, port2)

# ==============================================================================
# Case 3: throughput profile (SAME binary, NO recompile)
# ==============================================================================
p3, port3 = start_with_toml("""
[api]
bind = "127.0.0.1:19993"
max_request_body_bytes = 16777216
[api.resources]
profile = "throughput"
worker_threads = "auto"
reactor_threads = "auto"
""")
try:
    st, _, body = http_req(port3, "GET", "/info")
    assert st == 200
    info = json.loads(body)
    assert info["profile"] == "throughput"
    assert info["arena_mode"] == "adaptive"
    assert info["max_in_flight"] == 128
    assert info["req_budget"] == 268435456
    assert info["render_budget"] == 4194304
    assert info["process_arena_limit"] == 2147483648
    st_m, _, prom = http_req(port3, "GET", "/metrics")
    assert "yaza_reactor_max_in_flight 128" in prom
    rps3 = bench_keepalive(port3, 800, 16)
    print(f"[PASS] Case 3 (throughput)      : workers={info['worker_threads']}, reactors={info['reactor_threads']}, max_in_flight={info['max_in_flight']}, req_arena=256MiB, keepalive(c=16)={rps3:,.0f} req/s")
finally:
    stop_server(p3, port3)

# ==============================================================================
# Case 4: Mixed Per-Endpoint QoS Profiles + 3-Level Bulkhead (SAME binary)
# ==============================================================================
p4, port4 = start_with_toml("""
[api]
bind = "127.0.0.1:19994"
max_request_body_bytes = 65536
default_endpoint_profile = "standard"

[api.resources]
profile = "balanced"
process_arena_limit = "768MiB"
max_in_flight = 32
worker_threads = 6
reactor_threads = 2

[api.profiles.probe]
request_arena_floor = "32KiB"
request_arena_initial = "64KiB"
request_arena_ceiling = "128KiB"
max_request_body_bytes = 0
read_timeout_ms = 2000

[api.profiles.standard]
request_arena_floor = "256KiB"
request_arena_initial = "1MiB"
request_arena_ceiling = "4MiB"
max_request_body_bytes = 65536
read_timeout_ms = 10000

[api.profiles.heavy_upload]
request_arena_floor = "1MiB"
request_arena_initial = "4MiB"
request_arena_ceiling = "64MiB"
max_request_body_bytes = 16777216
read_timeout_ms = 60000
max_in_flight = 6
retry_after_sec = 2

[api.profiles.report_export]
request_arena_floor = "512KiB"
request_arena_initial = "2MiB"
request_arena_ceiling = "32MiB"
max_request_body_bytes = 16384
read_timeout_ms = 20000
max_in_flight = 4
retry_after_sec = 3

[api.routes]
"GET|HEAD /healthz"          = "probe"
"GET /metrics"               = "probe"
"GET|POST /api/v1/reports/*" = "report_export"

[[api.endpoints]]
matches = [
    "/api/v1/media/attachment",
    "/api/v1/imports/csv"
]
methods = ["POST"]
profile = "heavy_upload"
max_in_flight = 1

[[api.endpoints]]
match = "/api/v1/media/avatar"
methods = ["POST"]
profile = "heavy_upload"
max_request_body_bytes = 2097152
max_in_flight = 3
""")
try:
    # Distinct per-endpoint arena budgets on ONE live server:
    _, _, j_hz = http_req(port4, "GET", "/healthz")
    _, _, j_std = http_req(port4, "GET", "/api/v1/orders")
    _, _, j_rep = http_req(port4, "GET", "/api/v1/reports/q4")
    assert json.loads(j_hz)["req_budget"] == 131072
    assert json.loads(j_std)["req_budget"] == 4194304
    assert json.loads(j_rep)["req_budget"] == 33554432

    # Body limits differ per method/route:
    # - GET /healthz ("GET|HEAD /healthz" -> probe, max_body=0) rejects 1B -> 413
    # - POST /api/v1/reports/q4 (report_export, max_body=16KiB) rejects 20KB -> 413
    # - POST /api/v1/orders (default standard, max_body=64KiB) rejects 70KB -> 413
    # - POST /api/v1/media/attachment (heavy_upload, max_body=16MiB) accepts 70KB -> 200!
    assert http_req(port4, "GET", "/healthz", body=b"x")[0] == 413
    assert http_req(port4, "POST", "/api/v1/reports/q4", body=b"x" * 20000)[0] == 413
    assert http_req(port4, "POST", "/api/v1/orders", body=b"x" * 70000)[0] == 413
    st_up, _, j_up = http_req(port4, "POST", "/api/v1/media/attachment", body=b"x" * 70000)
    assert st_up == 200 and json.loads(j_up)["req_budget"] == 67108864

    # Hold attachment (sub-cap 1) -> imports/csv gets 503 Retry-After: 2, while /healthz and /avatar still return 200!
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as ex:
        f_hold = ex.submit(http_req, port4, "POST", "/api/v1/media/attachment?hold=1")
        time.sleep(0.08)
        st_csv, hdr_csv, _ = http_req(port4, "POST", "/api/v1/imports/csv")
        st_av, _, _ = http_req(port4, "POST", "/api/v1/media/avatar")
        st_hz2, _, _ = http_req(port4, "GET", "/healthz")
        st_hold, _, _ = f_hold.result()
    assert st_hold == 200
    assert st_csv == 503 and hdr_csv.get("retry-after") == "2", f"Expected 503 Retry-After:2, got {st_csv} {hdr_csv}"
    assert st_av == 200
    assert st_hz2 == 200
    print("[PASS] Case 4 (Mixed QoS)       : /healthz=128KiB(413@1B), /orders=4MiB(413@70KB), /reports=32MiB, /attachment=64MiB(200@70KB, subcap 503 Retry-After:2 isolated)")
finally:
    stop_server(p4, port4)

# ==============================================================================
# Case 5: Env override over yaza.toml (NO edit needed)
# ==============================================================================
p5, port5 = start_with_toml("""
[api]
bind = "127.0.0.1:19995"
[api.resources]
profile = "throughput"
""", env_extra={"YAZA_MAX_IN_FLIGHT": "4", "YAZA_REACTOR_THREADS": "1", "YAZA_WORKER_THREADS": "2"})
try:
    st, _, body = http_req(port5, "GET", "/info")
    assert st == 200
    info = json.loads(body)
    assert info["max_in_flight"] == 4
    assert info["reactor_threads"] == 1
    assert info["worker_threads"] == 2
    print("[PASS] Case 5 (Env Override)    : YAZA_MAX_IN_FLIGHT=4, YAZA_REACTOR_THREADS=1, YAZA_WORKER_THREADS=2 applied over throughput TOML")
finally:
    stop_server(p5, port5)

print("ALL_TOML_PROFILE_SWITCH_TESTS: PASS")
EOF

python3 "$WORK_DIR/verify_profile.py" "$SERVER_BIN" "$WORK_DIR"
