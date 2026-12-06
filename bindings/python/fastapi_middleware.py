"""
ASGI / FastAPI / Starlette Middleware powered by YAZA's native C core.
"""

from __future__ import annotations

import json
import math
import os
from typing import Awaitable, Callable

from yaza_core import YazaCoreError, YazaRateLimiter, YazaSecurity


class YazaRateLimitMiddleware:
    """ASGI HTTP middleware enforcing native 64-shard LRU (or process-shared) token-bucket limits."""

    def __init__(
        self,
        app: Callable,
        capacity: int = 120,
        refill_per_sec: int = 20,
        max_keys: int = 65536,
        shared_name: str | None = None,
        cluster_store: Any = None,
    ):
        self.app = app
        self.cluster_store = cluster_store
        eff_shared = shared_name or os.environ.get("YAZA_RL_SHARED_NAME") or None
        self.limiter = YazaRateLimiter(
            capacity=capacity, refill_per_sec=refill_per_sec, max_keys=max_keys, shared_name=eff_shared
        )

    async def __call__(self, scope: dict, receive: Callable, send: Callable) -> None:
        if scope.get("type") != "http":
            await self.app(scope, receive, send)
            return

        client = scope.get("client") or ("127.0.0.1", 0)
        path = scope.get("path") or "/"
        rl_key = f"{client[0]}:{path}"
        decision = self.limiter.allow(rl_key, 1)
        allowed = decision.allowed
        retry_ms = decision.retry_after_ms
        if allowed and self.cluster_store is not None:
            cres = self.cluster_store.allow(rl_key, 1)
            if hasattr(cres, "__await__"):
                cres = await cres
            if isinstance(cres, dict) and cres.get("allowed") is False:
                allowed = False
                retry_ms = int(cres.get("retry_after_ms", 1000))
        if not allowed:
            retry_sec = str(max(1, math.ceil(retry_ms / 1000.0))).encode("ascii")
            body = json.dumps({"error": "rate_limited", "retry_after_ms": retry_ms}).encode("utf-8")
            await send({
                "type": "http.response.start",
                "status": 429,
                "headers": [
                    (b"content-type", b"application/json"),
                    (b"x-ratelimit-remaining", b"0"),
                    (b"retry-after", retry_sec),
                ],
            })
            await send({"type": "http.response.body", "body": body})
            return

        async def send_with_remaining(message: dict) -> None:
            if message.get("type") == "http.response.start":
                headers = list(message.get("headers") or [])
                headers.append((b"x-ratelimit-remaining", str(decision.remaining).encode("ascii")))
                message = {**message, "headers": headers}
            await send(message)

        await self.app(scope, receive, send_with_remaining)


class YazaJwtAuthMiddleware:
    """ASGI HTTP middleware enforcing pinned HS256 or RS256/ES256/EdDSA JWT authentication."""

    def __init__(
        self,
        app: Callable,
        secret: str | None = None,
        public_key: str | dict | None = None,
        alg: str = "HS256",
        clock_skew_sec: int = 5,
    ):
        self.app = app
        self.alg = alg
        self.secret = secret or os.environ.get("YAZA_JWT_SECRET", "")
        self.public_key = public_key or os.environ.get("YAZA_JWT_PUBLIC_KEY", "")
        self.clock_skew_sec = clock_skew_sec

    async def __call__(self, scope: dict, receive: Callable, send: Callable) -> None:
        if scope.get("type") != "http":
            await self.app(scope, receive, send)
            return

        headers = dict(scope.get("headers") or [])
        auth = headers.get(b"authorization", b"").decode("latin-1")
        key_val = self.secret if self.alg == "HS256" else self.public_key
        if not key_val or not auth.startswith("Bearer "):
            await self._deny(send, "Missing Bearer token")
            return

        token = auth[7:]
        try:
            if self.alg == "HS256":
                claims = YazaSecurity.jwt_verify_hs256(token, self.secret, clock_skew_sec=self.clock_skew_sec)
            else:
                claims = YazaSecurity.jwt_verify_asymmetric(
                    token, self.public_key, expected_alg=self.alg, clock_skew_sec=self.clock_skew_sec
                )
        except YazaCoreError:
            await self._deny(send, "Invalid or expired JWT token")
            return

        scope["yaza_claims"] = claims
        await self.app(scope, receive, send)

    @staticmethod
    async def _deny(send: Callable[[dict], Awaitable[None]], message: str) -> None:
        body = json.dumps({"error": "unauthorized", "message": message}).encode("utf-8")
        await send({
            "type": "http.response.start",
            "status": 401,
            "headers": [(b"content-type", b"application/json")],
        })
        await send({"type": "http.response.body", "body": body})
