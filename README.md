# YAZA

[![License](https://img.shields.io/badge/License-Apache%202.0-blue.svg)](LICENSE)
[![Release](https://img.shields.io/badge/Release-v1.6.4-green.svg)](https://github.com/yazaprojectstudios/yaza-language/releases/tag/v1.6.4)
[![Build Matrix](https://img.shields.io/badge/Platforms-macOS%20%7C%20Linux%20%7C%20Windows%20%7C%20Android%20%26%20iOS%20ARM64-blue.svg)](https://github.com/yazaprojectstudios/yaza-language/actions)
[![Memory](https://img.shields.io/badge/Memory-Scoped%20Arenas%20(No%20GC)-mint.svg)](#memory-model-arena_scope)
[![Benchmarks](https://img.shields.io/badge/Benchmarks-26%20Dec%202026%20(v1.6.2)-yellowgreen.svg)](#benchmarks)
[![YazaBase](https://img.shields.io/badge/YazaBase%201.6.4-4.07%20%C2%B5s%20PK%20%7C%20SCRAM--SHA--256-teal.svg)](#database-support--binary-format-ybif)

**YAZA** is an **experimental, self-hosted systems programming language** that compiles directly to native machine code via **LLVM** (`-O2`), uses deterministic **Scoped Arenas (`arena_scope`)** instead of a tracing garbage collector, and includes **YazaBase 1.6.4** (a built-in 16 KiB Clustered B+Tree ACID SQL engine — embedded & standalone server with `pgwire v3` / `SCRAM-SHA-256`, `YDE1` page encryption, FTS BM25, JSONB `YJB1`, vector search, PITR/CDC, and FNV-1a sharding), the **YBIF** binary format, **YAZA Backend Core FFI (`libyaza_core`)**, and the **Mobile Native Engine (RFC 0010)** for Android and iOS.

> **Release status:** **`v1.6.4`** (`VERSION = 1.6.4`) adds direct `List[Text]` support in `process()`, the `+=` append operator (`List[T]`/`TextList` and scalars), collection-`if` (`if cond: item` / `if cond: [a, b]`) inside list literals, and structured `HttpClientHeader` / `HttpClientRequest` / `http_request_bytes` in `std/http_client.yz` — building on **`v1.6.3`** (HTTP/HTTPS client POST body aliasing fix) and **`v1.6.2`** (41 new stdlib modules, `std/ai/accel`, 6 inline LLVM bitwise builtins, Fase 0–5 hardening, and **Freestanding / Bare-Metal Kernel Core** support). *(Benchmark numbers below were measured on `26 Dec 2026` on the `v1.6.2` codebase and have not yet been re-measured on `v1.6.4`.)*

---

## Key Features & Runtime Architecture (`v1.6.2`)

### `v1.6.2` Stability, Performance & Systems Updates
- **Zero-Leak `await` Task Arena Copy & 64 KiB Buffered `stdout` (`runtime/src/yaza_core_v1.c`, `runtime/src/yaza_runtime_v1.c`):** `await` copies pointer-bearing task results into the caller arena and frees the task arena immediately; buffered `stdout` reduces `write()` syscall overhead on high-throughput CLI/logging workloads, with `fflush(stdout)` on fail/exit paths.
- **YazaBase WAL Preallocation, Direct Leaf Aggregates & Flat-RSS Server (`yazabase/wal_v1.yz`, `runtime/src/yaza_runtime_v1.c`):** Reusable WAL write buffer + 4 MiB WAL segment preallocation (`yaza_db_wal_initial_prealloc_bytes_v1()`, cutting 500-row batched `INSERT` from `188.94 ms` to `34.39 ms` on Apple M5), C direct leaf aggregate kernel (`bytes_ydbv1_leaf_direct_agg`, cutting 10k `full_scan_sum` to `0.076 ms`), L1d-resident `T12` exact non-linear YDBv1 checksum (`920.0 MiB/s`), and per-request `arena_scope` isolation in `yazabase serve` and `pg-serve`.
- **Inline LLVM Bitwise Builtins & Pure-YAZA Stdlib Suite (`v1.6.2`):** Added UB-safe `bit_and`, `bit_or`, `bit_xor`, `bit_shl`, `bit_shr`, and `bit_rotl32` LLVM intrinsics, alongside 14 AI/Media modules (`std/image`, `std/audio`, `std/ai/*`), 9 Robotics/HW modules (`std/robotics/*`, `std/hw/*`), and 18 All-Industry modules (`std/crypto/cipher`, `std/blockchain/merkle`, `std/data/structures`, `std/finance/{decimal,quant}`, `std/geo/gis`, `std/compress`, `std/science/{bio,quantum,signal}`, `std/iot/protocol`, `std/distributed/consensus`, `std/net/protocol`, `std/sim/physics`, `std/formats/document`, `std/time/calendar`, `std/ai/agent`). Pure-YAZA ChaCha20-Poly1305 AEAD improved from `~1.96 MiB/s` (`51.008 ms`) to `~408.6 MiB/s` (`0.239 ms`) on 50× 1 KiB enc+dec without adding an external C crypto kernel.
- **`direct_per_core` Reactor, Streaming `TextBuffer` & Polyglot `libyaza_core` FFI (since `v1.4.0`):** Thread-per-core `kqueue`/`epoll` mode with `accept_rr` balancing (default on stateless `--minimal-api` and `--web`; `--fullstack`, `--microservice`, and `--api` retain `async_edge_triggered`), single-pass C SWAR HTTP/JSON/HTML fast-paths, arena `TextBuffer` streaming `view` lowering, and C ABI bindings for **Node.js (N-API)**, **PHP/Laravel (FFI)**, **Python (`ctypes`)**, and **Go (CGO)**. See [CHANGELOG.md](CHANGELOG.md).

### Core Technology Pillars
1. **Mobile Native Engine (RFC 0010 — Android & iOS ARM64):**
   - **LLVM AOT ARM64 Native Core Engine** (no JIT, no GC) structured with MVI/Outbox modules (`state/`, `actions/`, `domain/`, `effects/`), `"YBIF"` binary snapshots, task arenas, and embedded `YazaBase` (`--export-request` via `std/db/yazabase_mobile_kv`), connected to native UI shells (**Kotlin** on Android, **Swift / SwiftUI** on iOS) through the **Thin C ABI Bridge** (`runtime/mobile/include/yaza_mobile_v1.h`, `512 KiB` max input payload, explicit buffer ownership, monotonic refcounted handle registry).
   - **CLI Tooling:** `yaza new --mobile <name>`, `yaza init --mobile [dir]`, `yaza mobile doctor`, and `yaza mobile run --target android|ios`.
   - **Measured C ABI Bridge (`2026-12-26`, Apple M5):** `0.416 µs` (`create+destroy`, `1.94M ops/s`), `0.541 µs` (`1 B` dispatch, `1.78M ops/s`), `0.917 µs` (`1 KiB` snapshot, `1.01M ops/s`), `14.958 µs` (`32 KiB` snapshot, `65.2K ops/s`) at `2.609 MiB` Peak RSS.
2. **Multi-Reactor HTTP Runtime, Per-Endpoint QoS Bulkheads & Arena-SSR MVC (`std/server`, `std/web/*`, RFC-0012 & RFC-0013):**
   - Non-blocking `kqueue`/`epoll` + `SO_REUSEPORT` reactor pool (`reactor_threads = "auto"`) with pre-body canonicalized routing, per-endpoint body/timeout limits (`431`/`413`), and 3-level atomic bulkhead overload shedding (`Global`, `[api.profiles.*]`, `[[api.endpoints]]` → `503 + Retry-After`).
   - Dynamic per-request `arena_scope` budgets, immutable startup `StaticAssetCache`, partial DOM updates (`X-Yaza-Fragment` + `yaza-live.js`), HTML5 `view` syntax, `std/storage/s3.yz`, `std/redis/client.yz`, `std/outbox.yz`, pooled PostgreSQL (`std/pg/pool.yz`), HTTP 206 media streaming, and `yaza arch check`.
   - **6 CLI Project Templates:** `--minimal-api`, `--api`, `--web`, `--mvc` (alias `--fullstack`), `--microservice`, and `--mobile`.
3. **Security Controls (Standard Library & Runtime):**
   - Verified under `ASan+UBSan`, `TSan` (200k concurrent scopes across 8 workers, `0` data races), macOS `leaks --atExit` (`0` leaks), 1,984-case adversarial fuzz corpus, and live `--fullstack` DAST (`validate-security-adversarial.sh`):
   - SSRF-safe HTTP transport (`allow_private_network = false` default checked at socket connect), CIDR `trusted_proxies`, 64-shard LRU token bucket rate limiting, safe CORS policy builder, explicit `jwt_verify_with_alg`, timestamped HMAC webhook replay protection, and Argon2id password verification (`std/crypto/password.yz`).
   - Auto HTML/attribute escaping (`std/web/view.yz`) + multi-line `YZA-SEC-004` SQLi `yaza audit --security`, strict `\r\n` HTTP parser & header validation, capability-rooted VFS (`O_NOFOLLOW`), image upload magic-byte guards, and volatile memory zeroization.
4. **YazaBase 1.6.2 (Embedded + Standalone Server SQL Engine) & YBIF:**
   - 16 KiB Clustered B+Tree engine with ARIES WAL CRC32C recovery, CLOCK LRU buffer pool (`page_read = 0`), 64-entry prepared plan cache, group commit, explicit MVCC (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), `YDE1` transparent page encryption (AES-256-CTR + HMAC), concurrent actor engine, vector search (Flat + HNSW), FTS BM25, PITR & CDC, FNV-1a sharding, online schema migrations, binary JSONB (`YJB1`), WAL streaming replication, Raft-Lite HA, and `pgwire v3` (`SCRAM-SHA-256`).
   - **Measured `v1.6.2` Speed (`2026-12-26`, Apple M5, `-O2`):** Warm point `SELECT` **`4.070 µs`** median (`page_read = 0`), 10k-row `COUNT(*)` **`48.2 µs`**, `SUM(val)` **`58.8 µs`**, range `2000..7000` **`49.7 µs`**, `500` batched `INSERT` **`34.39 ms`**, `20.59 MiB` embedded RSS. On paired 10k-row queries, YazaBase is faster than PostgreSQL `18.6` on all 7/7 warm queries, while in-process SQLite `3.51.0` remains faster on `pk_lookup`, `filtered_count`, `narrow_range_*`, and cold CLI startup.
   - **Pluggable External Adapters & JDBC 4.2:** Wire-protocol clients for **PostgreSQL**, **MySQL**, **MSSQL**, **Redis/MongoDB**, subprocess adapter `std/db/sqlite`, plus separately versioned JDBC driver (`yazabase-jdbc-1.1.1.jar`).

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
Pre-built archives for **`v1.6.4`** are available on [Releases](https://github.com/yazaprojectstudios/yaza-language/releases/tag/v1.6.4) and [yazastudios.id/docs/install](https://yazastudios.id/docs/install/):
- `yaza-1.6.4-darwin-arm64.tar.gz` & `yaza-1.6.4-macos-arm64.pkg` (Apple Silicon)
- `yaza-1.6.4-darwin-x64.tar.gz` (macOS Intel)
- `yaza-1.6.4-linux-x64.tar.gz` (Linux x86-64)
- `yaza-1.6.4-linux-arm64.tar.gz` (Linux ARM64)
- `yaza-1.6.4-windows-x64.zip` (Windows x64 cross-build)
- `yazabase-1.6.4-*.tar.gz` / `.zip` (Standalone YazaBase)
- `yaza-language-support-1.6.4.vsix` (VS Code Extension)

The Mobile Native Engine libraries and JDBC driver (`yazabase-jdbc-1.1.1.jar`) are versioned separately.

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
`floor <= initial <= ceiling <= process_arena_limit`

In addition, **RFC-0013** adds **Per-Endpoint QoS Profiles** (`[api.profiles.<name>]`), shorthand routes (`[api.routes]`), and grouped overrides (`[[api.endpoints]]` with shared `matches` pools and `max_in_flight` sub-caps):
- **Pre-body C Reactor enforcement:** `max_request_body_bytes` (including `0` rejecting `chunked` probes immediately) and 3-level atomic bulkhead pools (`global >= profile >= endpoint_group`) are checked before reading request bodies or queueing workers.
- **Per-request `arena_scope` budgets:** `server_req_arena_budget` and `server_req_render_budget` dynamically size each worker's nested arenas, while `yaza config` verifies `worst_case_arena_bytes <= process_arena_limit`.

See [RFC 0012](docs/rfcs/0012-high-traffic-core-architecture.md) and [RFC 0013](docs/rfcs/0013-per-endpoint-qos-bulkheads.md) for the full concurrency, QoS bulkhead, distributed middleware, and engine hardening design.

---

## Database Support & Binary Format YBIF

YAZA provides first-class standard library drivers with wire-protocol implementations plus the **YBIF** binary interchange format:

1. **YazaBase 1.6.2 (`std/db/yazabase` & `std/db/yazabase_embedded`):** 16 KiB Clustered B+Tree ACID SQL engine with ARIES WAL CRC32C recovery, 4 MiB WAL segment preallocation, CLOCK LRU buffer pool (`4.070 µs` median warm point `SELECT`, `page_read = 0`), C direct leaf aggregate kernel, 64-entry prepared plan cache, group commit, explicit MVCC (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), `YDE1` page encryption (AES-256-CTR + HMAC), vector search (Flat + HNSW), FTS BM25 (`6.68 µs/query`), PITR & CDC, FNV-1a sharding (`68.2 ns/route`), online schema migrations, binary JSONB (`YJB1`), WAL streaming replication, Raft-Lite HA, and `pgwire v3` (`SCRAM-SHA-256`). The JDBC 4.2 driver remains `yazabase-jdbc-1.1.1.jar`.
2. **YBIF Binary Format (`std/ybif` & `yazabase_result_encode_ybif`):** Deterministic binary wire format with 4-byte magic (`YBIF`). On `20,000` × 16-row SQL batches, the direct C encoder measures **`5.878 ms` / `896 B`** vs JSON C **`10.115 ms` / `1,188 B`** (`1.72×` faster, `24.6%` smaller). For pure-YAZA scalar records (`20,000` ops), `std/ybif` measures **`4.411 ms` / `49 B`** vs JSON **`9.540 ms` / `72 B`** (`2.16×` faster, `31.9%` smaller). For pure-YAZA 16-row SQL batches (`2,000` ops), `std/ybif` (`5.817 ms`) is slower than `std/json` (`2.522 ms`), so use the direct C encoder for batch SQL payloads.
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

All numbers below were measured on **26 December 2026** (`darwin arm64`, Apple Silicon M5, `macOS 26.5`, 10 logical CPUs) on the `v1.6.2` codebase (`-O2`), unless explicitly dated otherwise. Single-machine loopback benchmarks are provided for transparency and reproducibility, not as universal rankings.

### 1. All-Industry Stdlib Optimizations (Pure YAZA + Inline LLVM Bitwise Intrinsics, 5-run median)

| Workload | Before (`25 Dec 2026`) | After (`26 Dec 2026`) | Notes / Verification |
| :--- | ---: | ---: | :--- |
| **ChaCha20-Poly1305 AEAD** (`50 × 1 KiB` enc+dec, `100 KiB`) | `51.008 ms` (`~1.96 MiB/s`) | **`0.239 ms`** (`~408.6 MiB/s`) | Pure YAZA, inline `bit_*`, scalar state, zero per-block alloc; RFC 8439 §2.8.2 tag verified |
| **ChaCha20-only** (`16 × 64 KiB = 1 MiB`) | — | **`1.679 ms`** (`~595.6 MiB/s`) | Scalar, no NEON/SIMD |
| **Poly1305-only** (`16 × 64 KiB = 1 MiB`) | — | **`0.560 ms`** (`~1,785.7 MiB/s`) | 5×26-bit limbs, branchless final reduction |
| **AEAD 64 KiB** (`16 ×` enc+dec = `2 MiB`) | — | **`4.359 ms`** (`~458.8 MiB/s`) | Single-buffer encrypt, zero-copy streaming MAC |
| **CRC-32 IEEE** (`100 × 1 KiB = 100 KiB`) | — | **`0.601 ms`** (`~162.5 MiB/s`) | Pure YAZA table-free bit loop |
| **Merkle Tree** (1,024 leaves build + 1 proof + 1 verify) | `8.789 ms` | **`0.254 ms`** | Raw 32B RFC 6962 digests + reusable 65B `pair_buf` + single-build `MerkleTree` |
| **Merkle Tree** (1,024 leaves build + 1,024 proofs + verifies) | — | **`3.968 ms`** | Uses macOS CommonCrypto SHA-256 (`~0.32 µs/hash`) |
| **Dijkstra** (200 nodes, 394 edges, 100-run avg) | `0.608 ms` | **`0.1135 ms/run`** | CSR + parallel binary heap (`O((V+E) log V)`); still slower than C (`~10–40 µs`) because CSR is rebuilt per call |
| **Bloom Filter** (`100k` lookups, 4 hashes · inline format) | `7.254 ms` | **`3.410 ms`** | Same old param (includes `"k" + number_text(i % 1000)` per lookup) |
| **Bloom Filter** (`100k` lookups · pre-built `Text` / raw `Bytes`) | — | **`1.176 ms`** / **`0.446 ms`** | Bit-packed `Bytes` + bitwise double hashing (`4.46 ns/lookup` raw `Bytes`) |
| **Exact Decimal** (`100k` same-scale / mixed-scale+rescale / `dec_mul`) | `0.202 ms` | **`0.166 ms`** / **`0.927 ms`** / **`1.771 ms`** | Verified in `-O2` LLVM IR: not constant-folded or hoisted (`final=2234.56` / `1724.5432`) |
| **Geospatial Haversine** (`50k` varying coords) | `3.401 ms` | **`3.239 ms`** | `64.8 ns/op`; verified not hoisted in `-O2` IR |
| **LZ77** (`100 × 528 B → 144 B` enc+dec) | `2.558 ms` | **`2.100 ms`** | Round-trip exact |
| **Black-Scholes Greeks** (`10k` options) | `2.217 ms` | **`0.921 ms`** | `avg_px=10.4482` |
| **Quantum 8-qubit GHZ+Grover** (256 states) | `0.076 ms` | **`0.072 ms`** | `norm=1.0` |

### 2. GPU / AMX / C11 Matrix Multiplication (`std/ai/accel`, Apple M5, `--release`)

| Size (FLOPs) | Pure-YAZA Loop | `cpu-tiled-c11` (64×64) | `metal-gpu` (Apple M5 f32) | `accelerate-amx` (`cblas_dgemm`) |
| :--- | ---: | ---: | ---: | ---: |
| **128×128** (`4.19 MFLOPs`) | `53.765 ms` (`0.08 GFLOPS`) | `0.494 ms` (`8.50 GFLOPS`) | `0.713 ms` (`5.88 GFLOPS`, `diff=8.23e-7`) | `0.223 ms` (`18.78 GFLOPS`) |
| **256×256** (`33.55 MFLOPs`) | `375.102 ms` (`0.09 GFLOPS`) | `3.841 ms` (`8.74 GFLOPS`) | `1.996 ms` (`16.81 GFLOPS`, `diff=1.90e-6`) | `0.936 ms` (`35.85 GFLOPS`) |
| **512×512** (`268.44 MFLOPs`) | skipped | `31.340 ms` (`8.57 GFLOPS`) | `7.790 ms` (`34.46 GFLOPS`, `diff=2.09e-6`) | `3.972 ms` (`67.59 GFLOPS`) |

*Note: NVIDIA CUDA / cuBLAS loads dynamically via `dlopen`/`LoadLibraryA` and compiles cleanly under `-std=c11 -Wall -Wextra -Werror`, but live CUDA execution has not been verified on this Apple Silicon host.*

### 3. Cloud-Native Microservice (6 Runtimes, Persistent DB + HMAC-SHA256, `26 Dec 2026`)

| Runtime | Quote + HMAC (`c=8`) | Quote + HMAC (`c=32`) | Order POST (`c=8`) | Embedded DB (`c=8`) | Peak RSS | Binary Size |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| **YAZA `v1.6.2` (`-O2` · YazaBase)** | `98,296 req/s` (`75 µs`) | `121,092 req/s` (`234 µs`) | `93,405 req/s` (`78 µs`) | `67,278 req/s` (`108 µs`) | `7.86 MiB` | `2,113.2 KB` |
| **Rust `1.99.1` (`-O2` · SQLite 3)** | `96,370 req/s` (`77 µs`) | `112,264 req/s` (`262 µs`) | `93,308 req/s` (`78 µs`) | `69,715 req/s` (`102 µs`) | `3.31 MiB` | `549.3 KB` |
| **Nim `2.2.12` (`-d:release` · SQLite 3)** | `88,268 req/s` (`84 µs`) | `89,243 req/s` (`344 µs`) | `81,186 req/s` (`92 µs`) | `81,199 req/s` (`92 µs`) | `6.66 MiB` | `359.1 KB` |
| **Go `1.27.3` (`net/http` + CGO SQLite)** | `80,825 req/s` (`90 µs`) | `111,560 req/s` (`256 µs`) | `79,676 req/s` (`90 µs`) | `67,014 req/s` (`106 µs`) | `21.38 MiB` | `9,192.0 KB` |
| **Node.js `v26.0.0` (`node:http` + sqlite)** | `70,147 req/s` (`100 µs`) | `74,069 req/s` (`355 µs`) | `71,080 req/s` (`103 µs`) | `73,163 req/s` (`93 µs`) | `79.53 MiB` | VM |
| **Python `3.9.6` (`ThreadingHTTPServer`)** | `18,857 req/s` (`385 µs`) | `18,587 req/s` (`1,602 µs`) | `17,205 req/s` (`407 µs`) | `11,413 req/s` (`654 µs`) | `22.03 MiB` | VM |

*On `GET /healthz` (`c=8`): YAZA `103,349 req/s` (`72 µs`), Nim `100,693 req/s`, Rust `98,633 req/s`. On embedded DB PK lookup over HTTP, Nim, Node.js, Rust, and (narrowly in the separate web table run) Go are faster than YAZA. Note: `2,000`-req samples at ~70–120k req/s finish in ~0.02–0.03 s; small single-digit % differences fall within measurement noise pending ≥ 30 s/sample re-runs.*

### 4. HTTP/1.1 Loopback API (7 Runtimes, `GET /api/response` 1-Item JSON, `26 Dec 2026`)

| Runtime | `c=1` req/s (`p50`) | `c=8` req/s (`p50`) | `c=32` req/s (`p50` / `p99`) |
| :--- | ---: | ---: | ---: |
| **YAZA `v1.6.2` (`-O2`)** | `31,374` (`31 µs`) | `100,006` (`75 µs`) | `119,671` (`237 µs` / `724 µs`) |
| **Rust (`rustc 1.99.1 -O`)** | `37,237` (`26 µs`) | `100,031` (`74 µs`) | `114,266` (`261 µs` / `682 µs`) |
| **Go (`go1.27.3`)** | `26,427` (`36 µs`) | `81,952` (`89 µs`) | `113,355` (`248 µs` / `830 µs`) |
| **Node.js `v26.0.0`** | `27,272` (`35 µs`) | `83,720` (`92 µs`) | `87,593` (`328 µs` / `846 µs`) |
| **Nim (`2.2.12 -d:release`)** | `27,921` (`34 µs`) | `81,856` (`90 µs`) | `84,016` (`359 µs` / `694 µs`) |
| **PHP `8.5.6` built-in** | `9,019` (`105 µs`) | `28,767` (`264 µs`) | `28,224` (`1,078 µs` / `1,644 µs`) |
| **Python `3.9.6` (`http.server`)** | `12,802` (`77 µs`) | `18,729` (`386 µs`) | `18,371` (`1,636 µs` / `3,431 µs`) |

*At `c=8`: `POST /api/echo` YAZA `98,935` vs Rust `98,934`, `GET /healthz` YAZA `101,260` vs Rust `101,601`, `64-item JSON` YAZA `95,958` vs Rust `98,174`. Methodology caveat: `2,000` reqs/sample at ~100k req/s finishes in ~0.02 s, so small gaps (such as `c=32` vs Rust `119,671` vs `114,266`) fall within measurement noise until re-run for ≥ 30 s/sample.*

### 5. Starter Templates & Fullstack Arena-SSR (`26 Dec 2026`, `c=8` / `c=32`)

| Template / Workload | Binary / Cold Start | Peak RSS | `c=8` req/s (`p50`) | `c=32` req/s (`p50`) |
| :--- | :--- | :--- | :--- | :--- |
| **`yaza new --web`** (`direct_per_core`) | `390.6 KB` · `16.0 ms` | `12.66 MB` | `/` SSR `102,959` (`71 µs`) · `/healthz` `90,377` · CSS 200/304 `92,505`/`102,777` | `/` `135,528` · `/healthz` `137,553` · CSS `112,965`/`118,954` |
| **`yaza new --minimal-api`** (`direct_per_core`) | `373.4 KB` · `14.7 ms` | `12.34 MB` | `/healthz` `90,353` (`81 µs`) · `/` `91,413` · `/api/v1/items` `68,424` | `/healthz` `126,529` · `/` `120,127` · `/api/v1/items` `129,924` |
| **`yaza new --fullstack`** (`async_edge_triggered` + live SQL) | `544.8 KB` · `53.8 ms` | `33.67 MB` (`45.38 MB` w/ DB) | `/` SSR+SQL `26,325` (`295 µs`) · `/healthz` `69,321` · CSS `64,265`/`66,774` | `/` SSR+SQL `28,112` (`1,128 µs`) · `/healthz` `96,882` · CSS `91,792`/`74,691` |

*3-Way Arena-SSR (`bench-fullstack-ssr.mjs`, Node.js load client, `c=8`, clean re-check):*
- **Full SSR HTML (16 escaped rows, clean idle run):** YAZA `34,221 req/s` (`p50 131 µs` / `p95 301 µs`, down from `325 µs`; `6.42 MB` RSS, `335.3 KB` bin) vs Go `1.27.3` `42,463 req/s` (`p50 155 µs` / `p95 398 µs`, `22.58 MB` RSS, `12.47 MB` bin) vs Node.js `v26` `39,475 req/s` (`p50 176 µs` / `p95 357 µs`, `73.59 MB` RSS). *(YAZA had lower p50/p95 latency, while Go achieved higher total RPS in this Node.js client run where Full SSR is workload #1 on a cold ramp.)*
- **Hypermedia Fragment:** YAZA `74,640 req/s` (`77 µs` / `164 µs`) vs Go `39,378` (`167 µs`) vs Node `38,988` (`164 µs`).
- **JSON API (16 items):** YAZA `82,077 req/s` (`70 µs` / `145 µs`) vs Go `75,420` (`98 µs`) vs Node `78,997` (`77 µs`).
- **Static CSS (`200` / `304`):** YAZA `68,767` / `84,731` vs Go `64,300` / `85,323` vs Node `65,878` / `83,095`.
- *Cross-verified Go loadgen (`50,000` reqs, `0` failed, default config, `yaza new --minimal-api /healthz`):* `67,104 req/s` at `c=8` (`p50 110.6 µs`, `p95 194.8 µs`), `80,148 req/s` at `c=32` (`p50 316.3 µs`, `p95 798.9 µs`, `6.31 MiB` RSS; macOS `ab` figure removed because `ab` reported `48` failed events). Separate `templates/results.json` rows above use `direct_per_core`.
- *Preserved `06 Dec 2026` third-party web framework comparison (NOT re-run on `26 Dec 2026`; see [v1.4.0 report](docs/benchmarks/v1.4.0-2026-12-06.md)):* Rust Axum `0.8.9` (`169,029` `/healthz`, `126,399` JSON, `145,352` SSR, `4.78 MiB` RSS), Go Gin `1.12.0` (`104,260` / `39,074` / `32,466`, `20.81 MiB`), Fastify `5` (`58,437` / `70,352` / `43,798`, `70.88 MiB`), Express `5` (`45,276` / `49,152` / `33,184`, `68.61 MiB`), FastAPI (`3,409` / `3,220` / `2,963`, `39.17 MiB`), Laravel `13.11` (`830` / `579` / `809`, `247.92 MiB`).

### 6. Core Codegen, 5M Binary Search, Arena & Sanitizers (`26 Dec 2026`)

| Core Workload (median ms, lower is faster) | C `-O2` | Go `1.27.3` | YAZA `1.6.2` | Rust `1.99.1` | Nim `2.2.12` |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **Mean of 7 workload medians** | `3.684` | `4.621` | `5.134` | `5.746`* | `6.212` |
| **Mean of 6 medians (excl. Print)** | `3.714` | `4.819` | `5.036` | **`3.399`** | `6.407` |
| Hello World / Sum 10M / Fib 34 | `1.150` / `1.040` / `8.930` | `1.602` / `3.882` / `14.255` | `2.264` / `2.059` / `14.381` | `1.198` / `1.216` / `9.006` | `1.123` / `4.472` / `24.385` |
| Print 50k lines / Primes 100k / Format 250k / List 64 | `3.503` / `2.730` / `7.254` / `1.182` | `3.430` / `3.146` / `3.902` / `2.129` | `5.726` / `3.870` / `4.874` / `2.766` | `19.828`* / `2.828` / `4.963` / `1.185` | `5.046` / `3.155` / `3.796` / `1.510` |

*\*Rust's unbuffered `Print 50,000 lines` (`19.828 ms`) skews its 7-workload arithmetic mean; excluding Print, Rust (`3.399 ms`) is **1.48× faster** than YAZA (`5.036 ms`).*

- **5M Binary Search (65,536 sorted ints, median ms):** Rust `slice::binary_search` `54.851` · YAZA `ListView` `92.195` · C noinline `99.990` · Rust `lower_bound` `115.452` · Nim `155.133` · YAZA `List[Number]` `317.268` · Go `338.686`.
- **200,000-Scope Soak (`checksum = 6557317544`):** Go `7.11 ms` (`4.62 MB`) · Nim `7.51 ms` (`1.44 MB`) · Rust `10.10 ms` (`1.58 MB`) · C `13.65 ms` (`1.39 MB`) · YAZA `18.88 ms` (`5.95 MB` RSS, `316.2 KB` bin) · Node.js `44.72 ms` (`53.05 MB`) · Python `66.45 ms` (`8.25 MB`).
- **1M C Runtime Arena Loop (3 runs median):** `26.395 ms` (`37.89M ops/s`, `26.39 ns/scope`, `1.438 MiB` RSS). All **11/11** runtime/TSan/ASan/VFS/borrow/JWT gates passed (`0` TSan races).

### 7. YazaBase 1.6.2 (Paired vs SQLite 3.51.0 & PostgreSQL 18.6, `26 Dec 2026`)

| Warm Paired Query (`10,000` rows, `p50` ms) | YazaBase `1.6.2` | SQLite `3.51.0` | PostgreSQL `18.6` | vs SQLite | vs PG 18 |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `pk_lookup` | `0.018` | `0.007` | `0.027` | `2.6×` slower | `0.7×` faster |
| `full_scan_sum` | `0.076` | `0.095` | `0.228` | `0.8×` faster | `0.3×` faster |
| `filtered_count` | `0.050` | `0.031` | `0.251` | `1.6×` slower | `0.2×` faster |
| `filtered_count_upper` | `0.047` | `0.051` | `0.248` | `0.9×` faster | `0.2×` faster |
| `filtered_count_exclusive_upper` | `0.049` | `0.050` | `0.252` | `1.0×` (tie) | `0.2×` faster |
| `narrow_range_inclusive` | `0.026` | `0.006` | `0.033` | `4.3×` slower | `0.8×` faster |
| `narrow_range_exclusive` | `0.024` | `0.008` | `0.033` | `3.0×` slower | `0.7×` faster |

*Cold CLI launches (`yaza db sql` vs `sqlite3` vs `psql`): YazaBase `6.674–7.936 ms`, SQLite `2.595–3.061 ms`, PostgreSQL `psql` `6.220–6.880 ms`. Warm client paths differ: YazaBase uses framed Base64 `yazabase-cli session` IPC, SQLite uses in-process Python `sqlite3`, and PostgreSQL uses `libpq` over Unix socket (`fsync=off` tempdb).*

- **In-process Embedded & Tier 1–3 (`26 Dec 2026`, `-O2`):**
  - Warm persistent point `SELECT`: **`4.070 µs`** median (`3.910–4.350 µs`, `page_read = 0`).
  - `500` standalone durable `INSERT`: `1.468 s` (`p50 2.931 ms`); `500` batched `INSERT` (`10×50`): `34.39 ms` (`p50 3.009 ms`); `1,000` PK `SELECT`: `43.18 ms` (`p50 64 µs`); Peak RSS `20.59 MiB`. *(Note: `500 single INSERT` performs 500 individual durable `commit`/`fsync` calls — 1 per row — whereas `500 UPDATE` `3.13 ms` and `500 DELETE` `2.36 ms` below execute as single-statement bulk transactions with 1 `fsync`.)*
  - *Fase 0 YazaBase hardening (`26 Dec 2026`):* L1d-resident `T12` exact non-linear YDBv1 checksum improved 16 KiB page checksumming from `577.9 MiB/s` to `920.0 MiB/s` (`1.59×`, 10k-case bit-identical); `yazabase serve` 10,000-request mixed-workload RSS soak (5,000 unique cold `SELECT`s + 2,500 `INSERT` + 1,500 `UPDATE` + 1,000 `DELETE` + 100 syntax errors) completed in `9.33 s` at `41.33 → 45.17 MiB` RSS (`0` crashes, down from OOM at `2,570 MiB`).
  - *Microservice Fase 0 re-check (`MS_WORKERS=64`, parameterized `$1` SQL):* Quote `c=32` **`123,724 req/s`** (`228/716 µs`), Quote `c=8` **`100,040 req/s`** (`73 µs`), Order `c=8` **`94,038 req/s`** (`78 µs`), Healthz `c=8` `101,732 req/s` (`73 µs`), Embedded DB Lookup `c=8` `66,593 req/s` (`108 µs` — Nim/Rust/Node/Go still lead embedded DB lookup due to the single global `db_lock` session mutex).
  - `10,000`-row populate `118.04 ms`; `COUNT(*)` `48.2 µs`, `SUM(val)` `58.8 µs`, `MIN`/`MAX` `61.8–62.3 µs`, Range `49.7 µs`; `500`-row single-transaction batch `INSERT` (1 `fsync`) `10.39 ms` *(distinct from `10×50` durable batched `INSERT` `34.39 ms` with 10 `fsync`s above)*, `UPDATE` `3.13 ms`, `DELETE` `2.36 ms`; `YDE1` `16 KiB` write `0.403 ms/page`, read `0.353 ms/page`; FNV-1a shard `68.2 ns/lookup`.
  - Group commit (`100` tx / `50` fsyncs) `281.75 ms`; Vector Search (`200` × 16-dim, 20 queries): Flat `4.412 ms` vs HNSW `6.658 ms` (Flat is faster at small `N=200`, top-1 match exact); FTS BM25 `6.68 µs/q`; JSONB `YJB1` encode `6.00 µs`, `->>` `1.68 µs`, `@>` `2.39 µs`, expr index `52.3 µs/lookup`.

### 8. Data Science (`std/data/*`), YBIF, Mobile C ABI & `libyaza_core` (`26 Dec 2026`)

- **Data Science vs pure Python `3.9.6` `stdlib` (NOT NumPy/SciPy C):** Welford 1M `14.56 ms` vs `332.60 ms` (`22.8×`); OLS 1M `9.67 ms` vs `159.10 ms` (`16.5×`); Z-Score+EWMA+Dot 100K `5.77 ms` vs `15.61 ms` (`2.7×`); KDE 320K `20.51 ms` vs `23.14 ms` (`1.13×`); 5K DataFrame ETL `4.15 ms` vs `7.94 ms` (`1.91×`); Peak RSS `18.28 MiB` vs `31.33 MB`. **86/86 SciPy golden cross-validation PASS** (`max_rel_err = 2.10e-15` on `qnorm`).
- **YBIF vs JSON (3-run median):** Direct C `20,000 × 16-row`: `5.878 ms` (`896 B`) vs `10.115 ms` (`1,188 B`, `1.72×`, `24.6%` smaller). Pure-YAZA scalar `20,000` ops: `4.411 ms` (`49 B`) vs `9.540 ms` (`72 B`, `2.16×`, `31.9%` smaller). Pure-YAZA 16-row SQL batch `2,000` ops: `5.817 ms` vs JSON `2.522 ms` (slower — use direct C encoder).
- **Mobile C ABI (`yaza_mobile_v1.h`):** `create+destroy` `1.94M ops/s` (`0.416 µs`), `1 B` dispatch `1.78M ops/s` (`0.541 µs`), `1 KiB` snapshot `1.01M ops/s` (`0.917 µs`), `32 KiB` snapshot `65.2K ops/s` (`14.958 µs`), Peak RSS `2.609 MiB`.
- **`libyaza_core` FFI (`26 Dec 2026`):** Node N-API `YazaRateLimiter` `3,300,099 ops/s`, `jwtVerifyHs256` `1,254,788 ops/s`; PHP FFI `YazaRateLimiter` `4,380,145 ops/s`. All 6/6 backend-core validation suites pass.

### 9. Fase 0–5 Hardening & Kernel Core Benchmarks (`v1.6.2`, `26 Dec 2026`)

Measured on Apple M5 (`darwin arm64`, `-O2`).

| Phase | Highlight / Workload | Measured Result | Notes / Trade-offs |
| :--- | :--- | :--- | :--- |
| **Fase 0** | `T12` exact YDBv1 checksum · `yazabase serve` 10k mixed RSS · Go loadgen `/healthz` | `577.9 → 920.0 MiB/s` · `41.33 → 45.17 MiB` · `67,104` (`c=8`) / `80,148` (`c=32`) req/s (`0` failed) | `fflush(stdout)` on fail/exit; stateless HTTP `BEGIN`/`START`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`/`RELEASE` rejected with `400` inside `arena_scope` |
| **Fase 1** | Elastic worker pool (`spawn+await` 20k) · Typed buffers (`Float64Buf`/`Int64Buf`) | `84.6 ms` (`7.95×` faster) · `128×128` MatMul `1.11–1.15 ms` · 5M `Int64Buf` search `150.1 ms` | Dynamic `std/ffi`; OS thread pool (no M:N green threads yet) |
| **Fase 2A** | Lifted SQL limits · SQL engine additions | `70k` JOIN · `2k` INSERT · `WITH RECURSIVE`, Window Functions, FK `CASCADE`/`SET NULL`, MatViews, `ANALYZE`/`EXPLAIN ANALYZE`, slow query log | Focused & fuzz suites PASS |
| **Fase 2B** | `libyazabase_inproc` point SELECT (10k) · Microservice DB Lookup (`c=8`) · HA daemon | **`7.42 µs/op`** (RSS `69.92 → 69.94 MiB`, 4 C threads ASan+UBSan PASS) · **`66,593 → 90,384 req/s`** (`83 µs`, #1 vs Nim `74,068`, Rust `69,257`, Node `67,881`, Go `66,336`) | Trade-off: Microservice Peak RSS `7.88 → 26.12 MiB`; turnkey WAL replication + encrypted archive + Raft-term failover |
| **Fase 3** | OpenSSL TLS 1.3 · Protocols & OTel · **In-process SQLite 3 C-FFI (`v3.53.1`)** | `100` handshakes `120.27 ms` (`1.203 ms/hs`, `831.4 hs/s`), `1k × 1 KiB` RT `39.57 µs/op`, `12.5 MiB` `64 KiB` stream **`2,146.3 MiB/s`** · SQLite **`2.79–3.35 µs/op`** (`3.47 µs/op` ASan+UBSan) | `~1,680×–2,016×` faster than old CLI spawn; 4 MiB streaming multipart upload, Protobuf v3, HTTP/2, gRPC, WebSocket, OTel W3C/OTLP, NATS/Kafka/AMQP/MySQL/ClickHouse/Elasticsearch |
| **Fase 4** | CRC-32 slicing-by-8 · pure-YAZA LZ4 · reusable CSR Dijkstra · F32 MatMul · Soft-RT | CRC-32 **`2,929.1 MiB/s`** (`18.0×`) · LZ4 **`255.0`** (`528 B`) / **`1,140.7 MiB/s`** (`64 KiB` JSON) · Dijkstra **`2.12 µs/run`** (`287×`) · AMX `512²`/`1024²` **`1,127.9` / `1,367.0 GFLOPS`** · Metal 16×16 **`104.1` / `176.2 GFLOPS`** · 1 kHz loop `p50=59 µs`, `max=81 µs`, `0` overruns | Live PTY Serial + Modbus RTU & MQTT v3.1.1 PASS; C-ABI wrappers (`onnx_rt`, `tesseract`, `llama`, `opcua`, `zenoh`) tested against **mock `.dylib`s** (`live_allocs=0`) |
| **Fase 5** | DX tooling · Cross-compile · Fuzzing · Power-Loss WAL · **PHP-FPM 8.5.6+OPcache (16w)** · 30s soak | `100k` ASan+UBSan fuzz (`0` crashes) · Power-Loss A/B/C PASS (`SIGKILL 81→82`, torn frontier repaired `20→21`, bit-rot rejected fail-closed) · **YAZA `102,538 / 127,487 req/s` (`9.05 MiB`) vs PHP-FPM `18,544 / 19,367 req/s` (`48.0 MiB`)** at `c=8 / c=32` (`0` failed) · Mode-5 flood `69,292` pairs (`138,584` reqs, `0` err/crash, RSS `27.94→31.72 MiB`) · 30s mixed soak (`ok=17,622`, `err_expected=8,808`, `err_unexpected=0`, `abrupt=4,404`, `ins=4,406`, `COUNT=4,456`, RSS `27.94 → 53.14 → 40.55 → 42.45 MiB`) | `build --debug` (DWARF+LLDB), `--coverage` (`llvm-cov`), `fmt`, `lint`, `pkg` (`yaza.lock`), `lsp`, 4-target cross-compile (`linux-gnu x64/arm64`, `linux-musl x64`, `windows-gnu x64`); Dockerfiles not built locally (Docker Desktop offline) |
| **Kernel Core** | `--freestanding` · `--target-triple` · `--emit-obj` · `-mno-red-zone` · `-mgeneral-regs-only` · bare-metal primitives | `x86_64-unknown-none-elf` & `aarch64-unknown-none-elf` ELF relocatable: **`0` undef syms**, **`0` XMM/MMX/FP/NEON**, **`0` red-zone** · Live Apple M5 zero-runtime execution (`-O2` + ASan/UBSan): `GdtDesc` `10 B`/`off=2`/`align=1`, `MixedC` `24 B`, `CacheAligned` stack `addr % 64 == 0`, volatile MMIO, ARM64 `asm`, static buffer, 4-thread atomic spinlock **`100,000`** | Optional `start:` in freestanding mode; `@repr(C)`/`@packed`/`@align`/`@section`/`@no_mangle`/`@export`/`@used`/`@naked`, `static [const]`, `volatile_*`, `atomic_*`, `asm_*`, `size_of`/`align_of`/`offset_of`, `std/core/baremetal.yz`; 6/6 negative diagnostics PASS; not yet booted in QEMU/real hardware OS |

---

## Current Limitations & Trade-offs

- **Experimental ecosystem maturity:** YAZA is younger than Rust, Go, Node.js, or Python, with a much smaller third-party package ecosystem, IDE tooling surface, and battle-testing base. No independent third-party security audit has been completed yet.
- **Concurrency & RSS trade-offs:** `v1.6.2` uses an elastic OS worker pool rather than M:N green threads / a work-stealing scheduler. Enabling the lock-free readonly reader pool lifts Microservice Embedded DB Lookup to `90,384 req/s` (`c=8`) at the cost of higher Peak RSS (`26.12 MiB` vs `7.88 MiB`).
- **Where peer runtimes are faster:** On the 200k-scope soak, Go (`7.11 ms`), Nim (`7.51 ms`), Rust (`10.10 ms`), and C (`13.65 ms`) beat YAZA (`18.88 ms`). Rust also produces smaller binaries and RSS (`3.31 MiB` vs `7.86 MiB` baseline microservice) and wins `slice::binary_search` (`54.85 ms` vs `92.20 ms` `ListView`) and most individual Core tasks except unbuffered printing.
- **YazaBase trade-offs:** In-process SQLite `3.51.0` is faster on PK lookups, filtered `COUNT`, narrow ranges, and cold CLI startup. HNSW vector indexing (`6.66 ms`) is slower than exact flat scan (`4.41 ms`) at small `N=200`. Stateless HTTP `/api/v1/sql` intentionally rejects session transaction control (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`) with `400`; use `/api/v1/sql/group-commit` or stateful `pgwire` (`yazabase pg-serve`).
- **Pure-YAZA compute overhead:** Pure-YAZA MatMul (`~0.08–0.09 GFLOPS`) should always dispatch to `std/ai/accel` (AMX/Metal/C11) with typed buffers (`Float32Buf`/`Float64Buf`).
- **Mocked / unverified platform paths:** C-ABI AI/IIoT/robotics wrappers (`onnx_rt`, `tesseract`, `llama`, `opcua`, `zenoh`) were verified against mock `.dylib`s (`fase4_cabi_mock_libs.c`), not upstream Homebrew libraries. The dynamic CUDA/cuBLAS loader and Linux kernel IO paths (SocketCAN/I2C/SPI/GPIO/`SCHED_FIFO`) were compile-checked on macOS only (no physical NVIDIA GPU or Linux host). Dockerfiles were not built locally because Docker Desktop was offline. Outbound HTTPS TLS (`std/http`) still requires `libcurl` on macOS/Linux (Windows reports that transport unavailable); server/mTLS sockets in Fase 3 use OpenSSL.
- **Benchmark scope:** Data Science comparisons test against pure Python `stdlib`, not NumPy/SciPy C extensions. All throughput figures are single-machine loopback measurements on Apple M5.

---

## Security & Verification

YAZA `v1.6.2` passes **11/11 runtime safety gates**, adversarial fuzzing, multi-line SAST, and fullstack DAST (`scripts/validate-security-adversarial.sh` + `scripts/validate-runtime-v1-sanitizers.sh`):

1. **ThreadSanitizer (`TSan`):** 200,000 concurrent request scopes across 8 workers completed with **0 data races**.
2. **AddressSanitizer (`ASan+UBSan`):** Arena-reset poisoning traps dangling references; all new AI/Robotics/All-Industry/Data Science smokes pass in `debug`, `-O2`, and `ASan+UBSan`.
3. **Compile-Time Ownership & Borrow Checker:** Rejects use-after-move, overlapping mutable borrows, and cross-thread escapes at compile time.
4. **AppSec Controls (`std/`):** SSRF socket guard, CIDR `trusted_proxies`, 64-shard LRU rate limiter, safe CORS builder, explicit JWT alg pinning, HMAC webhook replay checks, and `SCRAM-SHA-256` + RBAC.
5. **Non-Reparse VFS Confinement (`yazabase_vfs_v1`):** `O_NOFOLLOW` blocks traversal (`../`), null bytes, and symlink escapes outside the DB root.
6. **Adversarial Fuzzing & DAST:** 1,984 SQL/PG Wire fuzz cases (`--release` + `ASan/UBSan`), `YZA-SEC-004` SQLi audit checks, and live HTTP DAST probes (SQLi, stored XSS, CSRF 403, 429 throttling, traversal, CL+TE smuggling).

---

## Editor Support

- **Visual Studio Code:** Install the official extension from the [VS Code Marketplace](https://marketplace.visualstudio.com/) or [Open VSX](https://open-vsx.org/) (`yaza-project-studios.yaza-language`), providing syntax highlighting, snippets, and diagnostic integration.
- **Tree-sitter & LSP:** Native grammar definitions located in `editors/`.

---

## Contributing, Security & License

- **Contributing Guide:** [CONTRIBUTING.md](CONTRIBUTING.md)
- **Security Policy:** [SECURITY.md](SECURITY.md)
- **License:** [Apache License 2.0](LICENSE) — free for commercial and non-commercial use.
