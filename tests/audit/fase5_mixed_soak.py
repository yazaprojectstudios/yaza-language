#!/usr/bin/env python3
"""Extended 30-second continuous mixed-workload soak against live `yazabase-cli serve`."""
import http.client
import json
import os
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time
import urllib.error
import urllib.request

PROJECT_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CLI = os.path.join(PROJECT_DIR, "build", "yazabase-cli")
HOST = "127.0.0.1"
PORT = 34920
USER = "soakadmin"
PASS = "soakpassword12345!"
DURATION_SEC = int(os.environ.get("F5_SOAK_SECONDS", "30"))
MODES = [int(x) for x in os.environ.get("F5_SOAK_MODES", "0,1,2,3,4,5,6").split(",")]
SECRET = "fase5-mixed-soak-secret-2026-0123456789abcdef"
TOKEN = {"value": ""}


def get_rss_mib(pid: int) -> float:
    out = subprocess.check_output(["ps", "-o", "rss=", "-p", str(pid)], text=True).strip()
    return int(out) / 1024.0 if out else 0.0


THREAD_LOCAL = threading.local()


def _get_conn():
    conn = getattr(THREAD_LOCAL, "conn", None)
    if conn is None:
        conn = http.client.HTTPConnection(HOST, PORT, timeout=5)
        THREAD_LOCAL.conn = conn
    return conn


def _reset_conn():
    conn = getattr(THREAD_LOCAL, "conn", None)
    if conn is not None:
        try:
            conn.close()
        except Exception:
            pass
        THREAD_LOCAL.conn = None


def post_sql(sql: str):
    payload = json.dumps({"sql": sql}).encode("utf-8")
    headers = {
        "Content-Type": "application/json",
        "Authorization": "Bearer " + TOKEN["value"],
        "Connection": "keep-alive",
    }
    last_exc = None
    for _ in range(2):
        conn = _get_conn()
        try:
            conn.request("POST", "/api/v1/sql", body=payload, headers=headers)
            resp = conn.getresponse()
            body = resp.read().decode("utf-8", "replace")
            return resp.status, body
        except (http.client.HTTPException, OSError) as exc:
            last_exc = exc
            _reset_conn()
    raise last_exc


