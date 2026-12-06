import asyncio
import os
import shutil
import time

from yaza_core import YazaRateLimiter, YazaSecurity
from yazabase import connect
from engine import create_engine
from fastapi_middleware import YazaJwtAuthMiddleware, YazaRateLimitMiddleware


def test_core_primitives():
    lim = YazaRateLimiter(capacity=2, refill_per_sec=1, max_keys=256)
    try:
        assert lim.allow("client:1").allowed is True
        assert lim.allow("client:1").allowed is True
        denied = lim.allow("client:1")
        assert denied.allowed is False
        assert denied.retry_after_ms >= 1
    finally:
        lim.close()

    now = int(time.time())
    tok = YazaSecurity.jwt_sign_hs256({"sub": "py-dev", "exp": now + 60}, "secret-key")
    claims = YazaSecurity.jwt_verify_hs256(tok, "secret-key", clock_skew_sec=5, now_sec=now)
    assert claims["sub"] == "py-dev"

    wh = YazaSecurity.webhook_sign_v1('{"paid":true}', "wh_sec", timestamp_sec=now)
    assert YazaSecurity.webhook_verify_v1(wh, '{"paid":true}', "wh_sec", tolerance_sec=60, now_sec=now) is True
    assert YazaSecurity.webhook_verify_v1(wh, '{"paid":false}', "wh_sec", tolerance_sec=60, now_sec=now) is False

    h = YazaSecurity.password_hash("python-yaza-pass")
    assert YazaSecurity.password_verify("python-yaza-pass", h) is True
    assert YazaSecurity.password_verify("wrong", h) is False

    assert YazaSecurity.html_escape("<img onerror=1>") == "&lt;img onerror=1&gt;"
    assert YazaSecurity.canonicalize_path("/v1//users/./profile") == "/v1/users/profile"
    assert YazaSecurity.is_reserved_ip("10.0.0.5") is True
    assert YazaSecurity.is_reserved_ip("1.1.1.1") is False

    async def run_asgi():
        events = []

        async def downstream(scope, receive, send):
            await send({"type": "http.response.start", "status": 200, "headers": []})
            await send({"type": "http.response.body", "body": b"ok"})

        app = YazaRateLimitMiddleware(YazaJwtAuthMiddleware(downstream, secret="secret-key"), capacity=2, refill_per_sec=1)

        async def send(msg):
            events.append(msg)

        async def receive():
            return {"type": "http.request", "body": b""}

        await app({"type": "http", "client": ("1.2.3.4", 1234), "path": "/api", "headers": [(b"authorization", b"Bearer " + tok.encode("ascii"))]}, receive, send)
        assert events[0]["status"] == 200

    asyncio.run(run_asgi())

    db_dir = "/tmp/yazabase_py_test"
    if os.path.exists(db_dir):
        shutil.rmtree(db_dir)
    with connect(db_dir, "main") as db:
        db.execute("CREATE TABLE items (id integer primary key, title text);")
        db.execute("INSERT INTO items VALUES (?, ?);", [1, "https://fastapi.yaza:9000/ok"])
        rows = db.execute("SELECT * FROM items WHERE id = ?;", [1])
        assert len(rows) == 1
        assert rows[0]["id"] == 1 and type(rows[0]["id"]) is int
        assert rows[0]["title"] == "https://fastapi.yaza:9000/ok"
        db.execute("CREATE TABLE metrics (id integer primary key, ratio double, active boolean, note text);")
        db.execute("INSERT INTO metrics VALUES (?, ?, ?, ?);", [5, 1.75, True, None])
        m = db.execute("SELECT * FROM metrics WHERE id = ?;", [5])
        assert m[0]["id"] == 5 and type(m[0]["ratio"]) is float and m[0]["active"] is True and m[0]["note"] is None

    dbapi_dir = "/tmp/yazabase_py_dbapi_test"
    if os.path.exists(dbapi_dir):
        shutil.rmtree(dbapi_dir)
    eng = create_engine(mode="full", db_dir=dbapi_dir, db_name="app")
    try:
        cur = eng.db.cursor()
        cur.execute("CREATE TABLE products (id integer primary key, name text, price double, live boolean);")
        cur.execute("INSERT INTO products VALUES (%s, %s, %s, %s);", (22, "DB-API 2.0", 49.5, True))
        cur.execute("SELECT * FROM products WHERE id = %s;", (22,))
        rec = cur.fetchone()
        assert rec == (22, "DB-API 2.0", 49.5, True)
        assert [d[0] for d in cur.description] == ["id", "name", "price", "live"]
    finally:
        eng.close()

    shm_name = f"py_shm_{os.getpid()}"
    YazaRateLimiter.unlink_shared(shm_name)
    s1 = YazaRateLimiter(capacity=2, refill_per_sec=1, max_keys=256, shared_name=shm_name)
    s2 = YazaRateLimiter(capacity=2, refill_per_sec=1, max_keys=256, shared_name=shm_name)
    try:
        assert s1.allow("py:shared").allowed is True
        assert s2.allow("py:shared").allowed is True
        assert s1.allow("py:shared").allowed is False
    finally:
        s1.close()
        s2.close()
        YazaRateLimiter.unlink_shared(shm_name)

    print(
        f"Python yaza_core tests passed! (core={YazaSecurity.version()}, "
        f"argon2={YazaSecurity.has_argon2()}, asym_jwt={YazaSecurity.has_asymmetric_jwt()})"
    )


if __name__ == "__main__":
    test_core_primitives()
