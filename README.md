# YAZA

[![License](https://img.shields.io/badge/License-Apache%202.0-blue.svg)](LICENSE)
[![Release](https://img.shields.io/badge/Release-v1.3.2-green.svg)](https://github.com/yazaprojectstudios/yaza-language/releases)
[![Build Matrix](https://img.shields.io/badge/Platforms-macOS%20%7C%20Linux%20%7C%20Windows%20%7C%20Android%20%26%20iOS%20ARM64-blue.svg)](https://github.com/yazaprojectstudios/yaza-language/actions)
[![Zero-GC](https://img.shields.io/badge/Memory-Zero--GC%20%28Scoped%20Arenas%29-mint.svg)](#memory-model-arena_scope)
[![Benchmarks](https://img.shields.io/badge/Loopback%20API-121%2C960%20req%2Fs%20%7C%20700%20%C2%B5s%20p99-yellowgreen.svg)](#benchmarks)
[![YazaBase](https://img.shields.io/badge/YazaBase%201.3.2-5.06%20%C2%B5s%20PK%20%7C%20SCRAM--SHA--256-teal.svg)](#database-support--binary-format-ybif)

**YAZA** is an **all-in-one self-hosted systems programming language** designed to build your entire stack in one native language: high-concurrency cloud backends, single-binary fullstack web applications, native mobile core engines, statistical/data-science pipelines, and ACID SQL databases. It compiles directly to native machine code via **LLVM** (`-O2`), eliminates garbage collection pauses using deterministic **Scoped Arenas (`arena_scope`)**, and ships with **YazaBase 1.3.2** (a built-in ACID Clustered B+Tree SQL engine — embedded & clustered HA/PostgreSQL-compatible with persistent `session` co-process pooling, RFC 5802 `SCRAM-SHA-256`, AES-256 Page Encryption, Vector Search/HNSW, FTS BM25, PITR/CDC, FNV-1a Sharding, Migrations & JSONB `YJB1`), the **YBIF** binary interchange format, AppSec standard-library protections, and the **Mobile Native Engine (RFC 0010)** for Android and iOS.

---

## Key Features & Four Core Technology Pillars (`v1.3.2`)

### v1.3.2 Persistent YazaBase Session Pool, AppSec Hardening & YazaBase Server Controls
- **Persistent YazaBase Session Pool, Ring Cache & Scoped Read (`runtime/src/yaza_yb_session_v1.inc`, `std/db/yazabase.yz`, `templates/fullstack/`):** Replaced per-request `yazabase` CLI spawning with an 8-slot thread-safe persistent `yazabase session` pipe pool, a 16-slot HMAC/SHA-256 credential verification ring cache, zero-growth `arena_scope` SQL read reuse, and a shared startup connection in `yaza new --fullstack`, lifting `--fullstack` `GET /` (SSR + live SQL) from `160` to **`25,494–26,672 req/s`** and cutting total RSS by **5–7×**.
- **Public-Production AppSec Suite (`std/` + C transport):** Added `CURLOPT_OPENSOCKETFUNCTION` SSRF protection blocking loopback, RFC 1918, cloud metadata (`169.254.169.254`), and IPv6-mapped addresses (`std/http_client.yz`), right-to-left CIDR `trusted_proxies` real client IP resolution (`std/net.yz`, `std/server.yz`, `yaza.toml`), 64-shard mutex-protected LRU Token Bucket rate limiter (`std/rate_limit.yz`, `std/middleware.yz`), safe CORS policy builder rejecting wildcard + credentials (`std/web/cors.yz`), explicit JWT algorithm pinning (`jwt_verify_with_alg`), timestamped `"v1:"` HMAC webhook replay guard (`std/security/webhook.yz`), Argon2id password helpers (`std/crypto/password.yz`), and strict security headers / upload sniffing / open-redirect guards (`std/security/headers.yz`).
- **YazaBase 1.3.2 Fail-Closed Server & SCRAM-SHA-256 Auth:** PostgreSQL wire server (`yazabase/pg_wire_v1.yz`) now enforces RFC 5802 `SCRAM-SHA-256` challenge-response authentication (`16.0 (YazaBase 1.3.2)`), HTTP/SQL/config/metrics endpoints verify explicit `role == "admin"` claims, and non-loopback network binds fail closed unless strong credentials/secrets are supplied.
- **Multi-Reactor Runtime (`RFC-0012`) & Per-Endpoint QoS Bulkheads (`RFC-0013`):** Non-blocking `kqueue`/`epoll` + `SO_REUSEPORT` reactor threads, `StaticAssetCache`, declarative `[api.profiles.*]`, `[api.routes]`, and `[[api.endpoints]]` with pre-body `413`/`503 + Retry-After` and per-request `arena_scope` budgets. See [CHANGELOG.md](CHANGELOG.md), [RFC 0012](docs/rfcs/0012-high-traffic-core-architecture.md), and [RFC 0013](docs/rfcs/0013-per-endpoint-qos-bulkheads.md).

1. **Mobile Native Engine (RFC 0010 — Android & iOS ARM64):**
   - **LLVM AOT ARM64 Native Core Engine** (zero JIT, zero Garbage Collector) structured with modular MVI/Outbox `src/` modules (`state/`, `actions/`, `domain/`, `effects/`), `"YBIF"` binary state snapshots, task arenas, and embedded `YazaBase` (`--export-request` via `std/db/yazabase_mobile_kv`), connected to `"Welcome to YAZA Mobile"` 100% native Dumb UI (**Kotlin** on Android, **Swift / SwiftUI** on iOS) through the versioned **Thin C ABI Bridge** (`runtime/mobile/include/yaza_mobile_v1.h`, featuring `YAZA_MOBILE_EVENT_V1_ACTION = 4`, `512 KiB` max input payload, explicit buffer ownership, monotonic refcounted handle registry, `0` memory leaks).
   - **CLI Tooling:** `yaza new --mobile <name>`, `yaza init --mobile [dir]`, `yaza mobile doctor`, and `yaza mobile run --target android|ios` produce `v1.1.0` ARM64 artifacts: `android-arm64/libyaza_mobile.so` (`217,264 B`), `ios-arm64/libyaza_mobile.a` (`293,344 B`), and `ios-simulator-arm64/libyaza_mobile.a` (`289,240 B`).
   - **Measured `v1.3.1` C ABI Bridge Performance (`2026-12-05`):** `0.125 µs` (`create+destroy`, `2.27M ops/s`), `0.250 µs` (`1 B dispatch`, `4.00M ops/s`), `0.709 µs` (`1 KiB snapshot`, `1.34M ops/s`), `14.917 µs` (`32 KiB snapshot`, `64.5K ops/s`) at `2.188 MiB RSS`.
2. **Multi-Reactor HTTP Runtime, Per-Endpoint QoS Bulkheads, Arena-SSR MVC & Distributed Middleware (`std/server`, `std/web/*`, RFC-0012 & RFC-0013):**
   - **Multi-Reactor `kqueue`/`epoll` + `SO_REUSEPORT` (`runtime/src/yaza_reactor_v1.inc` & `std/server.yz`):** Non-blocking reactor pool (`reactor_threads = "auto"`) absorbs slow TCP reads, keep-alive reuse, pre-body canonicalized routing (`yaza_reactor_canonicalize_target`), per-endpoint body/timeout enforcement (`431`/`413`), and 3-level atomic bulkhead overload shedding (`Global`, `[api.profiles.*]` shared pool, `[[api.endpoints]]` sub-cap -> `503 + Retry-After`) independently from `worker_threads` (`"auto"` or explicit).
   - **Per-Endpoint Dynamic `arena_scope` & Static Cache:** Workers query per-request `server_req_arena_budget` and `server_req_render_budget` (zero escape across loops), backed by immutable startup `StaticAssetCache` in `std/web/static.yz`, partial DOM updates (`X-Yaza-Fragment` + `yaza-live.js`), HTML5 `view` syntax, `std/storage/s3.yz` (AWS SigV4 presigned + CRUD), `std/redis/client.yz` (pooled RESP), `std/outbox.yz` (Transactional Outbox + HMAC webhook relay with SSRF policy), pooled PostgreSQL (`std/pg/pool.yz`), HTTP 206 media streaming, and `yaza arch check`.
   - **6 Production CLI Project Templates:** `--minimal-api`, `--api`, `--web`, `--mvc` (alias `--fullstack`), `--microservice`, and `--mobile`.
   - **Measured `v1.3.1` Web, Starter Template & SSR Throughput (`2026-12-05`, `-O2`):** **`65,784 req/s`** (`c=8`) / **`82,364 req/s`** (`c=32`) `yaza new --web` SSR HTML & **`63,290–86,243 req/s`** `StaticAssetCache` CSS (`200`/`304`, `9.09 MB` RSS), **`87,330 req/s`** `yaza new --minimal-api` (`7.50 MB` RSS), **`25,494–26,672 req/s`** `yaza new --fullstack` SSR + live YazaBase SQL (`28.69 MB` RSS / `40.38 MB` w/ DB), **`40,677 req/s`** Full SSR HTML, **`68,651 req/s`** Hypermedia Fragment, **`76,336 req/s`** JSON API & **`80,783 req/s`** 304 ETag at **`6.84 MB RSS`** (`297.8 KB` binary).
3. **Security-by-Construction (Default in Runtime & Standard Library):**
   - Verified under `ASan+UBSan`, `TSan` (200k concurrent scopes across 8 workers, `0` data races), macOS `leaks --atExit` (`0 leaks`), AppSec E2E test suite (`security_appsec_v131_test.yz`), and hostile TCP soak:
   - SSRF-safe HTTP transport (`allow_private_network = false` default checked at socket connect), CIDR `trusted_proxies`, 64-shard LRU token bucket rate limiting, safe CORS policy builder, explicit `jwt_verify_with_alg`, timestamped HMAC webhook replay protection, and Argon2id password verification (`std/crypto/password.yz`).
   - Auto HTML/attribute escaping (`std/web/view.yz`, blocking `svg`/`math`, `srcdoc`, `javascript:`/`data:`, and `on*` event attributes) + `yaza audit --security`.
   - Strict `\r\n` HTTP parser against request smuggling & keep-alive desync, capability-rooted VFS (`O_NOFOLLOW` anti-symlink/path traversal), image upload magic-byte & SVG polyglot guards, and volatile memory zeroization.
4. **YazaBase 1.3.1 (Tier 1/2/3 Embedded + Clustered HA SQL Engine) & Binary Format YBIF:**
   - **Tier 1 / Tier 2 / Tier 3 Engine:** Built-in 16 KiB Clustered B+Tree engine with ARIES WAL CRC32C recovery, **CLOCK LRU Buffer Pool** (`page_read = 0`), **64-Entry Prepared Plan Cache**, **Group Commit** (`100 tx -> 1 fsync`), explicit multi-statement MVCC (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), **Transparent Page Encryption (`YDE1`, AES-256-CTR + HMAC)**, **Concurrent Actor Engine**, **Vector Search (Flat + HNSW)**, **Full-Text Search BM25**, **PITR & CDC Stream**, **Horizontal FNV-1a Sharding (`66.2 ns/route`)**, **Online Schema Migrations**, **Binary JSONB (`YJB1`) + GIN-style Index**, **WAL Streaming Replication**, **Raft-Lite HA**, and fail-closed **`pgwire v3`** (`16.0 (YazaBase 1.3.1)` with RFC 5802 `SCRAM-SHA-256`).
   - **Measured `v1.3.1` YazaBase Speed (`2026-12-05`, `-O2`):** Warm Point `SELECT` **`5.060 µs`** median (`4.660 µs` min, `page_read = 0`), Filtered Range **`120.5 µs`**, 10k-row Full `SUM` **`190.8 µs`**, `22.41 MiB` embedded RSS; beats PostgreSQL `18.6` on all **7 / 7** warm paired queries (**`0.018 ms`** PK vs `0.026 ms`, **`0.173 ms`** Full Scan vs `0.251 ms`, **`0.089–0.093 ms`** Filtered `COUNT` vs `0.273–0.276 ms`).
   - **YAZA Binary Interchange Format (`YBIF`):** Direct C encoder runs **`2.35×` faster** & **`24.6%` smaller** than JSON across `20,000` × 16-row batches (`10.820 ms`, `896 B` vs `25.414 ms`, `1,188 B`); scalar `std/ybif` runs **`2.74×` faster** & **`31.9%` smaller** (`7.932 ms`, `49 B` vs `21.726 ms`, `72 B`).
   - **Pluggable External Database Adapters & JDBC 4.2:** Native wire-protocol clients for **PostgreSQL**, **MySQL**, **MSSQL**, **Redis/MongoDB**, plus the separately versioned **YazaBase JDBC Driver (`yazabase-jdbc-1.1.1.jar`)**.
   - **Zero-GC Statistical, DataFrame & Visualization Suite (`std/data/*`):** Welford 1M **`13.95 ms`** (**24.4×** Python `340.62 ms`), OLS 1M **`9.46 ms`** (**17.2×** `162.99 ms`), DataFrame 5K ETL **`4.21 ms`** (`18.23 MiB` RSS vs Python `31.92 MB`), **86/86 SciPy golden PASS** (`max_rel_err = 2.10e-15`), 18 zero-JS SVG chart types, and 6 terminal CLI charts.

---

## Installation

### One-Line Installers

#### macOS & Linux
```sh
curl -fsSL https://yazastudios.id/install.sh | sh
```

#### Windows (PowerShell)
```powershell
irm https://yazastudios.id/install.ps1 | iex
```

### Manual Release Archives
Pre-built archives for the released targets are available on the [Releases](https://github.com/yazaprojectstudios/yaza-language/releases/tag/v1.3.1) page and [yazastudios.id/docs/install](https://yazastudios.id/docs/install/):
- `yaza-1.3.1-darwin-arm64.tar.gz` & `yaza-1.3.1-macos-arm64.pkg` (Apple Silicon)
- `yaza-1.3.1-darwin-x64.tar.gz` (macOS Intel)
- `yaza-1.3.1-linux-x64.tar.gz` (Linux x86-64)
- `yaza-1.3.1-linux-arm64.tar.gz` (Linux ARM64)
- `yaza-1.3.1-windows-x64.zip` (Windows x64 cross-build)
- `yazabase-1.3.1-*.tar.gz` / `.zip` (Standalone YazaBase)
- `yaza-language-support-1.3.1.vsix` (VS Code Extension)

The Mobile Native Engine libraries are available from its separately versioned SDK package; the JDBC driver is currently `yazabase-jdbc-1.1.1.jar`.

Extract the archive and add its `bin/` directory to your system `PATH`.
Compiling `.yz` programs on Linux needs Clang and the libcurl development
package (`libcurl4-openssl-dev` on Ubuntu/Debian). The one-line installer
downloads binaries and does not install system development packages.

### Build from Source
The repository includes compressed LLVM bootstrap files for immediate compilation:

```sh
# Ubuntu / Debian dependencies
sudo apt-get install clang xz-utils libargon2-dev libcurl4-openssl-dev

# macOS Homebrew dependencies
brew install argon2 xz

# Compile native toolchain
./scripts/build-host.sh
export PATH="$PWD/build:$PATH"
yaza --version
```

---

## Quick Start

### 1. Hello World
Create `hello.yz`:
```yaza
start:
    say "Hello, world!"
```

Run immediately:
```sh
yaza run hello.yz
```

Compile an optimized standalone binary:
```sh
yaza build --release hello.yz -o hello
./hello
```

---

## Project Starters & CLI Tooling

YAZA provides production-ready project generators that scaffold clean architectures with full test coverage, Dockerfiles, and API specifications.

### Fullstack MVC Monolith Starter (`--mvc` / `--fullstack`)
Generates a single-binary **Arena-SSR MVC** monolith (RFC 0009) combining frontend and backend in one YAZA project: **native `view` template syntax** (zero `list_push` boilerplate, auto-escaped `{{ expr }}` and trusted `{! raw !}` composition), **YAZA UI v1.0** landing page (`GET /`) + workspace dashboard (`/dashboard`), live **Hypermedia Fragments** (`X-Yaza-Fragment`), embedded YazaBase ACID SQL CRUD, Argon2id login with signed `HttpOnly` session cookies, constant-time CSRF protection, strict Web CSP (`style-src 'self'; script-src 'self'`), and JSON API parity (`/api/v1/tasks`):

```yaza
use "std/web/view"

view render_card(title: Text, count: Number, body_html: Text):
    <section class="yz-card">
      <h2>{{ title }}</h2>
      if count > 0:
          <span class="yz-badge">{{ number_text(count) }} items</span>
      {! body_html !}
    </section>
```

```sh
yaza new --mvc my_app
cd my_app

# Provision separate database service and web-admin credentials
mkdir -p data
yaza db set-user ./data db_service 'DatabaseServicePass_2026'
export YAZABASE_USER=db_service
export YAZABASE_PASSWORD='DatabaseServicePass_2026'
export YAZA_AUTH_SECRET="$(yaza secret token)"
yaza build --release src/admin_setup.yz -o admin-setup
YAZA_WEB_ADMIN_USER=admin YAZA_WEB_ADMIN_PASSWORD='DifferentWebPassword_2026' ./admin-setup

# Enforce MVC layer boundaries, security CSP/XSS rules, and build
yaza arch check
yaza audit --security
yaza check
yaza build --release src/main.yz -o my_app
YAZA_SELF_TEST=1 ./my_app

# Start live Fullstack MVC server on http://127.0.0.1:8080
./my_app
```

The MVC template also includes a certificate-verified HTTPS client,
Google/Brevo or local-relay SMTP, a YazaBase-backed mail outbox and general
background-job worker,
versioned migrations, latency metrics, login throttling, and single-admin
password reset/email verification. Configure `YAZA_MAIL_PROVIDER` and related
secrets as described in the generated project's `README.md`. Run the worker
and migrations as separate build targets; see that README for their commands
and the at-least-once delivery caveat. Direct outbound TLS currently needs
libcurl on macOS/Linux; Windows reports that transport unavailable.

For a lightweight SSR web site without a database layer, use `yaza new --web my_site`.

### REST API Starter (`--api`)
Generates a layered architecture with Multi-Reactor `std/server.yz` (`reactor_threads = "auto"`, `worker_threads = "auto"`), route controllers, YazaBase SQL CRUD (`root_open`/`lock_exclusive` ID sequencing), JWT/RBAC middleware, and bounded `request_budget` + `render_budget` arenas:

```sh
yaza new --api store_api
cd store_api

# Provision local YazaBase credentials
mkdir -p data
yaza db set-user ./data admin 'AdminPass_2026_Secure'
export YAZABASE_USER=admin
export YAZABASE_PASSWORD='AdminPass_2026_Secure'

# Verify layer boundaries, types & run built-in self-test
yaza arch check
yaza check
yaza build --release src/main.yz -o store_api
YAZA_SELF_TEST=1 ./store_api

# Start live HTTP server on http://127.0.0.1:8080
yaza run

# During development, rebuild and restart when .yz or yaza.toml changes
yaza run --watch
```

### Cloud-Native Microservice Starter (`--microservice`)
Scaffolds a Hexagonal (Ports & Adapters) architecture enforced by `yaza arch check`, Multi-Reactor `std/server.yz`, durable Transactional Outbox (`outbox_events` + `std/outbox.yz` HMAC webhook relay), Kubernetes `/healthz`, `/readyz`, and Prometheus `/metrics` probes:

```sh
yaza new --microservice order_service
cd order_service

mkdir -p data
yaza db set-user ./data admin 'AdminPass_2026_Secure'
export YAZABASE_USER=admin
export YAZABASE_PASSWORD='AdminPass_2026_Secure'

yaza check
yaza run
```

### Native Mobile Starter (`--mobile` · RFC 0010)
Generates (with `yaza new --mobile` or `yaza init --mobile`) a pure native Android (Kotlin + JNI) and iOS (Swift / SwiftUI) **Dumb UI** shell connected to a modular **MVI / Outbox LLVM AOT ARM64 YAZA Core Engine** (`src/state/`, `src/actions/`, `src/domain/`, `src/effects/` + `std/ybif` binary snapshots & `std/db/yazabase_mobile_kv` persistence) through the versioned C ABI (`yaza_mobile_v1.h`):

```sh
yaza new --mobile my_mobile_app     # or: mkdir existing && yaza init --mobile existing
cd my_mobile_app
yaza mobile doctor
yaza mobile run android             # auto-detects/boots AVD, builds debug, & live hot-swaps
yaza mobile run ios                 # auto-detects/boots Simulator, builds debug, & live hot-swaps
yaza mobile run --target android --once
yaza mobile build --target android-arm64 --debug    # emits libyaza_mobile.so + libyaza_mobile_hotswap.so
yaza mobile build --target android-arm64 --release  # production -O2 static/shared build (no hot-swap)
```

`yaza mobile run [android|ios]` (also `--target android|ios` and aliases `android-emulator` / `ios-simulator`) defaults to **debug mode** (`YAZA_MOBILE_BUILD_MODE=debug`, `-O0`) with **Debug Dynamic Core Hot-Swap (`dlopen`)**: edits inside `src/**/*.yz` or `yaza.toml` recompile the core and swap `yaza_mobile_v1_*` pointers in-process without closing or restarting the app (`⚡ <file> changed -> hot-swapped in ...ms, no restart`), while native UI edits under `mobile/android/**` or `mobile/ios/**` trigger a full rebuild and relaunch (`Ctrl+C` stops cleanly, `--once` disables watching). Verified with `0 leaks / 0 bytes` under `ASan+UBSan`, `TSan`, and `leaks --atExit`.

### Minimal API & SSR Web Starters (`--minimal-api` & `--web`)
For zero-boilerplate JSON microservices or lightweight SSR sites without an embedded SQL layer:
```sh
yaza new --minimal-api fast_service
yaza new --web content_site
```

### Specification Generators
Export interactive OpenAPI 3.1 Swagger and Postman collections directly from declared route contracts:
```sh
yaza generate --swagger -o openapi.json
yaza generate --postman -o postman.json
```

---

## Memory Model: `arena_scope`

YAZA avoids stop-the-world Garbage Collection pauses by scoping memory lifecycles to bounded regions:

```yaza
# Bounded 1 MiB arena per incoming connection
arena_scope 1048576:
    let req = http_parse_request(raw)
    let res = dispatch_http_request(req)
    tcp_write(client_fd, res, 5000)
# Scope exit: Entire slab memory rewinds in a single pointer reset
```

- **Allocation Cost:** $O(1)$ pointer increment along a contiguous cache-aligned buffer.
- **Reclaim Cost:** Instantaneous pointer reset back to the base offset; zero individual heap frees.
- **Cross-Thread Safety:** Scopes are assigned unique worker owner tokens (`scope_owner_v1`), preventing cross-task mutation or stale pointer retention.

---

## Hardware-Aware Resource & Web Configuration (`yaza.toml`)

All 5 server templates (`minimal-api`, `web`, `api`, `microservice`, `fullstack`) parse and actively wire `yaza.toml` via `std/config/api_config.yz` (schema v2) and `std/server.yz` (`server_start_from_config`). `yaza config` displays all resolved settings and their sources (`explicit`, `profile_default`, `hardware_auto`, or `env`).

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
# Built-in profiles: "low_memory" | "balanced" (default) | "throughput"
profile = "balanced"
arena_mode = "adaptive"
process_arena_limit = "512MiB"
request_arena_floor = "256KiB"
request_arena_initial = "1MiB"
request_arena_ceiling = "64MiB"
max_in_flight = 32
worker_threads = "auto"           # CPU cores capped by max_in_flight (compute / SQL / SSR)
reactor_threads = "auto"          # CPU/2 clamped 2..8 (kqueue/epoll non-blocking I/O)
event_loop = "async_edge_triggered"
io_vectorization = true
read_timeout_ms = 15000
idle_timeout_ms = 30000
max_header_bytes = 16384
max_keepalive_requests = 1000
```

| Parameter | `low_memory` (Fixed) | `balanced` (Adaptive, Default) | `throughput` (Adaptive) | Active Runtime Effect (`RFC-0012`) |
| :--- | :--- | :--- | :--- | :--- |
| **`reactor_threads`** | `auto` (`2..8`) | `auto` (`2..8`) | `auto` (`2..8`) | Parallel `kqueue`/`epoll` + `SO_REUSEPORT` network I/O threads |
| **`worker_threads`** | `auto` (capped) | `auto` (capped) | `auto` (capped) | Compute/SQL/SSR workers calling `server_next_request` |
| **Req Arena Floor / Init** | `64 KiB` / `256 KiB` | `256 KiB` / `1 MiB` | `1 MiB` / `4 MiB` | Clamped `render_budget` (`server_render_arena_budget`) |
| **Req Arena Ceiling** | `8 MiB` | `64 MiB` | `256 MiB` | Per-request `arena_scope` capacity in worker loops |
| **Max In-Flight** | `8` | `32` | `128` | Bounded queue capacity before HTTP `503 + Retry-After: 1` |
| **Process Arena Limit** | `128 MiB` | `512 MiB` | `2 GiB` | Profile ceiling invariant (plus `YAZA_RT_V1_PROCESS_LIMIT_BYTES`) |

The parser enforces the invariant:
$$\text{floor} \le \text{initial} \le \text{ceiling} \le \text{process\_arena\_limit}$$

In addition, **RFC-0013** adds **Per-Endpoint QoS Profiles** (`[api.profiles.<name>]`), shorthand routes (`[api.routes]`), and grouped overrides (`[[api.endpoints]]` with shared `matches` pools and `max_in_flight` sub-caps):
- **Pre-body C Reactor enforcement:** `max_request_body_bytes` (including `0` rejecting `chunked` probes immediately) and 3-level atomic bulkhead pools (`global >= profile >= endpoint_group`) are checked before reading request bodies or queueing workers.
- **Per-request `arena_scope` budgets:** `server_req_arena_budget` and `server_req_render_budget` dynamically size each worker's nested arenas, while `yaza config` verifies `worst_case_arena_bytes <= process_arena_limit`.

See [RFC 0012](docs/rfcs/0012-high-traffic-core-architecture.md) and [RFC 0013](docs/rfcs/0013-per-endpoint-qos-bulkheads.md) for the full concurrency, QoS bulkhead, distributed middleware, and engine hardening design.

---

## Database Support & Binary Format YBIF

YAZA provides first-class standard library drivers with wire-protocol implementations plus the **YBIF** binary interchange format:

1. **YazaBase 1.3.1 (`std/db/yazabase` & `std/db/yazabase_embedded`):** Tier 1/2/3 Embedded + Clustered ACID SQL engine with 16 KiB Clustered B+Tree indexing, ARIES write-ahead logging, CLOCK LRU Buffer Pool (`5.060 µs` median warm point SELECT, `page_read = 0`), 64-entry Prepared Plan Cache, 10k-row direct streaming aggregates, Group Commit (`100 tx → 1 fsync`), explicit MVCC (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), Transparent Page Encryption (`YDE1`, AES-256-CTR + HMAC), Vector Search (Flat + HNSW), FTS BM25, PITR & CDC, Horizontal FNV-1a Sharding (`66.2 ns/route`), Online Schema Migrations, Native Binary JSONB (`YJB1`), WAL Streaming Replication, Raft-Lite HA, and fail-closed **`pgwire v3`** (`16.0 (YazaBase 1.3.1)` with RFC 5802 `SCRAM-SHA-256`). The separately versioned JDBC 4.2 driver remains `yazabase-jdbc-1.1.1.jar`; mobile KV persistence is exposed through `std/db/yazabase_mobile_kv`.
2. **YBIF Binary Format (`std/ybif` & `yazabase_result_encode_ybif`):** Deterministic binary wire format with 4-byte magic (`YBIF`), versioned header, and length-prefixed typed cells — direct C encoder runs **2.35× faster** & **24.6% smaller** than JSON across `20,000` × 16-row SQL batches (`10.820 ms`, `896 B` vs `25.414 ms`, `1,188 B`); scalar `std/ybif` runs **2.74× faster** & **31.9% smaller** (`7.932 ms`, `49 B` vs `21.726 ms`, `72 B`).
3. **PostgreSQL (`std/db/postgres` & `std/pg/transport`):** Pure YAZA client implementing PostgreSQL Wire Protocol v3, SCRAM-SHA-256 authentication with channel-binding support, native socket TLS (`SSLRequest` + `libcurl` TLS upgrade + loopback `getpeername` inspection), native 16-byte `CancelRequest`, and typed `DbValue` mapping.
4. **MySQL (`std/db/mysql`):** Wire Protocol v10 client with `caching_sha2_password` scramble and command batching.
5. **Microsoft SQL Server (`std/db/mssql`):** Tabular Data Stream (TDS) wire protocol with prelogin handshake and batch execution.
6. **NoSQL Stores (`std/db/nosql`):** Redis RESP serialization for key-value storage and MongoDB BSON / `OP_MSG` wire framing for document stores.

### YazaBase CLI
Inspect and manipulate databases directly from the terminal:
```sh
# Interactive SQL REPL
yazabase shell ./data my_db

# Execute direct parameterized SQL
yazabase sql ./data my_db "SELECT id, sku, price_minor FROM products WHERE available = $1" --param boolean:true

# Database backup & restore
yazabase backup ./data my_db ./backups
yazabase restore ./backups my_db ./data_restored
```

---

## Benchmarks

All historical benchmark baselines have been retired; every table below comes from clean, reproducible runs executed on **05 December 2026** (`darwin arm64`, Apple Silicon, `macOS 26.5`, 10 logical CPUs, **`YAZA LLVM 1.3.1 -O2`** & **`yazabase 1.3.1`**, 0 failed requests — [complete v1.3.1 report](docs/benchmarks/v1.3.1-2026-12-05.md)):

### Cloud-Native Microservice Comparison (6 Runtimes, Persistent DB + HMAC-SHA256)

Endpoints: `GET /healthz`, `GET /api/v1/quote` (math + HMAC-SHA256), `POST /api/v1/orders` (JSON parse + HMAC-SHA256), and `GET /api/v1/catalog?id=500` (10,000-row persistent embedded DB PK lookup: YazaBase vs SQLite 3):

| Runtime | Quote + HMAC ($c=8$) | Quote + HMAC ($c=32$) | Order POST ($c=8$) | Embedded DB Lookup ($c=8$) | Peak RSS | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| **Rust `1.99.1` (`-O2`)** | `100,724 req/s` (`74 µs`) | `118,691 req/s` (`247 µs`) | `96,876 req/s` (`76 µs`) | `70,531 req/s` (`102 µs`) | `3.34 MiB` | `549.3 KB` |
| **YAZA `v1.3.1` (`-O2`)** | **`94,212 req/s`** (`79 µs`) | **`118,113 req/s`** (`237 µs`) | **`88,659 req/s`** (`84 µs`) | `67,400 req/s` (`107 µs`) | **`8.25 MiB`** | `1,931.9 KB` |
| **Go `1.27.3` (`net/http`)** | `87,148 req/s` (`84 µs`) | `118,352 req/s` (`237 µs`) | `82,939 req/s` (`88 µs`) | `68,655 req/s` (`104 µs`) | `21.25 MiB` | `9,192.0 KB` |
| **Nim `2.2.12` (`-d:release`)** | `84,377 req/s` (`85 µs`) | `89,517 req/s` (`337 µs`) | `78,884 req/s` (`92 µs`) | `78,791 req/s` (`92 µs`) | `6.64 MiB` | `359.1 KB` |
| **Node.js `v26.0.0` (`node:http`)** | `83,218 req/s` (`93 µs`) | `85,111 req/s` (`329 µs`) | `69,505 req/s` (`104 µs`) | `70,743 req/s` (`94 µs`) | `79.66 MiB` | VM |
| **Python `3.9.6` (`http.server`)** | `19,241 req/s` (`372 µs`) | `19,037 req/s` (`1,627 µs`) | `17,761 req/s` (`408 µs`) | `11,395 req/s` (`660 µs`) | `22.03 MiB` | VM |

*On `GET /healthz` ($c=8$): YAZA `v1.3.1` leads all 6 runtimes at **`101,638 req/s`** (`74 µs` $p50$) with the fastest cold start (**`14.6 ms`**).*

### HTTP/1.1 Loopback API (`GET /api/response`, 1-Item JSON, `v1.3.1` on 05 Dec 2026)

| Runtime | $c=1$ req/s ($p50$) | $c=8$ req/s ($p50$) | $c=32$ req/s ($p50$ / $p99$) |
| :--- | ---: | ---: | ---: |
| **Rust (`rustc 1.99.1 -O`)** | `37,475` (`26 µs`) | `104,010` (`72 µs`) | `121,991` (`246 µs` / `706 µs`) |
| **YAZA `v1.3.1` (`-O2`)** | `27,750` (`35 µs`) | **`96,150`** (`78 µs`) | **`121,960`** (**`233 µs` / `700 µs`**) |
| **Go (`go1.27.3`)** | `26,279` (`36 µs`) | `82,993` (`88 µs`) | `112,023` (`247 µs` / `841 µs`) |
| **Node.js `v26.0.0`** | `27,379` (`34 µs`) | `82,558` (`89 µs`) | `90,959` (`308 µs` / `808 µs`) |
| **Nim (`2.2.12 -d:release`)** | `27,675` (`34 µs`) | `82,411` (`89 µs`) | `85,760` (`359 µs` / `706 µs`) |
| **PHP `8.5.6`** | `8,994` (`106 µs`) | `26,237` (`282 µs`) | `26,404` (`1,135 µs` / `1,790 µs`) |
| **Python `http.server`** | `12,871` (`76 µs`) | `18,192` (`398 µs`) | `17,821` (`1,682 µs` / `3,711 µs`) |

*On `POST /api/echo` ($c=8$): YAZA `v1.3.1` sustains **`93,521 req/s`** (`78 µs` $p50$), beating Node.js `v26.0.0` (`84,054`), Nim `2.2.12` (`79,302`), and Go `1.27.3` (`76,257`).*

### Fullstack Arena-SSR & Starter Templates ($c=8$, `v1.3.1` on 05 Dec 2026)

| Runtime / Template | Full SSR HTML | Hypermedia Fragment | JSON API | Static CSS (200 / 304) | Peak RSS |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **YAZA `v1.3.1` Arena-SSR (`297.8 KB` bin)** | `40,677 req/s` (**`137 µs`**) | **`68,651 req/s`** (`117 µs`) | **`76,336 req/s`** (`74 µs`) | **`68,801`** / **`80,783 req/s`** | **`6.84 MB`** |
| **Go `1.27.3` (`12.2 MB` bin)** | `41,240 req/s` (`155 µs`) | `39,945 req/s` (`165 µs`) | `71,690 req/s` (`86 µs`) | `66,258` / `80,534 req/s` | `22.47 MB` (`3.28×`) |
| **Node.js `v26.0.0` (V8)** | `37,984 req/s` (`176 µs`) | `38,765 req/s` (`174 µs`) | `69,644 req/s` (`98 µs`) | `62,822` / `78,360 req/s` | `73.31 MB` (`10.7×`) |
| **`yaza new --web` (`355.4 KB`, `9.6 ms`)** | `65,784 req/s` (`82,364` @ c=32) | — | `/healthz`: `67,218` (`57,608` @ c=32) | `63,290` / `66,657` (`86,243` @ c=32) | `9.09 MB` |
| **`yaza new --minimal-api` (`337.0 KB`, `8.0 ms`)** | `70,749 req/s` (`68,557` @ c=32) | — | `70,349 req/s` (`87,330` @ c=32) | — | `7.50 MB` |
| **`yaza new --fullstack` (`525.6 KB`, `44.0 ms`)** | `25,494 req/s` (`26,672` @ c=32 · live SQL) | — | `/healthz`: `67,224` (`88,204` @ c=32) | `63,468` / `65,371` (`85,861` @ c=32) | `28.69 MB` (`40.38 MB` w/ DB) |

### Data Science, Statistical Computing & SciPy Golden Cross-Validation (`std/data/*`, 05 Dec 2026)

Executed via `scripts/bench-data-science.sh` and `scripts/validate-data-science.sh` on `darwin arm64` (`YAZA LLVM 1.3.1 -O2`, `debug`, and `ASan+UBSan`) comparing **YAZA (`-O2` · `std/data/*`)** against **Python `3.9.6` (`stdlib`)** + 86-case SciPy golden fixtures (`tests/stdlib/data_science_golden.json`):

| Workload | YAZA `v1.3.1` (`-O2` · `std/data/*`) | Pure Python `3.9.6` (`stdlib`) | Speedup / Notes |
| :--- | :--- | :--- | :--- |
| **Welford 4-Moment Stats (Mean, Var, Skew, Kurt · 1M pts)** | **`13.95 ms`** (1-pass Welford) | `340.62 ms` | **24.4× faster**; ill-conditioned var exact (`1`) vs `0.0` |
| **Centered 1-Pass OLS Regression + $R^2$ (1M pts)** | **`9.46 ms`** (1-pass `ml_ols_fit`) | `162.99 ms` | **17.2× faster**; shifted OLS exact (`2`) vs `nan` |
| **Vector Z-Score + Sequential EWMA + Dot (100K pts)** | **`5.91 ms`** | `16.43 ms` | **2.78× faster** |
| **Silverman Gaussian KDE (320K evals)** | **`20.69 ms`** | `23.42 ms` | **1.13× faster** |
| **Columnar DataFrame ETL (5,000-row CSV Parse + FillNA + Filter + GroupBy + Inner Join)** | **`4.21 ms`** (`2.76 ms` parse + `1.44 ms` ops) | `8.12 ms` (`5.04 ms` parse + `3.08 ms` ops) | **1.93× faster** total ETL |
| **Process Peak RSS (Full Suite + DataFrame ETL)** | **`18.23 MiB`** (`19,120,128 B` · 0 GC) | `31.92 MB` | **1.75× lower RAM** · 86/86 SciPy golden PASS (`qnorm max_rel_err=2.10e-15`) |

#### Automated 86-Case SciPy Golden Cross-Validation (`tests/stdlib/data_science_golden.json`)

Verified across `debug`, `release (-O2)`, and `ASan+UBSan` by `tests/stdlib/data_science_golden_check.yz` (`scripts/validate-data-science.sh`):

| Distribution / Statistical Function | Test Domain (Tails, Small $df$, Extreme Params) | Measured Max Error vs SciPy | Enforced CI Tolerance |
| :--- | :--- | :--- | :--- |
| **`stats_normal_ppf` (`qnorm` / `norm.ppf`)** | 23 quantiles: $p \in [10^{-12}, 1 - 10^{-12}]$ (Acklam + 3 Halley steps) | **`max_rel_err = 2.10e-15`** | `rel_err <= 1.0e-13` |
| **`stats_normal_cdf` (`pnorm` / `norm.cdf`)** | 15 points: $z \in [-7.0, +7.0]$ (`erfc` lower-tail branch) | **`max_abs_err = 1.11e-16`** | `abs_err <= 1.0e-14` |
| **`stats_normal_sf` (`1 - pnorm` / `norm.sf`)** | 15 points: $z \in [-7.0, +7.0]$ (deep upper tail $1.28 \times 10^{-12}$) | **`max_rel_err = 1.30e-14`** | `rel_err <= 1.0e-12` |
| **`math_betainc_reg_float64` ($I_x(a,b)$ / `pbeta`)** | 11 cases: $(a,b) \in [(0.5, 0.5), (80.0, 0.5)]$ (Lentz CF) | **`max_abs_err = 5.00e-15`** | `abs_err <= 1.0e-12` |
| **`math_gammainc_upper_reg_float64` ($Q(a,x)$ / `pgamma`)** | 10 cases: $(a,x) \in [(0.5, 0.05), (80.0, 95.0)]$ (Series / Lentz CF) | **`max_abs_err = 9.33e-15`** | `abs_err <= 1.0e-12` |
| **`stats_student_t_p_two_tailed` (`pt` two-tailed)** | 13 cases: $df \in \{1, 2, 3.5, 5, 10, 30, 120\}$, $|t| \le 12.71$ | **`max_abs_err = 2.11e-15`** | `abs_err <= 1.0e-11` |
| **`stats_f_dist_p_upper` (`pf` upper-tail)** | 6 cases: $(d_1, d_2) \in \{(1,2), (2,5), (3,12), (5,50), (10,100)\}$ | **`max_abs_err = 2.74e-16`** | `abs_err <= 1.0e-11` |
| **`stats_chi2_p_upper` (`pchisq` upper-tail)** | 7 cases: $df \in \{1, 2, 3, 5, 10, 30\}$ | **`max_abs_err = 1.46e-16`** | `abs_err <= 1.0e-11` |

Run the terminal CLI chart showcase or full validation suite directly:
```sh
yaza run examples/data-science-cli-charts.yz
sh scripts/validate-data-science.sh
sh scripts/bench-data-science.sh
```

### Full Ecosystem Summary (`05 Dec 2026` · `YAZA LLVM 1.3.1` · `darwin arm64`)

Full reproducible measurements across the `YAZA LLVM 1.3.1` toolchain, Arena runtime, Microservice, Arena-SSR, Starter Templates, Core, Search, YazaBase Tier 1/2/3 + YBIF, Data Science, and Mobile C ABI ([complete v1.3.1 report](docs/benchmarks/v1.3.1-2026-12-05.md)):

| Subsystem | Measured Result (`-O2`) | Latency (`p50` / `p95`) | Memory / Artifact Footprint |
| --- | --- | --- | --- |
| **Core (7 Workloads) & 5M Binary Search** | **`4.425 ms`** Core mean · **`92.887 ms`** Search (`ListView`) | **Core beats Go (`4.865`), Rust (`5.948`), Nim (`6.483`)** | Sum 10M **`1.393 ms`** · `List[Number]` **`319.306 ms`** |
| **Arena 1M Scope Cycles & 200K Soak** | **`20.28M ops/s`** (`49.31 ns`) · **`10.65M/s`** soak (`18.77 ms`) | Beats Node `v26` (`45.76 ms`) by **2.44×** & Python (`67.45 ms`) | **`1.453 MiB`** / **`5.95 MB`** RSS · 11/11 gates PASS |
| **Cloud-Native Microservice (`c=8` / `c=32`)** | **`94,212`** / **`118,113 req/s`** Quote+HMAC · **`101,638`** `/healthz` | `79 µs` (`c=8`) · `237 µs` (`c=32`) | **`8.25 MiB`** RSS · `14.6 ms` cold start |
| **Fullstack Arena-SSR (`c=8`)** | **`68,651`** Frag · **`80,783`** 304 ETag · **`40,677`** Full SSR req/s | `117 µs` / `69 µs` / **`137 µs`** | **`6.84 MB`** RSS · `297.8 KB` binary |
| **YazaBase Warm Point `SELECT` & 10k Scans** | **`5.060 µs`** PK · **`120.5 µs`** Range · **`190.8 µs`** `SUM` | `0` disk reads · `500` INSERT `7.272 ms` p50 | `UPDATE` `10.12 ms`/500 · `DELETE` `8.98 ms`/500 · `22.41 MiB` RSS |
| **YazaBase vs SQLite 3 / PG 18 & Tier 1/2/3** | **`0.018 ms`** PK · **`0.089–0.093 ms`** Filtered · **`0.027–0.028 ms`** Narrow | **Beats PG `18.6` on all 7/7 warm queries (`0.3×–0.9×`)** | FTS `6.52 µs`/q · JSONB path `1.96 µs` · **`66.2 ns`** Shard |
| **YBIF Binary Format vs JSON (`20k×`)** | Direct C **`10.820 ms`** (`2.35×`) · Scalar **`7.932 ms`** (`2.74×`) | vs JSON `25.414 ms` / `21.726 ms` | **24.6% smaller** SQL (`896 B`) · **31.9%** scalar (`49 B`) |
| **Mobile Native Engine C ABI (`1 B` / `1 KiB` / `32 KiB`)** | **`2.27M`** init · **`4.00M`** / **`1.34M`** / **`64.5K ops/s`** | `0.125 µs` / `0.250 µs` / `0.709 µs` / `14.92 µs` | **`2.188 MiB`** Peak RSS |

---

## Security & Verification

YAZA `v1.3.1` enforces **11 out of 11 verified runtime safety gates** plus **7 AppSec E2E suites** (`tests/stdlib/security_appsec_v131_test.yz` PASS):

1. **ThreadSanitizer (`TSan`):** 200,000 concurrent request scopes across 8 async worker threads completed with **0 data races** (`scripts/validate-runtime-v1-sanitizers.sh`).
2. **AddressSanitizer (`ASan`):** 100% of use-after-free and dangling pointer attempts trapped via deterministic arena-reset poisoning.
3. **Compile-Time Ownership & Borrow Checker:** Rejects use-after-move, overlapping mutable borrows, and cross-thread escapes at compile time with 0.0 ms runtime overhead.
4. **Public-Production AppSec Suite (`std/`):** SSRF-safe HTTP socket policy, CIDR `trusted_proxies`, 64-shard LRU token bucket rate limiter, safe CORS builder, JWT `expected_alg` pinning, timestamped HMAC webhook replay protection, and fail-closed YazaBase SCRAM-SHA-256 + admin RBAC.
5. **Non-Reparse VFS Confinement (`yazabase_vfs_v1`):** Blocks directory traversal (`../`), null byte injections, and symlink escapes outside the database root under ASan, UBSan, and TSan.
6. **Storage Fuzzing & Constant-Time Auth:** ARIES WAL CRC32C recovery, Argon2id (`std/crypto/password`), and HMAC-SHA256 constant-time JWT/YWT verification.
7. **Adversarial Fuzzing, Multi-Line SQLi SAST & Live Fullstack DAST (`scripts/validate-security-adversarial.sh`):** Executes 1,984 parser/PG Wire mutation fuzz cases (`--release` + `ASan/UBSan`), cross-line `YZA-SEC-004` SQLi audit checks, and live HTTP DAST probes (SQLi login/stored payloads, stored XSS escaping, CSRF 403, brute-force 429, raw traversal, and CL+TE smuggling).

---

## Editor Support

- **Visual Studio Code:** Install the official extension from the [VS Code Marketplace](https://marketplace.visualstudio.com/) or [Open VSX](https://open-vsx.org/) (`yaza-project-studios.yaza-language`), providing syntax highlighting, snippets, and diagnostic integration.
- **Tree-sitter & LSP:** Native grammar definitions located in `editors/`.

---

## Contributing, Security & License

- **Contributing Guide:** [CONTRIBUTING.md](CONTRIBUTING.md)
- **Security Policy:** [SECURITY.md](SECURITY.md)
- **License:** [Apache License 2.0](LICENSE) — free for commercial and non-commercial use.
