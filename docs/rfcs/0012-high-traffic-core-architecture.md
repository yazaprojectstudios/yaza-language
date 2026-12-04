# RFC 0012: High-Traffic Core HTTP Reactor, Bounded Arena Request Lifecycle, Distributed Middleware & Engine Hardening

> **Status:** Implemented on branch `feat/high-traffic-core-architecture` (`v1.2.0`)  
> **Scope:** `runtime/`, `compiler/`, `std/`, `yazabase/`, and all 5 server templates (`templates/{minimal-api,web,api,microservice,fullstack}`)

---

## 1. Audited Weaknesses Across Core Layers

Before this RFC, `yaza-language-public` contained five structural bottlenecks preventing high-concurrency marketplace, API, microservice, and fullstack MVC deployments from scaling reliably:

1. **Serialized Blocking HTTP Accept Loop (`accept_lock` + Hardcoded `8` Workers):**
   - Server templates (`minimal-api`, `web`, `api`, `microservice`) spawned a fixed `while wi < 8:` worker loop competing on a single `accept_lock` mutex around blocking `tcp_accept(listener, 1000)`.
   - Slow clients performing trickle uploads/downloads pinned worker threads inside synchronous I/O until `max_in_flight` saturated and returned `503`.
   - `yaza.toml` keys under `[api.resources]` (`worker_threads = "auto"`, `reactor_threads`, `event_loop`, `io_vectorization`, `read_timeout_ms`, `idle_timeout_ms`, `max_header_bytes`, `max_keepalive_requests`) and `[web]` (`public_dir`, `uploads_dir`, `session_cookie`, `session_ttl_seconds`) were either missing from `std/config/api_config.yz` or only partially honored.
   - Furthermore, `reactor_threads = "auto"` in `yaza.toml` failed parsing in `std/config/api_config.yz` while `worker_threads = "auto"` succeeded.

2. **Monolithic Single-Request Arena Retention & Compiler Borrow Checker Interaction:**
   - Unbounded loops in spawned worker tasks risked retaining per-request HTTP parse/render allocations if not wrapped in bounded `arena_scope` blocks.
   - Simultaneously, YAZA's static ownership & arena escape checker (`compiler/core_yir.yz`) forbids assigning inner-`arena_scope` references (`HttpRequest`, `WebRequest`, `Bytes`) into outer-scope variables. Templates needed an explicit per-request `request_arena_ceiling` scope enclosing an inner `render_budget` scope that executes `server_req_respond` directly in-scope so `0` references escape and `O(1)` rewind reclaims serialization buffers immediately.

