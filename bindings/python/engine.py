"""
Dual-Mode Engine Bootstrapper for Python / FastAPI applications.

mode="accelerate": Keep existing ORM/Auth; plug in YazaRateLimiter, YazaSecurity, YazaBase, YazaModule.
mode="full":       Full drop-in PEP 249 DB-API 2.0 connection + RateLimit/JWT ASGI middlewares (HS256/RS256/ES256/EdDSA).
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Optional

import dbapi
from yaza_core import YazaRateLimiter, YazaSecurity
from yazabase import YazaBaseConnection


@dataclass
class YazaEngine:
    mode: str
    limiter: YazaRateLimiter
    security: type[YazaSecurity]
    db: Optional[Any] = None

    def close(self) -> None:
        if self.db is not None:
            self.db.close()
        self.limiter.close()


def create_engine(
    mode: str = "accelerate",
    db_dir: Optional[str] = None,
    db_name: str = "main",
    cli_path: Optional[str] = None,
    rate_limit_capacity: int = 120,
    rate_limit_refill_per_sec: int = 20,
    rate_limit_max_keys: int = 65536,
    shared_limiter_name: Optional[str] = None,
) -> YazaEngine:
    if mode not in ("accelerate", "full"):
        raise ValueError("mode must be 'accelerate' or 'full'")
    limiter = YazaRateLimiter(
        capacity=rate_limit_capacity,
        refill_per_sec=rate_limit_refill_per_sec,
        max_keys=rate_limit_max_keys,
        shared_name=shared_limiter_name,
    )
    db = None
    if db_dir:
        db = dbapi.connect(db_dir, db_name, cli_path) if mode == "full" else YazaBaseConnection(db_dir, db_name, cli_path)
    return YazaEngine(mode=mode, limiter=limiter, security=YazaSecurity, db=db)
