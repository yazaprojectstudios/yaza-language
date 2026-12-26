#!/usr/bin/env python3
"""End-to-end live 2-node HA auto-replication, encrypted WAL archiving & auto-failover smoke test."""
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

REPO = "/Users/yahyaz/Documents/yaza-core/yaza-language-public"
CLI = os.path.join(REPO, "build", "yazabase-cli")
SECRET = "fase2b-ha-archive-smoke-secret-2026-0123456789"
ARCH_KEY = "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20"
P_PORT = 34501
R_PORT = 34502
DB_NAME = "hadb"


def http_req(method, url, token=None, body=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    data = json.dumps(body).encode("utf-8") if body is not None else None
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=3.0) as resp:
            return resp.status, json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        raw = exc.read().decode("utf-8", errors="replace")
        try:
            parsed = json.loads(raw)
        except Exception:
            parsed = {"raw": raw}
        return exc.code, parsed


def wait_health(url, timeout=8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            st, body = http_req("GET", url)
            if st == 200 and body.get("status") == "ready":
                return body
        except Exception:
            pass
        time.sleep(0.1)
    raise RuntimeError(f"timed out waiting for {url}")


def main():
    tmp = tempfile.mkdtemp(prefix="fase2b_ha_smoke_")
    p_dir = os.path.join(tmp, "primary")
    r_dir = os.path.join(tmp, "replica")
    a_dir = os.path.join(tmp, "archive")
    os.makedirs(p_dir)
    os.makedirs(r_dir)
    os.makedirs(a_dir)

    p_proc = None
    r_proc = None
    try:
        # 1. Init primary, seed schema + 2 rows, create admin user, backup to replica
        subprocess.check_call([CLI, "init", p_dir, DB_NAME])
        subprocess.check_call([CLI, "sql", p_dir, DB_NAME, "CREATE TABLE items (id INTEGER PRIMARY KEY, label TEXT)"])
        subprocess.check_call([CLI, "sql", p_dir, DB_NAME, "INSERT INTO items (id, label) VALUES (1, 'seed-1'), (2, 'seed-2')"])
        subprocess.check_call([CLI, "set-user", p_dir, "admin", "adminpass12345678!"])
        subprocess.check_call([CLI, "backup", p_dir, DB_NAME, r_dir])

        # Copy auth store to replica so token issuance works if needed
        for auth_file in glob.glob(os.path.join(p_dir, "*auth*")):
            shutil.copy2(auth_file, r_dir)

        env = os.environ.copy()
        env.pop("PORT", None)
        env["YAZABASE_API_SECRET"] = SECRET

        # 2. Start Primary with continuous encrypted WAL archiving
        p_log = open(os.path.join(tmp, "primary.log"), "w")
        p_proc = subprocess.Popen(
            [
                CLI, "serve", p_dir, DB_NAME,
                "--host", "127.0.0.1", "--http-port", str(P_PORT),
                "--role", "primary", "--node-id", "primary-1",
                "--wal-archive-dir", a_dir, "--wal-archive-interval-ms", "250",
                "--wal-archive-key", ARCH_KEY,
            ],
            env=env, stdout=p_log, stderr=subprocess.STDOUT,
        )

        # 3. Start Replica with continuous pull + auto-failover
        r_log = open(os.path.join(tmp, "replica.log"), "w")
        r_proc = subprocess.Popen(
            [
                CLI, "serve", r_dir, DB_NAME,
                "--host", "127.0.0.1", "--http-port", str(R_PORT),
                "--role", "replica", "--node-id", "replica-1",
                "--replicate-from", f"127.0.0.1:{P_PORT}",
                "--replicate-interval-ms", "250",
                "--ha-auto-promote-timeout-ms", "1500",
            ],
            env=env, stdout=r_log, stderr=subprocess.STDOUT,
        )

        # 4. Verify healthz telemetry
        ph = wait_health(f"http://127.0.0.1:{P_PORT}/healthz")
        rh = wait_health(f"http://127.0.0.1:{R_PORT}/healthz")
        print("primary healthz:", ph)
        print("replica healthz:", rh)
        assert ph["archive_enabled"] is True and ph["node_role"] == "primary", ph
        assert rh["replica_sync_enabled"] is True and rh["auto_failover_enabled"] is True and rh["node_role"] == "replica", rh

        # Obtain admin YWT token from primary (same secret works on replica)
        st, tok_body = http_req(
            "POST", f"http://127.0.0.1:{P_PORT}/api/v1/auth/token",
            body={"username": "admin", "password": "adminpass12345678!"},
        )
        assert st == 200 and "token" in tok_body, (st, tok_body)
        tok = tok_body["token"]

        # 5. Replica must reject write with 409 READ_ONLY_REPLICA
        st, w_err = http_req(
            "POST", f"http://127.0.0.1:{R_PORT}/api/v1/sql", token=tok,
            body={"sql": "INSERT INTO items (id, label) VALUES (99, 'blocked')"},
        )
        print("replica write reject:", st, w_err)
        assert st == 409 and w_err.get("error", {}).get("code") == "READ_ONLY_REPLICA", (st, w_err)

        # 6. Insert 3 rows on Primary
        for idx in (3, 4, 5):
            st, ir = http_req(
                "POST", f"http://127.0.0.1:{P_PORT}/api/v1/sql", token=tok,
                body={"sql": f"INSERT INTO items (id, label) VALUES ({idx}, 'rep-{idx}')"},
            )
            assert st == 200, (idx, st, ir)

        # 7. Poll Replica for automatic replication convergence (no manual trigger!)
        deadline = time.time() + 4.0
        got_count = None
        while time.time() < deadline:
            st, qr = http_req(
                "POST", f"http://127.0.0.1:{R_PORT}/api/v1/sql", token=tok,
                body={"sql": "SELECT COUNT(*) FROM items"},
            )
            if st == 200 and qr.get("rows"):
                got_count = qr["rows"][0][0]
                if got_count == 5:
                    break
            time.sleep(0.2)
        print("replica replicated count:", got_count)
        assert got_count == 5, f"expected replicated count 5, got {got_count}"

        # 8. Verify continuous encrypted WAL archiving
        deadline = time.time() + 3.0
        ph2 = ph
        while time.time() < deadline:
            _, ph2 = http_req("GET", f"http://127.0.0.1:{P_PORT}/healthz")
            if ph2.get("archive_chunks", 0) >= 1:
                break
            time.sleep(0.2)
        print("primary archive status:", ph2)
        assert ph2.get("archive_chunks", 0) >= 1, ph2
        assert os.path.exists(os.path.join(a_dir, f"{DB_NAME}.base.meta"))
        assert os.path.exists(os.path.join(a_dir, f"{DB_NAME}.chunks"))
        assert os.path.exists(os.path.join(a_dir, f"{DB_NAME}.chunks.sig"))
        enc_chunks = glob.glob(os.path.join(a_dir, f"{DB_NAME}.wal.*.enc"))
        print("archived encrypted WAL chunks:", [os.path.basename(p) for p in enc_chunks])
        assert len(enc_chunks) >= 1, "missing encrypted WAL chunk files"

        # 9. Kill Primary & verify automatic replica promotion + write acceptance
        p_proc.terminate()
        p_proc.wait(timeout=5.0)
        p_proc = None

        deadline = time.time() + 5.0
        rh2 = rh
        while time.time() < deadline:
            _, rh2 = http_req("GET", f"http://127.0.0.1:{R_PORT}/healthz")
            if rh2.get("node_role") == "primary":
                break
            time.sleep(0.2)
        print("replica post-failover healthz:", rh2)
        assert rh2.get("node_role") == "primary" and rh2.get("term", 0) >= 2 and rh2.get("failovers_total", 0) == 1, rh2
        assert os.path.exists(os.path.join(r_dir, "cluster_raft.meta")), "cluster_raft.meta missing after auto-promote"

        st, ir6 = http_req(
            "POST", f"http://127.0.0.1:{R_PORT}/api/v1/sql", token=tok,
            body={"sql": "INSERT INTO items (id, label) VALUES (6, 'after-failover')"},
        )
        assert st == 200, (st, ir6)
        st, qr6 = http_req(
            "POST", f"http://127.0.0.1:{R_PORT}/api/v1/sql", token=tok,
            body={"sql": "SELECT COUNT(*) FROM items"},
        )
        assert st == 200 and qr6["rows"][0][0] == 6, (st, qr6)

        print("fase2b_ha_archive_smoke: PASS")
        return 0
    finally:
        for proc in (p_proc, r_proc):
            if proc is not None and proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3.0)
                except subprocess.TimeoutExpired:
                    proc.kill()
        if os.environ.get("KEEP_TMP") != "1":
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print("kept tmp:", tmp)


if __name__ == "__main__":
    sys.exit(main())