3. **Missing Native Distributed Middleware & Stubbed Components in `std/`:**
   - `std/pg/pool.yz` referenced unimplemented `pg_pool_*_native` symbols instead of a working bounded TCP connection pool; `std/pg/transport.yz` used O(N²) `bytes_concat` accumulation and issued redundant `SELECT 1` probes.
   - `std/web/static.yz` lacked nested safe relative-path traversal (`O_DIRECTORY | O_NOFOLLOW` chained `vfs_root_open`) and `.svg` safe attachment handling.
   - `std/web/csrf.yz` lacked anonymous pre-login CSRF helpers; `std/web/view.yz` lacked chunked escaping for large HTML payloads.
   - `templates/microservice/src/domain/event.yz` stubbed event dispatch (`return true`) instead of persisting transactional outbox rows and relaying via signed HTTP.
   - `templates/api/src/repositories/ProductRepository.yz` and `ProductController.yz` used fragile lock-directory creation (`directory_remove` didn't exist) and mapped multiple domain errors onto coarse status codes.
   - `templates/fullstack/src/middleware/web_security.yz` hardcoded cookie name/TTL and did not enforce `X-CSRF-Token` verification on cookie-authenticated JSON API mutations (`POST /api/v1/tasks`, `POST /api/v1/media`).

4. **YazaBase Engine & PG Wire Hardening Gaps:**
   - Superseded WAL segments accumulated past checkpoints without truncation/reclamation (`yazabase/wal_v1.yz`, `yazabase/server_v1.yz`).
   - `/api/v1/tables/*` lacked strict identifier (`[A-Za-z_][A-Za-z0-9_]*`) and integer ID validation, and `POST /api/v1/sql` lacked bound `"params"` JSON parsing (`yazabase/api_v1.yz`). Moreover, recoverable SQL errors closed VFS session handles prematurely when routed via `yaza_db_session_execute_v1` instead of `yaza_db_session_execute_with_state_v1` (`yazabase/session_v1.yz`, `compiler/yazabase_cli.yz` REPL).
   - CDC HTTP handlers needed strict `consumer_id` validation (`[A-Za-z0-9._-]`), JSON escaping on cursor persistence, and numeric query validation (`yazabase/pitr_cdc_v1.yz`).
   - PG wire needed O(N) `bytes_join` row encoding, bounded prepared statement (`256`) and portal (`256`) tables, `DELETE`/`UPDATE` parameter type inference, auto-`ROLLBACK` on disconnect, and periodic checkpointing (`yazabase/pg_wire_v1.yz`).

5. **Architecture Layer Policy Consistency:**
   - Explicit `[architecture]` allow rules were missing across starter `yaza.toml` configs so `./build/yaza-llvm arch check` could uniformly validate hexagonal (`domain -> {}`), layered API, and MVC layer boundaries.

---

## 2. Target Long-Term Architecture Implemented

### 2.1 Multi-Reactor HTTP/1.1 C Runtime (`runtime/`)
- **Non-blocking edge/level I/O reactor (`runtime/src/yaza_reactor_v1.inc`):** `kqueue` (macOS/BSD) and `epoll` (Linux) per-reactor event loops with `SO_REUSEPORT` multi-acceptor distribution (no global `accept_lock` contention).
- **Split I/O vs Compute Isolation:** Reactor threads absorb slow TLS/TCP header reads, `max_request_body_bytes` enforcement (`413 Payload Too Large`), `max_header_bytes` enforcement, read/idle timeouts, and keep-alive connection state (`max_keepalive_requests`) before handing complete framed requests into a bounded admission queue (`max_in_flight`, rejecting overflow cleanly with `503 Service Unavailable`).
- **Native Telemetry:** Exposes Prometheus counters & reactor health via `yaza_reactor_rejected_total{code="503"}`, `{code="413"}`, etc. (`rt_http_server_metrics_prometheus`).

### 2.2 Stdlib Server Abstraction, Config Contract & Distributed Primitives (`std/`)
- **`std/server.yz` (`HttpServerHandle`):**
  - `server_start_from_config(cfg)` applies `cfg.bind_host`, `cfg.bind_port`, `cfg.max_request_body_bytes`, `cfg.resources.reactor_threads`, `worker_threads`, `max_in_flight`, `read_timeout_ms`, `idle_timeout_ms`, `max_header_bytes`, `max_keepalive_requests`, and computes clamped `server_parse_arena_budget` and `server_render_arena_budget`.
  - Exposes `server_next_request`, `server_req_raw`, `server_req_peer_ip`, `server_req_respond`, `server_metrics_prometheus`, and `server_stop`.
- **`std/config/api_config.yz` (Schema v2):**
  - Full parsing and validation for `[service]` / `[api]` (`bind`, `max_request_body_bytes`, `default_response_format`, `allowed_response_formats`), `[web]` (`public_dir`, `uploads_dir`, `session_cookie`, `session_ttl_seconds`), `[database]` (`kind`, `path`, `url`, `pool_size`, `username`), and `[api.resources]` (`profile`, `arena_mode`, `process_arena_limit`, `request_arena_*`, `max_in_flight`, `max_query_work_units`, `worker_threads = "auto"` or N, `reactor_threads = "auto"` or `1..16`, `event_loop`, `io_vectorization`, timeouts).
  - Supports runtime env overrides (`YAZA_WORKER_THREADS`, `YAZA_REACTOR_THREADS`, `YAZA_PUBLIC_DIR`, `YAZA_UPLOADS_DIR`, `YAZA_SESSION_COOKIE`, `YAZA_SESSION_TTL_SECONDS`) and accepts `"auto"` in both TOML and env vars.
- **Distributed Middleware Modules:**
  - [`std/storage/s3.yz`](../../std/storage/s3.yz): AWS Signature V4 (`HMAC-SHA256`) presigned URL generation (`s3_presign_url`) and HTTP object operations (`s3_put_object`, `s3_get_object`, `s3_delete_object`) via `std/http_client` (`http_client_request_ex`).
  - [`std/redis/client.yz`](../../std/redis/client.yz): Bounded Mutex-synchronized RESP connection pool (`redis_pool_create`, `redis_get`, `redis_set`, `redis_set_ex`, `redis_set_nx_ex`, `redis_incr_by`, `redis_expire`, `redis_eval_sha`).
  - [`std/outbox.yz`](../../std/outbox.yz): Transactional Outbox SQL helpers (`outbox_ensure_schema_sql`, `outbox_insert_sql`, `outbox_poll_due_sql`, `outbox_mark_published_sql`, `outbox_mark_failed_sql` with exponential backoff) and HMAC-signed webhook delivery (`outbox_deliver_http`).
  - [`std/pg/pool.yz`](../../std/pg/pool.yz) & [`std/pg/transport.yz`](../../std/pg/transport.yz): Pure-YAZA bounded PostgreSQL connection pool (`PgPool`) and `List[Bytes]` + `bytes_join` framing without redundant `SELECT 1` round-trips.
  - Security, static caching & observability hardening: [`std/web/static.yz`](../../std/web/static.yz) (chained `O_DIRECTORY|O_NOFOLLOW` traversal, `.svg` attachment, and bounded `StaticAssetCache` via `static_cache_load_default` / `static_cache_serve` up to `512 KiB`/file & `16 MiB` total with `YAZA_STATIC_CACHE=0` / `YAZA_ENV=development` disk fallback), [`std/web/csrf.yz`](../../std/web/csrf.yz) (`csrf_issue_anon_token`, `csrf_verify_anon_token`), [`std/web/view.yz`](../../std/web/view.yz) (16 KiB UTF-8-safe chunked escaping), [`std/telemetry.yz`](../../std/telemetry.yz) (`ExtendedLatencyHistogram`).

### 2.3 YazaBase Engine & CLI Hardening (`yazabase/`, `compiler/yazabase_cli.yz`)
- **WAL Segment Pruning (`yaza_db_wal_prune_before_checkpoint_v1`):** Truncates superseded WAL segments strictly prior to both `checkpoint_lsn / 67108864` and `wal.segment_index` while preserving the contiguous `0..N-1` segment-index invariant, wired automatically into `yaza_db_server_maybe_checkpoint_v1` and buffer pool page invalidation (`yaza_db_buffer_pool_invalidate_pages_v1`).
- **SQL Injection & Parameter Binding (`yazabase/api_v1.yz`):** `yaza_api_valid_sql_ident` and integer checks guard `/api/v1/tables/*`; `yaza_api_parse_json_params` binds parameterized `BIGINT`/`DOUBLE`/`TEXT`/`BOOLEAN`/`NULL` values for `POST /api/v1/sql`; `yaza_api_execute_sql_with_params` uses `yaza_db_session_execute_with_state_v1` so recoverable errors keep session handles alive cleanly; HTTP server uses multi-reactor `yaza_api_serve_loop_config_session`.
- **CDC & PG Wire Hardening (`yazabase/pitr_cdc_v1.yz`, `yazabase/pg_wire_v1.yz`):** Strict `yaza_db_cdc_valid_consumer_id_v1` validation, safe JSON escaping, `256`-entry prepared statement/portal caps, `bytes_join` row encoding, disconnect auto-`ROLLBACK`, and periodic checkpointing.

### 2.4 All 5 Core Server Templates Unified (`templates/`)
Every starter template (`templates/minimal-api`, `templates/web`, `templates/api`, `templates/microservice`, `templates/fullstack`) now uses:
- `server_start_from_config(cfg)` with `cfg.resources.reactor_threads` + `cfg.resources.worker_threads` (no hardcoded `8`, no `accept_lock`).
- Nested per-request `arena_scope request_budget:` (`cfg.resources.request_arena_ceiling`) + `arena_scope render_budget:` (`server_render_arena_budget(cfg)`) with zero outer heap escapes.
- Enforced `[architecture]` dependency boundaries verified by `./build/yaza-llvm arch check`.
- Template-specific hardening:
  - `templates/microservice`: Durable `orders` + `outbox_events` persistence (`ports/repository.yz`, `adapters/outbox_publisher.yz`) returning `"outbox_status":"queued"` with pure domain entities (`domain/event.yz`).
  - `templates/api`: Cross-process safe `root_open` + `lock_exclusive` sequence allocation (`ProductRepository.yz`), accurate HTTP error status codes (`ProductController.yz`), and `Dockerfile`.
  - `templates/fullstack`: Active `[web]` configuration wiring (`YAZA_SESSION_COOKIE`, `YAZA_SESSION_TTL_SECONDS`, `cfg.web.public_dir`), mandatory `web_api_verify_mutation_csrf` on cookie-authenticated API mutations (`task_controller.yz`, `media_controller.yz`), and `view_escape(err_msg)` on HTML error pages.

---

## 3. Configuration Reference (`yaza.toml`)

```toml
[api]
bind = "127.0.0.1:8080"
max_request_body_bytes = 16777216
default_response_format = "json"
allowed_response_formats = ["json", "yaza", "ybif"]

[web]
public_dir = "./public"
uploads_dir = "./uploads"
session_cookie = "yaza_session"
session_ttl_seconds = 3600

[api.resources]
profile = "balanced"               # balanced | throughput | low_memory
arena_mode = "adaptive"            # adaptive | fixed
process_arena_limit = "512MiB"
request_arena_floor = "256KiB"
request_arena_initial = "1MiB"
request_arena_ceiling = "64MiB"
max_in_flight = 32
worker_threads = "auto"            # "auto" or integer 1..max_in_flight
reactor_threads = "auto"           # "auto" or integer 1..16
event_loop = "async_edge_triggered"
io_vectorization = true
read_timeout_ms = 15000
idle_timeout_ms = 30000
max_header_bytes = 16384
max_keepalive_requests = 1000
```

---

## 4. Verification Matrix

- **C Reactor Sanitizer Suites:** `runtime/tests/reactor_v1.c` (ASan+UBSan and TSan).
- **Stdlib & Web Validation:** `./tests/stdlib/high_traffic_std_test.yz`, `./scripts/validate-std-web.sh` (debug, `-O2`, ASan+UBSan), `telemetry-histogram-smoke`, `api-config-profile-smoke`, `stdlib_audit_smoke`.
- **YazaBase Engine & Hardening:** `./scripts/validate-yazabase-api-v1.sh`, `./scripts/validate-yazabase-phase-b.sh`, `./scripts/validate-yazabase-phase-c.sh`, `./scripts/validate-yazabase-tier2-pitr-cdc.sh`, `./tests/yazabase/hardening_smoke.yz`, plus `./build/yazabase-cli` REPL resilience smoke.
- **Compiler Architecture & Config CLI:** `./build/yaza-llvm config` on all templates (including `reactor_threads = "auto"` and `worker_threads = "auto"`), positive & negative `./build/yaza-llvm arch check`.
- **All 5 Templates End-to-End:** `yaza new` scaffold + native build + `YAZA_SELF_TEST=1` + live HTTP endpoint, `413`/auth/CSRF/outbox/ETag verification, and `SIGTERM` graceful exit (`minimal-api`, `web`, `api`, `microservice`, `fullstack`).
