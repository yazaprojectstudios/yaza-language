# YAZA

[![License](https://img.shields.io/badge/License-Apache%202.0-blue.svg)](LICENSE)
[![Release](https://img.shields.io/badge/Release-v1.4.0-green.svg)](https://github.com/yazaprojectstudios/yaza-language/releases)
[![Build Matrix](https://img.shields.io/badge/Platforms-macOS%20%7C%20Linux%20%7C%20Windows%20%7C%20Android%20%26%20iOS%20ARM64-blue.svg)](https://github.com/yazaprojectstudios/yaza-language/actions)
[![Zero-GC](https://img.shields.io/badge/Memory-Zero--GC%20%28Scoped%20Arenas%29-mint.svg)](#memory-model-arena_scope)
[![Benchmarks](https://img.shields.io/badge/Direct--Reactor-179%2C124%20req%2Fs%20%7C%2045%20%C2%B5s-yellowgreen.svg)](#benchmarks)
[![YazaBase](https://img.shields.io/badge/YazaBase%201.4.0-5.12%20%C2%B5s%20PK%20%7C%20SCRAM--SHA--256-teal.svg)](#database-support--binary-format-ybif)

**YAZA** is an **all-in-one self-hosted systems programming language** designed to build your entire stack in one native language: high-concurrency cloud backends, single-binary fullstack web applications, native mobile core engines, statistical/data-science pipelines, and ACID SQL databases. It compiles directly to native machine code via **LLVM** (`-O2`), eliminates garbage collection pauses using deterministic **Scoped Arenas (`arena_scope`)**, and ships with **YazaBase 1.4.0** (a built-in ACID Clustered B+Tree SQL engine — embedded & clustered HA/PostgreSQL-compatible with persistent `session` co-process pooling, RFC 5802 `SCRAM-SHA-256`, AES-256 Page Encryption, Vector Search/HNSW, FTS BM25, PITR/CDC, FNV-1a Sharding, Migrations & JSONB `YJB1`), the **YBIF** binary interchange format, **YAZA Backend Core FFI (`libyaza_core`)**, AppSec standard-library protections, and the **Mobile Native Engine (RFC 0010)** for Android and iOS.

---

## Key Features & Four Core Technology Pillars (`v1.4.0`)

### v1.4.0 Direct-Reactor Engine (`179k RPS`), Streaming `TextBuffer` & Polyglot `libyaza_core` FFI
- **`direct_per_core` Reactor & Round-Robin Connection Balancing (`runtime/src/yaza_reactor_v1.inc`, `std/server.yz`):** Thread-per-core `kqueue`/`epoll` mode eliminates cross-thread wakeups and mutexes for non-blocking workloads while distributing keep-alive accepts evenly across cores (`accept_rr`), paired with RFC-0013 per-profile `execution_mode` guardrails in `std/config/api_config.yz` (enabled by default on stateless `--minimal-api` and `--web` templates, while `--fullstack`, `--microservice`, and `--api` retain safe `async_edge_triggered` worker pools).
- **Single-Pass C SWAR HTTP/JSON/HTML Fast-Paths & Streaming `TextBuffer` (`runtime/src/yaza_runtime_v1.c`, `compiler/core_hir.yz`, `std/text.yz`):** Single-pass RFC 9112 header parsing (`rt_http_parse_meta`), zero-join wire formatting (`rt_http_format_wire` / `rt_web_format_wire`), strict SWAR escaping (`rt_json_escape_fast`, `rt_html_escape_strict`), and zero-concat `view` lowering onto `text_buf_*` push **`templates/minimal-api` to `166,114 RPS` (`/healthz`, `0.048 ms`) / `179,124 RPS` (`/api/v1/items`, `0.045 ms`)** and **Direct-Reactor Arena-SSR to `163,647 RPS` (`/healthz`) / `163,052 RPS` (16-item JSON) / `151,604 RPS` (16-row SSR HTML)** on `06 Dec 2026`.
- **Polyglot `libyaza_core` Engine (`bindings/{node,php,python,go}`, `yaza build --shared`):** Reusable C ABI & native bindings for **Node.js (N-API)** (`3.39M ops/s` RateLimiter, `1.27M ops/s` JWT HS256), **PHP/Laravel (FFI)** (`4.36M ops/s` RateLimiter), **Python/FastAPI (`ctypes`)**, and **Go (CGO)** with dual `accelerate`/`full` modes, Process-Shared SHM rate limiting, RS256/ES256/EdDSA JWT, SSRF/XSS guards, and embedded YazaBase + SQL adapters.
- **v1.3.3 Foundation Preserved:** Batch `list_literal` lowering (`10.65M scopes/s`), multi-line `YZA-SEC-004` SQLi SAST, 1,984-case adversarial fuzzing & live `--fullstack` DAST (`validate-security-adversarial.sh`), and persistent `yazabase session` pool (`25,190–26,640 req/s` fullstack SSR+SQL). See [CHANGELOG.md](CHANGELOG.md).

1. **Mobile Native Engine (RFC 0010 — Android & iOS ARM64):**
   - **LLVM AOT ARM64 Native Core Engine** (zero JIT, zero Garbage Collector) structured with modular MVI/Outbox `src/` modules (`state/`, `actions/`, `domain/`, `effects/`), `"YBIF"` binary state snapshots, task arenas, and embedded `YazaBase` (`--export-request` via `std/db/yazabase_mobile_kv`), connected to `"Welcome to YAZA Mobile"` 100% native Dumb UI (**Kotlin** on Android, **Swift / SwiftUI** on iOS) through the versioned **Thin C ABI Bridge** (`runtime/mobile/include/yaza_mobile_v1.h`, featuring `YAZA_MOBILE_EVENT_V1_ACTION = 4`, `512 KiB` max input payload, explicit buffer ownership, monotonic refcounted handle registry, `0` memory leaks).
   - **CLI Tooling:** `yaza new --mobile <name>`, `yaza init --mobile [dir]`, `yaza mobile doctor`, and `yaza mobile run --target android|ios` produce `v1.1.0` ARM64 artifacts: `android-arm64/libyaza_mobile.so` (`217,264 B`), `ios-arm64/libyaza_mobile.a` (`293,344 B`), and `ios-simulator-arm64/libyaza_mobile.a` (`289,240 B`).
   - **Measured `v1.3.3` C ABI Bridge Performance (`2026-12-05`):** `0.292 µs` (`create+destroy`, `2.72M ops/s`), `0.500 µs` (`1 B dispatch`, `1.71M ops/s`), `0.916 µs` (`1 KiB snapshot`, `1.04M ops/s`), `15.916 µs` (`32 KiB snapshot`, `59.6K ops/s`) at `2.594 MiB RSS`.
2. **Multi-Reactor HTTP Runtime, Per-Endpoint QoS Bulkheads, Arena-SSR MVC & Distributed Middleware (`std/server`, `std/web/*`, RFC-0012 & RFC-0013):**
   - **Multi-Reactor `kqueue`/`epoll` + `SO_REUSEPORT` (`runtime/src/yaza_reactor_v1.inc` & `std/server.yz`):** Non-blocking reactor pool (`reactor_threads = "auto"`) absorbs slow TCP reads, keep-alive reuse, pre-body canonicalized routing (`yaza_reactor_canonicalize_target`), per-endpoint body/timeout enforcement (`431`/`413`), and 3-level atomic bulkhead overload shedding (`Global`, `[api.profiles.*]` shared pool, `[[api.endpoints]]` sub-cap -> `503 + Retry-After`) independently from `worker_threads` (`"auto"` or explicit).
   - **Per-Endpoint Dynamic `arena_scope` & Static Cache:** Workers query per-request `server_req_arena_budget` and `server_req_render_budget` (zero escape across loops), backed by immutable startup `StaticAssetCache` in `std/web/static.yz`, partial DOM updates (`X-Yaza-Fragment` + `yaza-live.js`), HTML5 `view` syntax, `std/storage/s3.yz` (AWS SigV4 presigned + CRUD), `std/redis/client.yz` (pooled RESP), `std/outbox.yz` (Transactional Outbox + HMAC webhook relay with SSRF policy), pooled PostgreSQL (`std/pg/pool.yz`), HTTP 206 media streaming, and `yaza arch check`.
   - **6 Production CLI Project Templates:** `--minimal-api`, `--api`, `--web`, `--mvc` (alias `--fullstack`), `--microservice`, and `--mobile`.
   - **Measured `v1.3.3` Web, Starter Template & SSR Throughput (`2026-12-05`, `-O2`):** **`63,302 req/s`** (`c=8`) / **`80,284 req/s`** (`c=32`) `yaza new --web` SSR HTML & **`61,665–79,265 req/s`** `StaticAssetCache` CSS (`200`/`304`, `9.08 MB` RSS), **`80,179 req/s`** `yaza new --minimal-api` `/healthz` (`7.53 MB` RSS), **`25,190–26,640 req/s`** `yaza new --fullstack` SSR + live YazaBase SQL (`28.66 MB` RSS / `40.61 MB` w/ DB), **`55,761 req/s`** Full SSR HTML (`1.52×` Go), **`52,170 req/s`** Hypermedia Fragment, **`77,893 req/s`** JSON API & **`78,902 req/s`** 304 ETag at **`6.77 MB RSS`** (`299.9 KB` binary).
3. **Security-by-Construction (Default in Runtime & Standard Library):**
   - Verified under `ASan+UBSan`, `TSan` (200k concurrent scopes across 8 workers, `0` data races), macOS `leaks --atExit` (`0 leaks`), AppSec E2E test suite (`security_appsec_v131_test.yz`), 1,984-case adversarial fuzz corpus, and live `--fullstack` DAST (`validate-security-adversarial.sh`):
   - SSRF-safe HTTP transport (`allow_private_network = false` default checked at socket connect), CIDR `trusted_proxies`, 64-shard LRU token bucket rate limiting, safe CORS policy builder, explicit `jwt_verify_with_alg`, timestamped HMAC webhook replay protection, and Argon2id password verification (`std/crypto/password.yz`).
   - Auto HTML/attribute escaping (`std/web/view.yz`, blocking `svg`/`math`, `srcdoc`, `javascript:`/`data:`, and `on*` event attributes) + multi-line `YZA-SEC-004` SQLi `yaza audit --security`.
   - Strict `\r\n` HTTP parser & header-name whitespace rejection (`http_is_token_char`) against request smuggling & keep-alive desync, capability-rooted VFS (`O_NOFOLLOW` anti-symlink/path traversal), image upload magic-byte & SVG polyglot guards, and volatile memory zeroization.
4. **YazaBase 1.3.3 (Tier 1/2/3 Embedded + Clustered HA SQL Engine) & Binary Format YBIF:**
   - **Tier 1 / Tier 2 / Tier 3 Engine:** Built-in 16 KiB Clustered B+Tree engine with ARIES WAL CRC32C recovery, **CLOCK LRU Buffer Pool** (`page_read = 0`), **64-Entry Prepared Plan Cache**, **Group Commit**, explicit multi-statement MVCC (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), **Transparent Page Encryption (`YDE1`, AES-256-CTR + HMAC)**, **Concurrent Actor Engine**, **Vector Search (Flat + HNSW)**, **Full-Text Search BM25 (`6.76 µs/query`)**, **PITR & CDC Stream**, **Horizontal FNV-1a Sharding (`70.4 ns/route`)**, **Online Schema Migrations**, **Binary JSONB (`YJB1`) + GIN-style Index**, **WAL Streaming Replication**, **Raft-Lite HA**, and fail-closed **`pgwire v3`** (`16.0 (YazaBase 1.3.3)` with RFC 5802 `SCRAM-SHA-256`).
   - **Measured `v1.3.3` YazaBase Speed (`2026-12-05`, `-O2`):** Warm Point `SELECT` **`5.120 µs`** median (`5.000 µs` min, `page_read = 0`), Filtered Range **`134 µs`**, 10k-row `COUNT(*)`/`SUM` **`218–230 µs`**, `22.27 MiB` embedded RSS; beats PostgreSQL `18.6` on all **7 / 7** warm paired queries (**`0.016 ms`** PK vs `0.024 ms`, **`0.174 ms`** Full Scan vs `0.251 ms`, **`0.087–0.089 ms`** Filtered `COUNT` vs `0.269–0.279 ms`).
   - **YAZA Binary Interchange Format (`YBIF`):** Direct C encoder runs **`1.81×` faster** & **`24.6%` smaller** than JSON across `20,000` × 16-row batches (`8.713 ms`, `896 B` vs `15.813 ms`, `1,188 B`); scalar `std/ybif` runs **`2.24×` faster** & **`31.9%` smaller** (`4.451 ms`, `49 B` vs `9.954 ms`, `72 B`).
   - **Pluggable External Database Adapters & JDBC 4.2:** Native wire-protocol clients for **PostgreSQL**, **MySQL**, **MSSQL**, **Redis/MongoDB**, plus the separately versioned **YazaBase JDBC Driver (`yazabase-jdbc-1.1.1.jar`)**.
   - **Zero-GC Statistical, DataFrame & Visualization Suite (`std/data/*`):** Welford 1M **`10.37 ms`** (**32.7×** Python `339.10 ms`), OLS 1M **`7.8 ms`** (**20.7×** `161.33 ms`), DataFrame 5K ETL **`3.98 ms`** (`18.27 MiB` RSS vs Python `31.41 MB`), **86/86 SciPy golden PASS** (`max_rel_err = 2.10e-15`), 18 zero-JS SVG chart types, and 6 terminal CLI charts.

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
Pre-built archives for the released targets are available on the [Releases](https://github.com/yazaprojectstudios/yaza-language/releases/tag/v1.4.0) page and [yazastudios.id/docs/install](https://yazastudios.id/docs/install/):
- `yaza-1.4.0-darwin-arm64.tar.gz` & `yaza-1.4.0-macos-arm64.pkg` (Apple Silicon)
- `yaza-1.4.0-darwin-x64.tar.gz` (macOS Intel)
- `yaza-1.4.0-linux-x64.tar.gz` (Linux x86-64)
- `yaza-1.4.0-linux-arm64.tar.gz` (Linux ARM64)
- `yaza-1.4.0-windows-x64.zip` (Windows x64 cross-build)
- `yazabase-1.4.0-*.tar.gz` / `.zip` (Standalone YazaBase)
- `yaza-language-support-1.4.0.vsix` (VS Code Extension)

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

1. **YazaBase 1.4.0 (`std/db/yazabase` & `std/db/yazabase_embedded`):** Tier 1/2/3 Embedded + Clustered ACID SQL engine with 16 KiB Clustered B+Tree indexing, ARIES write-ahead logging, CLOCK LRU Buffer Pool (`5.120 µs` median warm point SELECT, `page_read = 0`), 64-entry Prepared Plan Cache, 10k-row direct streaming aggregates, Group Commit, explicit MVCC (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), Transparent Page Encryption (`YDE1`, AES-256-CTR + HMAC), Vector Search (Flat + HNSW), FTS BM25 (`6.76 µs/query`), PITR & CDC, Horizontal FNV-1a Sharding (`70.4 ns/route`), Online Schema Migrations, Native Binary JSONB (`YJB1`), WAL Streaming Replication, Raft-Lite HA, and fail-closed **`pgwire v3`** (`16.0 (YazaBase 1.4.0)` with RFC 5802 `SCRAM-SHA-256`). The separately versioned JDBC 4.2 driver remains `yazabase-jdbc-1.1.1.jar`; mobile KV persistence is exposed through `std/db/yazabase_mobile_kv`.
2. **YBIF Binary Format (`std/ybif` & `yazabase_result_encode_ybif`):** Deterministic binary wire format with 4-byte magic (`YBIF`), versioned header, and length-prefixed typed cells — direct C encoder runs **1.81× faster** & **24.6% smaller** than JSON across `20,000` × 16-row SQL batches (`8.713 ms`, `896 B` vs `15.813 ms`, `1,188 B`); scalar `std/ybif` runs **2.24× faster** & **31.9% smaller** (`4.451 ms`, `49 B` vs `9.954 ms`, `72 B`).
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

### `v1.4.0` Direct-Reactor & Streaming `TextBuffer` Parity (**06 December 2026**, `darwin arm64`, `/usr/sbin/ab -n 50000 -c 8 -k`, `0` failed requests — [v1.4.0 report](docs/benchmarks/v1.4.0-2026-12-06.md)):

| Runtime & Worker Configuration | `GET /healthz` (RPS / Mean Lat.) | `GET /api/v1/tasks` 16 JSON (RPS / Mean Lat.) | `GET /` 16-row SSR HTML (RPS / Mean Lat.) | RSS Memory |
| :--- | :--- | :--- | :--- | :--- |
| **YAZA `v1.4.0` Direct-Reactor + `TextBuffer`** (`--release`, `8 reactors / 8 workers`, `direct_per_core`) | **`161,098 – 163,647 RPS`** (`0.049 – 0.050 ms`) | **`146,294 – 163,052 RPS`** (`0.049 – 0.055 ms`) | **`118,160 – 151,604 RPS`** (`0.053 – 0.068 ms`) | `15.16 – 15.25 MiB` |
| **Rust Axum `0.8.9` + Tokio `1.54`** (`--release`, `10-worker Tokio`) | **`169,029 RPS`** (`0.047 ms`) | **`126,399 RPS`** (`0.063 ms`) | **`145,352 RPS`** (`0.055 ms`) | `4.78 MiB` |
| **YAZA `v1.4.0` `templates/minimal-api`** (`--release`, `5 reactors / 10 workers`, `direct_per_core`) | **`166,114 RPS`** (`0.048 ms`) | **`179,124 RPS`** (`/api/v1/items`, `0.045 ms`) | — | `11.91 MiB` |

*(See [v1.4.0 report](docs/benchmarks/v1.4.0-2026-12-06.md) for Polyglot Backend Core FFI hot-path results: Node.js N-API `3.39M ops/s`, PHP FFI `4.36M ops/s`.)*

### `v1.3.3` Full-Ecosystem Baseline (**05 December 2026**, `darwin arm64`, Apple Silicon, `macOS 26.5`, 10 logical CPUs, **`YAZA LLVM 1.3.3 -O2`** & **`yazabase 1.3.3`**, 0 failed requests — [complete v1.3.3 report](docs/benchmarks/v1.3.3-2026-12-05.md)):

### Cloud-Native Microservice Comparison (6 Runtimes, Persistent DB + HMAC-SHA256)

Endpoints: `GET /healthz`, `GET /api/v1/quote` (math + HMAC-SHA256), `POST /api/v1/orders` (JSON parse + HMAC-SHA256), and `GET /api/v1/catalog?id=500` (10,000-row persistent embedded DB PK lookup: YazaBase vs SQLite 3):

| Runtime | Quote + HMAC ($c=8$) | Quote + HMAC ($c=32$) | Order POST ($c=8$) | Embedded DB Lookup ($c=8$) | Peak RSS | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| **Rust `1.99.1` (`-O2`)** | `100,983 req/s` (`74 µs`) | `120,519 req/s` (`244 µs`) | `97,997 req/s` (`75 µs`) | `72,161 req/s` (`98 µs`) | `3.28 MiB` | `549.3 KB` |
| **YAZA `v1.3.3` (`-O2`)** | **`89,239 req/s`** (`84 µs`) | **`117,537 req/s`** (`242 µs`) | **`84,982 req/s`** (`87 µs`) | `64,055 req/s` (`112 µs`) | **`8.23 MiB`** | `1,947.6 KB` |
| **Go `1.27.3` (`net/http`)** | `84,591 req/s` (`86 µs`) | `115,517 req/s` (`242 µs`) | `83,399 req/s` (`86 µs`) | `68,754 req/s` (`102 µs`) | `21.12 MiB` | `9,192.0 KB` |
| **Nim `2.2.12` (`-d:release`)** | `87,811 req/s` (`84 µs`) | `92,034 req/s` (`333 µs`) | `80,616 req/s` (`91 µs`) | `80,802 req/s` (`91 µs`) | `6.67 MiB` | `359.1 KB` |
| **Node.js `v26.0.0` (`node:http`)** | `80,807 req/s` (`94 µs`) | `85,955 req/s` (`320 µs`) | `67,199 req/s` (`106 µs`) | `72,733 req/s` (`93 µs`) | `79.47 MiB` | VM |
| **Python `3.9.6` (`http.server`)** | `18,708 req/s` (`384 µs`) | `18,236 req/s` (`1,635 µs`) | `16,523 req/s` (`418 µs`) | `11,260 req/s` (`667 µs`) | `22.02 MiB` | VM |

*On `GET /healthz` ($c=8$): YAZA `v1.3.3` achieves **`102,426 req/s`** (`72 µs` $p50$) with the fastest cold start (**`14.6 ms`**).*

### HTTP/1.1 Loopback API (`GET /api/response`, 1-Item JSON, `v1.3.3` on 05 Dec 2026)

| Runtime | $c=1$ req/s ($p50$) | $c=8$ req/s ($p50$) | $c=32$ req/s ($p50$ / $p99$) |
| :--- | ---: | ---: | ---: |
| **Rust (`rustc 1.99.1 -O`)** | `37,212` (`25 µs`) | `102,398` (`73 µs`) | `119,177` (`246 µs` / `662 µs`) |
| **YAZA `v1.3.3` (`-O2`)** | `27,706` (`35 µs`) | **`95,670`** (`77 µs`) | **`118,338`** (**`240 µs`** / `728 µs`) |
| **Go (`go1.27.3`)** | `26,422` (`36 µs`) | `84,333` (`88 µs`) | `110,619` (`255 µs` / `853 µs`) |
| **Node.js `v26.0.0`** | `28,244` (`34 µs`) | `87,671` (`89 µs`) | `89,465` (`321 µs` / `764 µs`) |
| **Nim (`2.2.12 -d:release`)** | `28,241` (`34 µs`) | `81,993` (`89 µs`) | `86,459` (`350 µs` / `682 µs`) |
| **PHP `8.5.6`** | `8,990` (`105 µs`) | `25,654` (`292 µs`) | `26,080` (`1,202 µs` / `1,853 µs`) |
| **Python `http.server`** | `12,507` (`75 µs`) | `17,370` (`406 µs`) | `18,511` (`1,657 µs` / `3,199 µs`) |

*On `POST /api/echo` ($c=8$): YAZA `v1.3.3` sustains **`94,648 req/s`** (`77 µs` $p50$), beating Node.js `v26.0.0` (`85,172`), Nim `2.2.12` (`80,400`), and Go `1.27.3` (`75,337`).*

### Fullstack Arena-SSR & Starter Templates ($c=8$, `v1.3.3` on 05 Dec 2026)

| Runtime / Template | Full SSR HTML | Hypermedia Fragment | JSON API | Static CSS (200 / 304) | Peak RSS |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **YAZA `v1.3.3` Arena-SSR (`299.9 KB` bin)** | **`55,761 req/s`** (**`141 µs`**) | **`52,170 req/s`** (`129 µs`) | `77,893 req/s` (`90 µs`) | **`72,668`** / `78,902 req/s` | **`6.77 MB`** |
| **Go `1.27.3` (`12.2 MB` bin)** | `36,586 req/s` (`178 µs`) | `37,087 req/s` (`182 µs`) | `74,760 req/s` (`101 µs`) | `64,957` / `82,576 req/s` | `22.78 MB` (`3.36×`) |
| **Node.js `v26.0.0` (V8)** | `29,923 req/s` (`202 µs`) | `40,213 req/s` (`172 µs`) | `78,585 req/s` (`80 µs`) | `62,642` / `81,956 req/s` | `73.73 MB` (`10.9×`) |
| **`yaza new --web` (`356.1 KB`, `14.1 ms`)** | `63,302 req/s` (`80,284` @ c=32) | — | `/healthz`: `65,470` (`83,099` @ c=32) | `61,665` / `64,524` (`79,265` @ c=32) | `9.08 MB` |
| **`yaza new --minimal-api` (`337.7 KB`, `14.9 ms`)** | — | — | `GET /`: `64,127` (`79,188` @ c=32) · `/api/v1/items`: `64,970` (`59,667` @ c=32) | — | `7.53 MB` |
| **`yaza new --fullstack` (`526.3 KB`, `65.1 ms`)** | `25,190 req/s` (`26,640` @ c=32 · live SQL) | — | `/healthz`: `65,047` (`61,347` @ c=32) | `61,576` / `63,942` (`58,008` @ c=32) | `28.66 MB` (`40.61 MB` w/ DB) |

### Data Science, Statistical Computing & SciPy Golden Cross-Validation (`std/data/*`, 05 Dec 2026)

Executed via `scripts/bench-data-science.sh` and `scripts/validate-data-science.sh` on `darwin arm64` (`YAZA LLVM 1.3.3 -O2`, `debug`, and `ASan+UBSan`) comparing **YAZA (`-O2` · `std/data/*`)** against **Python `3.9.6` (`stdlib`)** + 86-case SciPy golden fixtures (`tests/stdlib/data_science_golden.json`):

| Workload | YAZA `v1.3.3` (`-O2` · `std/data/*`) | Pure Python `3.9.6` (`stdlib`) | Speedup / Notes |
| :--- | :--- | :--- | :--- |
| **Welford 4-Moment Stats (Mean, Var, Skew, Kurt · 1M pts)** | **`10.37 ms`** (1-pass Welford) | `339.10 ms` | **32.7× faster**; ill-conditioned var exact (`1`) vs `0.0` |
| **Centered 1-Pass OLS Regression + $R^2$ (1M pts)** | **`7.8 ms`** (1-pass `ml_ols_fit`) | `161.33 ms` | **20.7× faster**; shifted OLS exact (`2`) vs `nan` |
| **Vector Z-Score + Sequential EWMA + Dot (100K pts)** | **`5.16 ms`** | `15.54 ms` | **3.01× faster** |
| **Silverman Gaussian KDE (320K evals)** | **`19.08 ms`** | `23.40 ms` | **1.23× faster** |
| **Columnar DataFrame ETL (5,000-row CSV Parse + FillNA + Filter + GroupBy + Inner Join)** | **`3.98 ms`** (`2.64 ms` parse + `1.34 ms` ops) | `7.75 ms` (`4.72 ms` parse + `3.03 ms` ops) | **1.95× faster** total ETL |
| **Process Peak RSS (Full Suite + DataFrame ETL)** | **`18.27 MiB`** (`19,152,896 B` · 0 GC) | `31.41 MB` | **1.72× lower RAM** · 86/86 SciPy golden PASS (`qnorm max_rel_err=2.10e-15`) |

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

### Full Ecosystem Summary (`05 Dec 2026` · `YAZA LLVM 1.3.3` · `darwin arm64`)

Full reproducible measurements across the `YAZA LLVM 1.3.3` toolchain, Arena runtime, Microservice, Arena-SSR, Starter Templates, Core, Search, YazaBase Tier 1/2/3 + YBIF, Data Science, and Mobile C ABI ([complete v1.3.3 report](docs/benchmarks/v1.3.3-2026-12-05.md)):

| Subsystem | Measured Result (`-O2`) | Latency (`p50` / `p95`) | Memory / Artifact Footprint |
| --- | --- | --- | --- |
| **Core (7 Workloads) & 5M Binary Search** | **`5.538 ms`** Core mean · **`95.707 ms`** Search (`ListView`) | **Core beats Rust (`6.123`), Nim (`6.640`)** | Sum 10M **`2.443 ms`** · `List[Number]` **`329.575 ms`** |
| **Arena 1M Scope Cycles & 200K Soak** | **`37.48M ops/s`** (`26.68 ns`) · **`10.78M/s`** soak (`18.55 ms`) | Beats Node `v26` (`45.51 ms`) by **2.45×** & Python (`67.17 ms`) | **`1.453 MiB`** / **`5.95 MB`** RSS · 11/11 gates PASS |
| **Cloud-Native Microservice (`c=8` / `c=32`)** | **`89,239`** / **`117,537 req/s`** Quote+HMAC · **`102,426`** `/healthz` | `84 µs` (`c=8`) · `242 µs` (`c=32`) | **`8.23 MiB`** RSS · `14.6 ms` cold start |
| **Fullstack Arena-SSR (`c=8`)** | **`55,761`** Full SSR (`1.52×` Go) · **`52,170`** Frag · **`78,902`** 304 ETag | `141 µs` / `129 µs` / `77 µs` | **`6.77 MB`** RSS · `299.9 KB` binary |
| **YazaBase Warm Point `SELECT` & 10k Scans** | **`5.120 µs`** PK · **`134 µs`** Range · **`218 µs`** `COUNT(*)` | `0` disk reads · `500` INSERT `7.011 ms` p50 | `UPDATE` `10.13 ms`/500 · `DELETE` `7.91 ms`/500 · `22.27 MiB` RSS |
| **YazaBase vs SQLite 3 / PG 18 & Tier 1/2/3** | **`0.016 ms`** PK · **`0.087–0.089 ms`** Filtered · **`0.025 ms`** Narrow | **Beats PG `18.6` on all 7/7 warm queries (`0.3×–0.8×`)** | FTS `6.76 µs`/q · JSONB path `1.99 µs` · **`70.4 ns`** Shard |
| **YBIF Binary Format vs JSON (`20k×`)** | Direct C **`8.713 ms`** (`1.81×`) · Scalar **`4.451 ms`** (`2.24×`) | vs JSON `15.813 ms` / `9.954 ms` | **24.6% smaller** SQL (`896 B`) · **31.9%** scalar (`49 B`) |
| **Mobile Native Engine C ABI (`1 B` / `1 KiB` / `32 KiB`)** | **`2.72M`** init · **`1.71M`** / **`1.04M`** / **`59.6K ops/s`** | `0.292 µs` / `0.500 µs` / `0.916 µs` / `15.92 µs` | **`2.594 MiB`** Peak RSS |

---

## Security & Verification

YAZA `v1.3.3` enforces **11 out of 11 verified runtime safety gates** plus **adversarial fuzzing, multi-line SAST & AppSec DAST suites** (`tests/stdlib/security_appsec_v131_test.yz` + `scripts/validate-security-adversarial.sh` PASS):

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
