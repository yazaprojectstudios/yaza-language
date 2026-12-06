# RFC 0013: Per-Endpoint QoS Profiles, 3-Level Bulkhead Isolation & Per-Request Arena Scoping

> **Status:** Implemented on branch `feat/high-traffic-core-architecture` (`v1.2.0`)  
> **Scope:** `runtime/`, `compiler/`, `std/config/api_config.yz`, `std/server.yz`, `templates/{minimal-api,web,api,microservice,fullstack}`, `tests/stdlib/qos_bulkhead_test.yz`  
> **Builds Upon:** [RFC 0012](0012-high-traffic-core-architecture.md)

---

## 1. Problem Statement & Design Goals

While RFC-0012 separated non-blocking network I/O reactors (`reactor_threads`) from compute/DB/SSR workers (`worker_threads`), all routes still shared a single global concurrency cap (`max_in_flight`), a single body limit (`max_request_body_bytes`), a single read deadline (`read_timeout_ms`), and a single worker `arena_scope` ceiling (`request_arena_ceiling`):

1. **Arena Memory Amplification Under Concurrency:** Giving every request a `64 MiB` ceiling to support multipart uploads causes `32 × 64 MiB = 2 GiB` worst-case concurrency footprint even when `process_arena_limit = 512 MiB` and 95% of traffic is JSON or `/healthz` probes.
2. **Global Body Limit Tradeoff:** Raising `max_request_body_bytes` to `16 MiB` for upload routes forced health checks and normal JSON endpoints to accept 16 MiB bodies unless rejected downstream.
3. **Head-of-Line Bulkhead Exhaustion:** Slow uploads or expensive report exports could consume all `max_in_flight` slots, causing `/healthz` probes and fast catalog reads to fail with `503`.

RFC-0013 introduces declarative, zero-allocation **Per-Endpoint QoS Profiles** and **3-Level Bulkhead Isolation** directly in `yaza.toml`, enforced pre-body in the C multi-reactor engine and materialized per-request in YAZA worker `arena_scope` blocks without outer-scope escapes.

---

## 2. Configuration Model (`yaza.toml`)

```toml
[api]
bind = "0.0.0.0:8080"
max_request_body_bytes = 65536
default_endpoint_profile = "standard"

[api.resources]
arena_mode = "adaptive"
process_arena_limit = "768MiB"          # Global-only
max_in_flight = 32                      # Global Tier-1 capacity
worker_threads = "auto"                 # Global-only
reactor_threads = "auto"                # Global-only
max_header_bytes = 16384                # Global-only
idle_timeout_ms = 30000                 # Global-only
max_keepalive_requests = 1000           # Global-only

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
max_in_flight = 6                       # Tier-2 shared pool cap
retry_after_sec = 2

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
max_in_flight = 3                       # Tier-3 sub-cap within heavy_upload pool
```

