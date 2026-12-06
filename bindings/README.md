# YAZA Backend Server Core — Dual-Mode Adoption Guide

Every backend binding (`php`, `node`, `python`, `go`) lets existing applications choose between two modes:

| Mode | Configuration | What Gets Replaced | Best When |
| :--- | :--- | :--- | :--- |
| **Mode 1: `accelerate`** | `YAZA_MODE=accelerate` *(default)* | Hot-path rate limiter, security guards (JWT/Argon2id/XSS/SSRF/HMAC), optional `YazaBase` client & `.yz --shared` modules | Keep existing ORM (Eloquent, Prisma, SQLAlchemy) & DB, speed up security/rate-limiting |
| **Mode 2: `full`** | `YAZA_MODE=full` | Everything in Mode 1 **plus** drop-in DB driver (`YazaPDO`, `PgCompatPool`/`SqliteCompatDatabase`, PEP 249 `dbapi`, Go `database/sql`) & multi-alg JWT (`HS256`, `RS256`, `ES256`, `EdDSA` PEM/JWKS) | Maximum native replacement inside existing PHP/Laravel, Node/Express/Next, Python/FastAPI, or Go servers |

## Quick Switch Examples
- **PHP / Laravel (`bindings/php`)**: `YazaEngine::boot(['mode' => 'full', 'db_dir' => './storage/yb'])` or set `YAZA_MODE=full` + use `YazaPDO` & `YazaJwtAuth(..., alg: 'RS256')`. Configure `opcache.preload=bindings/php/yaza_core_preload.php` for PHP-FPM (`ffi.enable=preload`).
- **Node.js / Express (`bindings/node`)**: `const engine = createEngine({ mode: 'full', dbDir: './data' })` -> exposes `engine.pg` (`pg.Pool` `$1/$2`), `engine.sqlite` (`better-sqlite3`), and `middleware.jwtAuth({ alg: 'RS256', jwks })`.
- **Python / FastAPI (`bindings/python`)**: `eng = create_engine(mode='full', db_dir='./data')` -> `eng.db` implements PEP 249 DB-API 2.0 (`%s` & `?` placeholders), plus `YazaJwtAuthMiddleware(..., alg='RS256')`.
- **Go (`bindings/go`)**: `eng, _ := SetupEngine(EngineConfig{ Mode: ModeFull, DbDir: "./data" })` -> opens `database/sql` via `sql.Open("yazabase", ...)` and `HTTPMiddlewareJWTWithAlg("RS256", ...)`.