def main():
    work = tempfile.mkdtemp(prefix="f5_soak_")
    srv = None
    try:
        subprocess.check_call([CLI, "init", work, "soakdb"], stdout=subprocess.DEVNULL)
        subprocess.check_call([CLI, "set-user", work, USER, PASS], stdout=subprocess.DEVNULL)
        subprocess.check_call(
            [CLI, "sql", work, "soakdb", "CREATE TABLE soak_t (id BIGINT PRIMARY KEY, val BIGINT, note TEXT)"],
            stdout=subprocess.DEVNULL,
        )
        for i in range(1, 51):
            subprocess.check_call(
                [CLI, "sql", work, "soakdb", f"INSERT INTO soak_t (id, val, note) VALUES ({i}, {i * 10}, 'init-{i}')"],
                stdout=subprocess.DEVNULL,
            )

        env = os.environ.copy()
        env.pop("PORT", None)
        env["YAZABASE_API_SECRET"] = SECRET
        srv = subprocess.Popen(
            [CLI, "serve", work, "soakdb", "--host", HOST, "--http-port", str(PORT)],
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=open(os.environ.get("F5_SOAK_SRV_LOG", os.devnull), "w"),
        )
        # Wait for healthz
        deadline = time.time() + 10.0
        while time.time() < deadline:
            try:
                with urllib.request.urlopen(f"http://{HOST}:{PORT}/healthz", timeout=1) as r:
                    if r.status == 200:
                        break
            except Exception:
                time.sleep(0.1)
        else:
            raise RuntimeError("yazabase serve did not become ready")

        tok_req = urllib.request.Request(
            f"http://{HOST}:{PORT}/api/v1/auth/token",
            data=json.dumps({"username": USER, "password": PASS}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(tok_req, timeout=5) as r:
            TOKEN["value"] = json.loads(r.read().decode("utf-8"))["token"]

        stop_at = time.time() + DURATION_SEC
        lock = threading.Lock()
        stats = {"ok": 0, "err_expected": 0, "err_unexpected": 0, "abrupt": 0, "ins": 0}
        next_id = 100

        def worker(wid: int):
            nonlocal next_id
            step = 0
            while time.time() < stop_at:
                step += 1
                mode = MODES[step % len(MODES)]
                try:
                    if mode == 0 or mode == 1:
                        # Cold unique SELECT
                        st, _ = post_sql(f"SELECT id, val FROM soak_t WHERE id = {(step + wid * 7) % 50 + 1} AND val >= {step % 5}")
                        key = "ok" if st == 200 else "err_unexpected"
                    elif mode == 2:
                        with lock:
                            rid = next_id
                            next_id += 1
                        st, _ = post_sql(f"INSERT INTO soak_t (id, val, note) VALUES ({rid}, {step}, 'w{wid}-{step}')")
                        if st == 200:
                            with lock:
                                stats["ins"] += 1
                            key = "ok"
                        else:
                            key = "err_unexpected"
                    elif mode == 3:
                        st, _ = post_sql(f"UPDATE soak_t SET val = {step} WHERE id = {(wid % 50) + 1}")
                        key = "ok" if st == 200 else "err_unexpected"
                    elif mode == 4:
                        st, _ = post_sql("SELECT FROM BROKEN SYNTAX!!!")
                        key = "err_expected" if st >= 400 else "err_unexpected"
                    elif mode == 5:
                        st1, body1 = post_sql("BEGIN")
                        st2, body2 = post_sql("ROLLBACK")
                        if st1 == 400 and "group-commit" in body1 and st2 == 400 and "group-commit" in body2:
                            key = "err_expected"
                        else:
                            key = "err_unexpected"
                    else:
                        # Abrupt client socket disconnect (RST via SO_LINGER to avoid TIME_WAIT pileup)
                        s = socket.create_connection((HOST, PORT), timeout=2)
                        s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                        s.sendall(b"POST /api/v1/sql HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 50\r\n\r\n{\"sql\":\"SEL")
                        s.close()
                        time.sleep(0.005)
                        key = "abrupt"
                except Exception:
                    key = "err_unexpected"
                with lock:
                    stats[key] += 1

        rss_samples = []
        rss_samples.append((0, round(get_rss_mib(srv.pid), 2)))
        threads = [threading.Thread(target=worker, args=(w,)) for w in range(4)]
        for t in threads:
            t.start()
        for sec in [x for x in (10, 20, 30) if x <= DURATION_SEC]:
            rem = (stop_at - DURATION_SEC + sec) - time.time()
            if rem > 0:
                time.sleep(rem)
            if srv.poll() is not None:
                raise RuntimeError(f"yazabase serve crashed at {sec}s (rc={srv.returncode})")
            rss_samples.append((sec, round(get_rss_mib(srv.pid), 2)))
        for t in threads:
            t.join()

        st_cnt, body_cnt = post_sql("SELECT COUNT(*) FROM soak_t")
        if st_cnt != 200:
            raise RuntimeError(f"post-soak COUNT(*) failed: {st_cnt} {body_cnt}")
        parsed_cnt = json.loads(body_cnt)
        actual_rows = parsed_cnt["rows"][0][0]
        expected_rows = 50 + stats["ins"]
        print(f"soak_stats={json.dumps(stats)}")
        print(f"rss_samples_mib={rss_samples}")
        print(f"post_soak_count_body={body_cnt.strip()}")
        if actual_rows != expected_rows:
            raise RuntimeError(f"row count mismatch: got {actual_rows}, expected {expected_rows}")
        if stats["err_unexpected"] > 0:
            raise RuntimeError(f"unexpected HTTP errors observed: {stats['err_unexpected']}")
        if srv.poll() is not None:
            raise RuntimeError("server exited during soak")
        rss_start = rss_samples[0][1]
        rss_end = rss_samples[-1][1]
        if rss_end > max(128.0, rss_start * 3.0):
            raise RuntimeError(f"RSS grew unbounded: {rss_start} -> {rss_end} MiB")
        print("FASE5_MIXED_SOAK: PASS")
    finally:
        if srv is not None and srv.poll() is None:
            srv.terminate()
            try:
                srv.wait(timeout=5)
            except subprocess.TimeoutExpired:
                srv.kill()
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