### Global-Only vs Per-Profile/Endpoint Rules (Fail-Closed in `std/config/api_config.yz`)
- **Rejected inside `[api.profiles.*]` and `[[api.endpoints]]`:** `bind`, `worker_threads`, `workers`, `reactor_threads`, `process_arena_limit`, `max_header_bytes`, `idle_timeout_ms`, `max_keepalive_requests`, `event_loop`, `io_vectorization`, `arena_mode`.
- **Invariants enforced:**
  - $0 \le \text{floor} \le \text{initial} \le \text{ceiling} \le \text{process\_arena\_limit}$
  - $1 \le \text{group.max\_in\_flight} \le \text{profile.max\_in\_flight} \le \text{global.max\_in\_flight}$
  - Duplicate `(method, path_pattern)` definitions are rejected.
  - Traversal/encoded slashes (`..`, `\`, `%2f`, mid-path `*`) are rejected.
  - `api_config_parse` computes `worst_case_arena_bytes` (respecting bounded profile pools + remaining uncapped slots) and reports a diagnostic warning (`worst_case_arena_warning`) whenever worst-case concurrent demand exceeds `process_arena_limit`.

---

## 3. Architecture & Runtime Enforcement

### 3.1 Pre-Body C Reactor Enforcement (`runtime/src/yaza_reactor_v1.inc`)
1. **Path Canonicalization (`yaza_reactor_canonicalize_target`):** Strips query string (`?`), rejects traversal/smuggling (`..`, `%2f`, `%5c`, `\`, NUL) with `400 Bad Request`, collapses duplicate `/`.
2. **Immutable Deterministic Route Lookup (`yaza_reactor_resolve_route_policy`):** Read-only lookup across `srv->routes[]` (frozen at `server_start`) with deterministic ranking:
   - Exact path + explicit method > Exact path + `*` > Longest prefix wildcard (`prefix*`/`prefix/*`) > `srv->default_profile_idx`.
3. **Early `413` Without Buffering Body:** Checked immediately upon `\r\n\r\n` header completion against `c->eff_max_body_bytes`, including rejecting `Transfer-Encoding: chunked` on `max_request_body_bytes = 0` routes (`/healthz`) before waiting for chunk payloads. Also tracks `srv->max_effective_body_bytes` so strict global defaults (`64 KiB`) do not accidentally cap `heavy_upload` routes (`16 MiB`).
4. **3-Level Atomic Bulkhead Admission (`yaza_reactor_enqueue_request`):**
   - Atomically verifies and increments all 3 levels under `req_mutex`: Global (`srv->in_flight`), Profile Pool (`prof->in_flight`), and Endpoint Group Sub-Cap (`grp->in_flight`).
   - Emits dynamic `Retry-After: <eff_retry_after_sec>` on `503 Service Unavailable`.
   - Decrements all 3 counters atomically on `yaza_reactor_v1_req_respond`, resets connection policy state on HTTP keep-alive rollover, and exports per-profile counters (`yaza_reactor_profile_in_flight`, `yaza_reactor_profile_rejected_total`) in `yaza_reactor_v1_server_metrics_prom`.

### 3.2 Worker Dynamic Arena Scoping (`std/server.yz` & Starter Templates)
In every template worker (`templates/{minimal-api,web,api,microservice,fullstack}/src/main.yz`), the worker retrieves scalar integers before opening the request arena scope:
```yaza
let eff_req_budget: Number = server_req_arena_budget(srv, req_id_num, request_budget)
let eff_render_budget: Number = server_req_render_budget(srv, req_id_num, render_budget)
arena_scope eff_req_budget:
    ...
    arena_scope eff_render_budget:
        let _wr = server_req_respond(req_id_num, wire, wants_close)
```
Because only scalar `Number` values cross into `arena_scope`, zero allocations escape into outer worker state and `O(1)` rewind reclaims all request/render buffers at scope exit.

### 3.3 `direct_per_core` Execution Mode & Blocking I/O Guardrails

By default, YAZA runs `event_loop = "async_edge_triggered"` (separated I/O reactor threads + worker pool) with `execution_mode = "worker_pool"` so blocking SQL queries, YazaBase `fsync` commits, outbound HTTP calls, and disk uploads cannot stall unrelated keep-alive sockets.

For sub-millisecond **non-blocking / in-memory** workloads (probes, JSON transforms, cached `StaticAssetCache` SSR), YAZA supports `direct_per_core`:
- **Per-Profile Declaration:** `[api.profiles.*]` accepts `execution_mode = "worker_pool"` (default when `event_loop = "async_edge_triggered"`) or `execution_mode = "direct_per_core"`.
- **Reactor Inline Execution Guardrail:** When `[api.resources].event_loop = "direct_per_core"` is active, each worker drives a dedicated reactor loop directly with zero lock/context-switch overhead and round-robin `accept_rr` connection balancing (`runtime/src/yaza_reactor_v1.inc`). Consequently, **handlers MUST be strictly non-blocking**: any blocking YazaBase `fsync`, heavy SQL query, slow disk read, or outbound HTTP call stalls all keep-alive sockets on that loop.
- **Fail-Closed Config Validation (`std/config/api_config.yz`):**
  1. `event_loop` only accepts `"async_edge_triggered"` or `"direct_per_core"`.
  2. When `event_loop = "direct_per_core"`, any `[api.profiles.*]` declaring `execution_mode = "worker_pool"` or any blocking external database configuration (`postgresql`, `mysql`, `mssql`, or `database.url != ""`) is rejected at config load.
  3. **Template Defaults:** `--fullstack`, `--microservice`, and `--api` keep safe `event_loop = "async_edge_triggered"`, while `--minimal-api` and `--web` (stateless/in-memory SSR defaults) enable `event_loop = "direct_per_core"`.

---

## 4. Starter Template Bounds

| Template | Default Event Loop | Default Endpoint Profile | Routed Profiles | Worst-Case Bound vs `512 MiB` Cap |
|---|---|---|---|---|
| `minimal-api` | `direct_per_core` | `standard` (`4 MiB`) | `probe` (`0B` body) | `128 MiB` (`PASS`, 0 warnings) |
| `web` | `direct_per_core` | `web_ssr` (`8 MiB`) | `probe`, `static_asset` (`2 MiB`) | `256 MiB` (`PASS`, 0 warnings) |
| `microservice` | `async_edge_triggered` | `standard` (`4 MiB`) | `probe`, `orders_write` (`16 MiB`, cap `16`) | `320 MiB` (`PASS`, 0 warnings) |
| `api` | `standard` (`4 MiB`) | `probe`, `heavy_upload` (`64 MiB`, cap `6`, group `4`) | `488 MiB` (`PASS`, 0 warnings) |
| `fullstack` | `standard` (`8 MiB`) | `probe`, `static_asset`, `heavy_upload` (`64 MiB`, cap `4`) | `480 MiB` (`PASS`, 0 warnings) |
