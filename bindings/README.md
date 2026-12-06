# YAZA Backend Server Core — Dual-Mode Adoption Guide

Every backend binding (`php`, `node`, `python`, `go`) lets existing applications choose between two modes:

| Mode | Configuration | What Gets Replaced | Best When |
| :--- | :--- | :--- | :--- |
| **Mode 1: `accelerate`** | `YAZA_MODE=accelerate` *(default)* | Hot-path rate limiter, security guards (JWT/Argon2id/XSS/SSRF/HMAC), optional `YazaBase` client & `.yz --shared` modules | Keep existing ORM (Eloquent, Prisma, SQLAlchemy) & DB, speed up security/rate-limiting |
| **Mode 2: `full`** | `YAZA_MODE=full` | Everything in Mode 1 **plus** drop-in DB driver (`YazaPDO`, `PgCompatPool`/`SqliteCompatDatabase`, PEP 249 `dbapi`, Go `database/sql`) & multi-alg JWT (`HS256`, `RS256`, `ES256`, `EdDSA` PEM/JWKS) | Maximum native replacement inside existing PHP/Laravel, Node/Express/Next, Python/FastAPI, or Go servers |

## Quick Switch Examples
- **PHP / Laravel (`bindings/php`)**: `YazaEngine::boot(['mode' => 'full', 'db_dir' => './storage/yb', 'rl_shared_name' => 'laravel_api'])` or set `YAZA_MODE=full` + `YAZA_RL_SHARED_NAME=laravel_api`. Configure `opcache.preload=bindings/php/yaza_core_preload.php` for PHP-FPM (`ffi.enable=preload`).
- **Node.js / Express (`bindings/node`)**: `const engine = createEngine({ mode: 'full', dbDir: './data', sharedLimiterName: 'node_api' })` -> exposes `engine.pg`, `engine.sqlite`, and `middleware.rateLimit({ sharedName, clusterStore })` + `middleware.jwtAuth({ alg: 'RS256', jwks })`.
- **Python / FastAPI (`bindings/python`)**: `eng = create_engine(mode='full', db_dir='./data', shared_limiter_name='py_api')` -> `eng.db` implements PEP 249 DB-API 2.0, plus `YazaRateLimitMiddleware(..., shared_name='py_api', cluster_store=redis_adapter)` and `YazaJwtAuthMiddleware(..., alg='RS256')`.
- **Go (`bindings/go`)**: `eng, _ := SetupEngine(EngineConfig{ Mode: ModeFull, DbDir: "./data" })` + `NewSharedRateLimiter("go_api", ...)` -> opens `database/sql` via `sql.Open("yazabase", ...)` and `HTTPMiddlewareJWTWithAlg("RS256", ...)`.

## Single-Server Multi-Worker vs Multi-Server Clusters
- **Single VPS / Multi-Worker (`PHP-FPM`, `Gunicorn`, Node `cluster`)**: Pass `sharedName` / `YAZA_RL_SHARED_NAME` to share one kernel-backed `mmap` rate-limiter table across all OS worker processes on the same host (zero Redis required).
- **Multi-VM Kubernetes Clusters**: Keep YAZA as the zero-latency L1 burst shield and pass an optional `clusterStore` (e.g. Redis) callback into the rate-limit middleware for global cross-host quotas.

