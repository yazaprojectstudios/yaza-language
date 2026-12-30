# Changelog

All notable changes to the **YAZA Programming Language**, **YazaBase SQL Engine**, **Fullstack Arena-SSR MVC**, and **Mobile Native Engine** are documented in this file.

---

## [v1.6.4] — 2026-12-30

### Ergonomics & Stdlib
- **`process(cmd, List[Text])`:** `process(...)` now accepts both `TextList` and `List[Text]` directly (including inline list literals like `process("/bin/rm", ["-f", tmp])`), backed by `yaza_rt_v1_process_list` (`runtime/src/yaza_runtime_v1.c`, `compiler/core_yir.yz`, `compiler/core_llvm.yz`).
- **`+=` Append Operator:** added `+=` tokenization (`compiler/core_lexer.yz`), HIR parsing (`append_assign`), and YIR expansion for `List[T]` / `TextList` (supporting list literals, nested collection-`if`, and list variables) as well as scalar `Number`/`Text`/`Float64` compound addition.
- **Collection-`if` in List Literals:** added unambiguous `if cond: item` and `if cond: [item1, item2]` support inside `[ ... ]` list literals (`compiler/core_hir.yz`, `compiler/core_yir.yz`, `compiler/core_llvm.yz`), working in `let`/`var`/`set`, `+=`, `process(...)`, and struct fields like `HttpRequest(headers = [...])`.
- **`std/http_client.yz` Structured Request API:** added `HttpClientHeader`, `HttpClientRequest`, `http_client_format_headers`, `http_request_bytes`, and `http_request_bytes_policy` on top of the native `Bytes` HTTP client (so R2 uploads, OAuth, and external API calls no longer need `/usr/bin/curl` or `/tmp`).
- Added regression test `tests/audit/ergonomics_v164_smoke.yz` (verified in `-O2` and `ASan+UBSan`).

### Tooling
- Updated `editors/vscode-yaza/package.json` (`1.6.4`) and `editors/vscode-yaza/README.md` (concise description, updated install docs, and `30000` default timeout).

---

## [Unreleased]

### Explicit-Width Types, Entity Attributes & Table-Inferred `db_insert`
- **Explicit-width type names (`compiler/core_hir.yz`):** `Byte`, `U8`, `U16`, `U32`, `U64`, `USize`, `I8`, `I16`, `I64`, `Int64`, `F32`, `F64`, and `Float` now parse in every type position and canonicalize to `Number` / `Int32` / `Float64`, including inside `Option[...]`, `List[...]`, `ListView[...]`, and `Result[...]`. Reserved-name checks reject shapes and variants with those names.
- **Shape and field attributes (`compiler/core_lexer.yz`, `compiler/core_hir.yz`):** The lexer accepts `@`; the parser reads `@table("name")` before a `shape` and `@pk`, `@unique`, `@index`, `@max(N)`, `@default(value)` on fields. Metadata is stored on `HirShape.table_name` and on `HirField`. Unknown or misplaced attributes stop compilation with a diagnostic.
- **`db_insert(conn, row)` intrinsic (`compiler/core_yir.yz`, `std/db/yazabase.yz`):** Builds the `INSERT INTO <@table> (columns) VALUES (?, ...)` statement from the row shape, binds each field as a typed parameter, and rejects shapes without `@table`. Added `yazabase_db_option_text_param` / `yazabase_db_option_number_param` so `Option[Text]` and `Option[Number]` columns bind as `null` or a typed value.
- **Variant/enum columns:** a `variant` with no payload fields maps to a `TEXT` column. `db_create_table` emits it, `db_insert`/`db_update` write the case name through `variant_tag` and `yazabase_db_variant_param`, and `db_query_one`/`from_row` parse it back with a generated `__yaza_variant_from_text_<Name>` helper. The helper is generated only for variants that a shape field uses, and payload-carrying variants are rejected with `a variant needs no payload to be a TEXT column`.
- **`enum` alias (`compiler/core_hir.yz`):** a declaration can start with `enum` instead of `variant`. `enum Name:` parses into the same `HirVariant`, so `Name::Case`, `match`, variant columns, and `db_insert` work unchanged. A malformed header reports `malformed enum declaration`. `examples/type-system-enum-payload.yz` proves the alias for payload cases: an `enum` and a `variant` with the same empty, payload and shape-payload cases build and `match` to the same results.
- **Nullable `Option[T]` columns:** `from_row` and `db_query_one` map a SQL `NULL` cell to `none` and any other cell to `some(...)` for `Option[Text]`, `Option[Number]`, `Option[Int32]`, `Option[Float64]`, `Option[Boolean]`, and `Option[<payload-free variant>]`. The compiler generates one `__yaza_option_<type>_from_cell` helper per payload type that a shape field uses, and an unsupported payload stops compilation with `from_row[Shape] does not support field 'x' of type 'Option[Bytes]'`.
- **`@table` in imported modules (`compiler/core_hir.yz`):** an imported module may now start a shape with `@table("...")`; before this, the module check stopped with `imported modules may contain function and type declarations only`. Fixture: `type-system-entity-module-smoke.yz` with `examples/modules/type_system_entity_module.yz`.
- **`@max` on in-memory writes and `Option[Text]`:** `set row.field = value` now checks the bound for a `Text` field and for the `some(...)` payload of an `Option[Text]` field, and `db_insert`/`db_update` check an `Option[Text]` column through `yazabase_db_option_text_param_max`. The compiler generates one `__yaza_text_max_<n>` helper per bound, so the check needs no new runtime builtin. Fixtures: `type-system-field-set-max-fail.yz`, `type-system-option-set-max-fail.yz`, `type-system-option-max-fail.yz`.
- **DDL from attributes (`db_create_table[Shape](conn)`):** `@table`, `@pk`, `@unique`, `@index`, `@default`, and `@max` now shape `CREATE TABLE` plus its indexes. The YazaBase engine has no `VARCHAR`, so `@max(n)` is enforced by `db_insert` (`yazabase_db_text_param_max`).
- **Bounded-width range enforcement:** `U8`, `U16`, `U32`, `I8`, `I16`, and `F32` now carry real ranges. Typed `let`/`var` bindings, shape constructor arguments, `set` assignments to a bounded variable, arguments to bounded function parameters, and `set row.field = value` writes to a bounded shape field insert runtime checks (`u8_range_check` and friends) that stop the program with e.g. `U8 value out of range`. `F32` also accepts plain `Number` values, so `let f: F32 = 5` works.
- **Int32 literals (`compiler/core_yir.yz`):** an integer literal that targets an `I32` binding, shape field, function parameter, `set` target, or `some(...)` payload lowers directly through `int32_from_number`, so `let level: I32 = 42` works without a manual conversion. A literal outside -2147483648 to 2147483647 stops compilation with `Int32 literal 2147483648 is outside the range -2147483648 to 2147483647`.
- **Shape-driven writes:** `db_update(conn, row)` and `db_delete[Shape](conn, pk)` join `db_insert` and `db_create_table`. All four read the table name, columns, and primary key from the shape; no `INSERT INTO` is written at the call site.
- **Bind parameter fixes (`std/db/yazabase.yz`, `compiler/core_yir.yz`):** empty `Option[Text]`/`Option[Number]` now send `null:text`/`null:bigint` (YazaBase rejects a bare `null`), and `Int32` fields bind as `integer:` instead of `bigint:` so `INTEGER` columns accept them.
- **Boolean bind prefix fix (`std/db/yazabase.yz`):** `yazabase_db_bool_param` now emits `boolean:true` / `boolean:false`, the prefix YazaBase accepts, so `Boolean` columns bind correctly.
- **Query builder (`std/db/query.yz`, `compiler/core_yir.yz`):** `db_from[Shape]()` reads the table name and column list from the shape, `q_where_eq_text` / `q_where_eq_number` / `q_where_eq_bool` / `q_where_gt` / `q_where_lt` / `q_where_like` / `q_order_by` / `q_limit` build a `DbQuery` value, and `db_exec_query[Shape](conn, q)` binds the values as typed parameters and maps rows with `from_row[Shape]`. Column and ORDER BY text accept plain identifiers only, so a value cannot change the query shape. Fixture: `examples/type-system-query-builder.yz`.
- **Validation (`scripts/validate-type-system-entities.sh`, `examples/type-system-entities-smoke.yz`, `examples/type-system-entities-db-smoke.yz`):** Builds and runs a typed entity smoke, a real YazaBase round-trip (`CREATE TABLE` → `db_insert(conn, row)` → `db_query_one`), and two negative fixtures. Compiler smoke, frontend sugar, Core 2, runtime ASan/UBSan/TSan, and YazaBase sanitizer suites pass.

---

## [v1.6.3] — 2026-12-29

### HTTP/HTTPS Client POST Body Aliasing Fix
- **Fixed empty `POST`/`PUT`/`PATCH` body in `http_client_request_ex`, `http_client_request_policy`, `http_client_request`, and `http_client_post_json` (`compiler/core_llvm.yz`, `runtime/src/yaza_transport_curl_v1.inc`):** Previously, both `body` and `out_wire` shared the single `%yaza.scratch.Bytes` stack slot, so `out_wire->data = NULL; out_wire->length = 0;` wiped the request body before `CURLOPT_POSTFIELDS` was set. Both layers are now fixed: `yaza_net_v1_http_client_request` and `yaza_net_v1_https_request` snapshot `body->data`/`body->length` before clearing `out_wire`, and `core_llvm.yz` emits a separate `%yaza.scratch.Bytes.in` entry-block `alloca` for the request body argument.
- **Regression test (`tests/audit/http_client_post_body_smoke.yz`):** Verifies full `application/x-www-form-urlencoded` POST body delivery and exact LLVM IR separation (`%yaza.scratch.Bytes.in` vs `%yaza.scratch.Bytes`) for `rt_http_client_request` and `https_request`.

---

## [v1.6.2] — 2026-12-26

### AI/Robotics/All-Industry Stdlib Suite, Fase 0–5 Hardening & Freestanding Kernel Core
- **41 New Stdlib Modules, `std/ai/accel` & Bitwise Intrinsics:** Added 14 AI/Media modules (`std/image`, `std/audio`, `std/ai/*`), 9 Robotics/HW modules (`std/robotics/*`, `std/hw/*`), and 18 All-Industry modules (`std/crypto/cipher`, `std/blockchain/merkle`, `std/data/structures`, `std/finance/{decimal,quant}`, `std/geo/gis`, `std/compress`, `std/science/{bio,quantum,signal}`, `std/iot/protocol`, `std/distributed/consensus`, `std/net/protocol`, `std/sim/physics`, `std/formats/document`, `std/time/calendar`, `std/ai/agent`). Added `std/ai/accel` (Metal GPU, Accelerate AMX, tiled C11, and dynamic CUDA/cuBLAS loader) plus 6 UB-safe inline LLVM bitwise builtins (`bit_and`, `bit_or`, `bit_xor`, `bit_shl`, `bit_shr`, `bit_rotl32`). Pure-YAZA ChaCha20-Poly1305 AEAD reached `~408.6 MiB/s` (`0.239 ms` on 50× 1 KiB enc+dec, RFC 8439 §2.8.2 verified).
- **Fase 0–1 Runtime & Concurrency Hardening:** Added `fflush(stdout)` on fail/exit paths, L1d-resident `T12` exact non-linear YDBv1 checksum (`577.9 → 920.0 MiB/s`), elastic task worker pool (`spawn+await` 20k `84.6 ms`, `7.95×` faster), dynamic C-FFI (`runtime/src/yaza_ffi_v1.inc`, `std/ffi.yz`), and typed contiguous buffers (`Float64Buf`/`Float32Buf`/`Int64Buf` in `std/data/buffer.yz`).
- **Fase 2A–2B YazaBase Storage, SQL & HA:** Lifted SQL limits (`70k` JOIN, `2k` INSERT), added `WITH RECURSIVE`, Window Functions, FK `CASCADE`/`SET NULL`, Materialized Views, `ANALYZE`, `EXPLAIN ANALYZE`, and slow query logging. Added `libyazabase_inproc` (`7.42 µs/op` point SELECT, 4 C threads ASan+UBSan PASS), lock-free cloned readonly reader pool (Microservice Embedded DB HTTP Lookup `66,593 → 90,384 req/s` at `c=8`, Peak RSS `7.88 → 26.12 MiB`), turnkey HA WAL streaming replication with continuous encrypted archiving and Raft-term auto-failover daemon, and stateless HTTP transaction-control guard rejecting `BEGIN`/`START`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`/`RELEASE` on `/api/v1/sql` with `400 Bad Request` inside `arena_scope`.
- **Fase 3 Native Protocols, TLS & In-Process SQLite:** Added OpenSSL TLS 1.2/1.3 server and mTLS (`1.203 ms/hs`, `39.57 µs/op` 1 KiB RT, `2,146.3 MiB/s` 64 KiB stream), 4 MiB streaming multipart upload, Protobuf v3, HTTP/2, gRPC, WebSocket, OpenTelemetry W3C/OTLP, in-process SQLite 3 C-FFI (`2.79–3.35 µs/op`, `3.47 µs/op` ASan+UBSan), and NATS/Kafka/AMQP/MySQL/ClickHouse/Elasticsearch clients.
- **Fase 4 Hardware, Compression, Algorithms & C-ABI Bindings:** Added CRC-32 IEEE slicing-by-8 (`2,929.1 MiB/s`), pure-YAZA LZ4 (`255.0` / `1,140.7 MiB/s`), reusable CSR Dijkstra (`2.12 µs/run`), F32 MatMul (AMX `1,127.9` / `1,367.0 GFLOPS`; Metal 16×16 `104.1` / `176.2 GFLOPS`), POSIX serial + Modbus RTU + MQTT v3.1.1 + 1 kHz soft-RT loop (`p50=59 µs`, `max=81 µs`, `0` overruns), and C-ABI wrappers (`onnx_rt`, `tesseract`, `llama`, `opcua`, `zenoh`) verified against mock `.dylib`s.
- **Fase 5 DX, Packaging, Fuzzing & Recovery Gates:** Added `build --debug` (DWARF+LLDB), `--coverage`, `yaza fmt`, `yaza lint`, `yaza pkg` (SHA-256 `yaza.lock`), `yaza lsp` (`tools/yaza-lsp.mjs`), `Dockerfile` / `Dockerfile.alpine-musl`, `.github/workflows/ci-quality-fuzz.yml` (`100k` ASan+UBSan fuzz iterations, `0` crashes), power-loss WAL recovery gate (`scripts/validate-powerloss-crash.sh` Tests A/B/C PASS), real PHP-FPM 8.5.6+OPcache vs YAZA (`102,538 / 127,487 req/s` @ `9.05 MiB` vs `18,544 / 19,367 req/s` @ `48.0 MiB`), Mode-5 flood (`138,584` reqs, `0` err), and 30s continuous mixed soak (`ok=17,622`, `ins=4,406`, `COUNT(*)=4,456`, flat RSS).
- **Freestanding / Bare-Metal Kernel Core:** Added `--freestanding`, `--target-triple`, `--emit-obj`, `-mno-red-zone`, `-mgeneral-regs-only`, `-mcmodel=<m>`, `-T`, optional `start:` in freestanding mode, `@repr(C)`/`@packed`/`@align`/`@section`/`@no_mangle`/`@export`/`@used`/`@naked`, `static [const]`, `size_of`/`align_of`/`offset_of`, `addr_of_ref`/`addr_of_static`, `volatile_*`, `ptr_*`, `mem_zero`/`mem_copy`, `atomic_*`, `compiler_fence`, `asm_*`, `bit_not`/`bit_sar`/`cpu_trap`, `std/core/baremetal.yz`, and `scripts/validate-freestanding-kernel.sh` (4/4 PASS across `x86_64-unknown-none-elf`, `aarch64-unknown-none-elf`, live Apple M5 zero-runtime exec, and 6/6 negative diagnostics).

---

## [v1.4.0] — 2026-12-06

### `direct_per_core` Reactor, Streaming `TextBuffer` / `view`, RFC-0013 Guardrails & Multi-Language `libyaza_core` Engine
- **Thread-per-Core Direct Reactor & Round-Robin Connection Distribution (`runtime/src/yaza_reactor_v1.inc`, `std/server.yz`):** Added lock-free `direct_per_core` execution (`yaza_reactor_v1_server_set_direct` / `YAZA_REACTOR_DIRECT=1`) where workers drive their own `kqueue`/`epoll` loop with partitioned `direct_free_stack`, inline request buffers, write-first socket replies, and cross-loop `accept_rr` / `accept_q` handoff so XNU/macOS `SO_REUSEPORT` spreads keep-alive sockets evenly across all cores.
- **Single-Pass C HTTP Parser, SWAR JSON/HTML Escapers & Zero-Join Wire Formatters (`runtime/src/yaza_runtime_v1.c`, `compiler/core_yir.yz`, `compiler/core_llvm.yz`, `std/http.yz`, `std/json.yz`, `std/html.yz`, `std/web/request.yz`, `std/web/response.yz`):** Replaced multi-pass `.yz` character loops with `rt_http_parse_meta`, `rt_http_wants_close`, 8-byte SWAR `rt_json_escape_fast` / `rt_html_escape_fast` / `rt_html_escape_strict`, and single-buffer `rt_http_format_wire` / `rt_web_format_wire` while preserving strict RFC 9112 request-smuggling, header-validation, and UTF-8 invariants.
- **Arena-Backed Streaming `TextBuffer` & Zero-Concat `view` Lowering (`compiler/core_hir.yz`, `std/text.yz`, `runtime/src/yaza_runtime_v1.c`):** Added `text_buf_new`, `text_buf_push`, `text_buf_push_num`, `text_buf_push_json`, `text_buf_push_html`, and O(1) zero-copy `text_buf_finish`, and rewrote `view` compilation (`core_expand_views` / `core_emit_view_markup_line`) to stream literals and escaped `{{ ... }}` interpolations directly into a pre-sized arena buffer (`163,647 RPS` `/healthz`, `163,052 RPS` 16-item JSON, `151,604 RPS` 16-row SSR HTML at `c=8`, `0` failed over `50,000` requests; `templates/minimal-api`: `166,114` `/healthz` and `179,124 RPS` `/api/v1/items`).
- **RFC-0013 `execution_mode` & Non-Blocking Guardrails (`std/config/api_config.yz`, `templates/{minimal-api,web}/yaza.toml`, `docs/rfcs/0013-per-endpoint-qos-bulkheads.md`):** Added per-profile `execution_mode` (`"worker_pool"` | `"direct_per_core"`), fail-closed validation rejecting `worker_pool` profiles or blocking SQL/external DBs (`postgresql`, `mysql`, `mssql`, `database.url`) under `event_loop = "direct_per_core"`, kept `async_edge_triggered` default for `--fullstack`/`--microservice`/`--api`, and switched stateless `--minimal-api` and `--web` templates to `direct_per_core`.
- **YAZA Backend Core Engine (`libyaza_core`) & Polyglot Native Bindings (`bindings/{node,php,python,go}`, `yaza build --shared`, `scripts/validate-backend-core.sh`):** Shipped C ABI `libyaza_core` in dual `accelerate` and `full` modes (Process-Shared SHM LRU Rate Limiter, cluster store hooks, HS256/RS256/ES256/EdDSA JWT, Argon2id, SSRF firewall, XSS escaping, YazaBase embedded SQL + `M|` typed JSON + Postgres/MySQL/SQLite/PDO/DB-API 2.0 adapters), `yaza build --shared` `.yz` compiled native modules, Node.js N-API (`3.39M ops/s` RateLimiter), PHP/Laravel FFI (`4.36M ops/s` RateLimiter + `preload.php`), Python `ctypes`, Go CGO, and Linux Docker ASan/Argon2/SHM CI verification.

---

## [v1.3.3] — 2026-12-05

### Native Batch List Literals (`10.65M scopes/s`), Expanded SQLi SAST, Parser Hardening & Live Fullstack DAST
- **Single-Allocation Batch List Literals (`compiler/core_yir.yz`, `compiler/core_llvm.yz`, `runtime/src/yaza_runtime_v1.c`, `runtime/include/yaza_runtime_v1.h`):** Kept `list_literal` (`<= 128` elements) inline in YIR, collected function/thunk-scoped `%yaza.litbuf.*` stack buffers evaluated after all child SSA values, and lowered directly to single-allocation `yaza_list_v1_create_from_buffer_typed` / `yaza_list_v1_try_create_from_buffer_typed` plus resolved TLS context borrows (`yaza_list_v1_end_resolved`), cutting the `200,000`-Scope Soak from `40.69 ms` (`4.92M scopes/s`) down to **`18.77 ms` (`10.65M scopes/s`)** at `5.95 MB` RSS (**2.44× faster than Node.js `v26.0.0`**) and fixing `fallible_list_try_get` scratch collection.
- **HTTP Header Whitespace Hardening (`std/http.yz`):** Tightened `http_parse_request_internal` to reject internal spaces and tabs inside header field names (`X Bad: 1`).
- **Expanded Multi-Line SQLi SAST (`compiler/llvm_cli.yz`):** Extended `YZA-SEC-004` in `yaza audit --security` across `pg_query`, `yazabase_*`, `mysql_query`, `mssql_query`, and `yaza_db_execute_*` with per-function cross-line variable taint tracking (`+` / `{...}` string concatenation & interpolation).
- **1,984-Case Adversarial Fuzzing & Live `--fullstack` DAST (`tests/audit/security_fuzz_corpus_smoke.yz`, `scripts/validate-security-adversarial.sh`):** Verified HTTP/1.1 smuggling (`CL+TE`, bare LF/CR, header whitespace, NUL bytes), Multipart SVG/HTML polyglots, XSS view helpers, static traversal, and PG Wire decoding under both `--release` and `ASan+UBSan`, plus a live multi-reactor `--fullstack` DAST probing SQLi auth bypass (`401`), stored SQLi/XSS payloads, CSRF (`403`), rate limit (`429`), raw traversal, and CL+TE smuggling.
- **Complete `v1.3.3` Re-Benchmarks:** Freshly re-executed the entire ecosystem benchmark suite on `YAZA LLVM 1.3.3` (`yazabase 1.3.3`).

---

## [v1.3.2] — 2026-12-05

### Fullstack MVC YazaBase Session Pool, Credential Ring Cache & Scoped Read Optimization
- **Persistent `yazabase session` Co-Process Pool (`runtime/src/yaza_yb_session_v1.inc`, `runtime/src/yaza_runtime_v1.c`, `std/db/yazabase.yz`):** Replaced per-request `yazabase` CLI subprocess spawning (`yazabase init` + `yazabase sql --csv-out`) with an 8-slot thread-safe persistent POSIX pipe session pool (`native_yb_session_query`, `native_yb_session_close`, `yazabase_close`) with clean `atexit` shutdown and automatic `YAZABASE_MODE=cli` / `YAZABASE_SESSION_POOL=0` fallback.
- **DB Credential Verification Ring Cache (`runtime/src/yaza_yb_session_v1.inc`, `std/db/yazabase.yz`):** Added a 16-slot thread-safe HMAC/SHA-256 verification ring cache (`native_yb_cred_cache_check` / `native_yb_cred_cache_put`) for `yazabase_verify_credentials` so repeated DB queries skip redundant ~19 MiB Argon2id KDF allocations while keeping full Argon2id verification intact on user `/login` authentication.
- **Zero-Leak Scoped `SELECT` Path (`compiler/yazabase_cli.yz`):** Added `--auto-init` support on `yazabase session`, fixed duplicate `END|KEEP` error terminators, and added `yaza_cli_db_session_try_scoped_read_v1` so repeat warmed `SELECT` statements run parsing, execution, and CSV/Base64 encoding inside a bounded `arena_scope 2097152` with zero outer session arena growth.
- **Fullstack Starter Template Shared Connection (`templates/fullstack/`):** Opened one shared `YazaBaseConnection` at startup in `src/main.yz` and threaded `Option[YazaBaseConnection]` cleanly through controllers, services, and repositories (`app_dispatch_request_with_context`, `*_conn`) while preserving legacy parameterless helpers for backwards compatibility.
- **Measured `v1.3.2` Template Impact (`05 Dec 2026`, `darwin arm64`, `--release`):** `yaza new --fullstack` `GET /` (SSR + live YazaBase SQL) jumped **159×** at `c=8` (`160` → **`25,494 req/s`**, `307 µs` p50) and **141×** at `c=32` (`189` → **`26,672 req/s`**, `1,172 µs` p50), warm-DB startup dropped **8.2×** (`361.3 ms` → **`44.0 ms`**), and memory fell **5–7×** (`200.06 MB` → **`28.69 MB`** server RSS / **`40.38 MB`** combined w/ YazaBase session).

---

## [v1.3.1] — 2026-12-05

### AppSec Standard Library & YazaBase Network Security Hardening
- **SSRF-Safe HTTP/HTTPS Client (`std/http_client.yz`, `runtime/src/yaza_runtime_v1.c`, `runtime/src/yaza_transport_curl_v1.inc`):** Added `yaza_net_v1_sockaddr_is_reserved` blocking loopback, RFC1918, CGNAT, link-local / cloud metadata (`169.254.169.254`), multicast/reserved IPv4, IPv6 ULA/link-local/multicast, and IPv4-mapped/6to4 IPv6 addresses inside libcurl `CURLOPT_OPENSOCKETFUNCTION` right at `connect()` after DNS resolution (defeating DNS rebinding) for both `https_request` and `rt_http_client_request` (`http_client_request_policy(..., allow_private_network)` opt-in for explicit local calls).
- **Trusted Proxy CIDR & Real Client IP (`std/net.yz`, `std/config/api_config.yz`, `std/server.yz`):** Added validated `[api].trusted_proxies` / `YAZA_TRUSTED_PROXIES` CIDR parsing (`ip_matches_cidr`), right-to-left `X-Forwarded-For` proxy-stripping and `CF-Connecting-IP` / `X-Real-IP` fallback via `server_req_client_ip`, returning socket `peer_ip` when direct connections originate outside trusted proxies.
- **Bounded Sharded LRU Token-Bucket Rate Limiter (`std/rate_limit.yz`, `std/middleware.yz`, `runtime/src/yaza_runtime_v1.c`):** Added 64-shard POSIX mutex-protected, O(1) LRU-evicting token bucket (`rate_limiter_create`, `rate_limiter_allow`, `rate_limiter_destroy`) and `middleware_token_bucket` returning HTTP `429 Too Many Requests`.
- **Safe CORS Builder, Password Helpers, JWT Alg Pinning, Webhook Replay Guard & Upload Sniffing:** Added `std/web/cors.yz` (rejecting wildcard `*` + `allow_credentials=true` at construction), `crypto_password_hash` / `crypto_password_verify` / `password_validate_strength` in `std/crypto/password.yz`, `jwt_verify_with_alg` explicit alg pinning in `std/jwt.yz`, `std/security/webhook.yz` + `X-Yaza-Timestamp` replay-guarded signatures in `std/outbox.yz`, and `std/security/headers.yz` (`security_strict_headers_text`, `security_is_safe_relative_redirect`, `security_validate_image_upload` against SVG/HTML/JS polyglots).
- **YazaBase Network Server Security (`yazabase/pg_wire_v1.yz`, `yazabase/api_v1.yz`, `compiler/yazabase_cli.yz`):** Implemented RFC 5802 `SCRAM-SHA-256` PG Wire server authentication (`--auth scram-sha-256`, `16.0 (YazaBase 1.3.1)`), fail-closed non-loopback bind guards rejecting unauthenticated/trust binds, and explicit `"admin"` role checks (`yaza_api_verify_admin_auth`) on `/api/v1/sql`, `/api/v1/sql/group-commit`, `/config`, and `/metrics`.
- **Verification & Cross-Ecosystem `v1.3.1` Re-Benchmarks:** Added `tests/stdlib/security_appsec_v131_test.yz` and C ASan/UBSan + TSan sanitizer tests, rebuilt all host binaries cleanly, and freshly re-benchmarked the full ecosystem on `YAZA LLVM 1.3.1`.

---

## [v1.3.0] — 2026-12-04

### Multi-Reactor Core, Static Asset Cache & Per-Endpoint QoS Bulkheads (RFC-0012 & RFC-0013)
- **Non-Blocking Multi-Reactor HTTP/1.1 Engine (`runtime/src/yaza_reactor_v1.inc`, `std/server.yz`):** Replaced global `accept_lock` + fixed 8-worker accept loops with `kqueue`/`epoll` + `SO_REUSEPORT` reactor threads (`reactor_threads = "auto"` or explicit `1..16`), keep-alive RFC 9112 `Connection: close` rollover enforcement (`max_keepalive_requests`), and isolated `worker_threads` across all 5 server templates.
- **Per-Endpoint QoS Profiles, 3-Level Bulkheads & Dynamic Arena Scoping (`RFC-0013`):** Added `[api].default_endpoint_profile`, named `[api.profiles.*]`, shorthand `[api.routes]`, and grouped `[[api.endpoints]]` (`matches = [...]` shared pools & `max_in_flight` sub-caps) with pre-body canonicalized routing (`400` on traversal), immediate per-endpoint `413` (including `chunked` on `max_request_body_bytes = 0`), atomic 3-level admission (`global >= profile >= endpoint_group` emitting custom `Retry-After` on `503`), per-profile Prometheus metrics, `worst_case_arena_bytes` diagnostics in `yaza config`, and scalar per-request `server_req_arena_budget` / `server_req_render_budget` scoping in worker loops.
- **Immutable Startup `StaticAssetCache` (`std/web/static.yz`):** Cached static public assets + SHA-256 ETags at startup (`templates/web`, `templates/fullstack`), lifting loopback static CSS serving to `58,640 req/s` (`200 OK`) / `74,013 req/s` (`304 ETag`) and multi-reactor SSR HTML to `65,137–66,827 req/s`.
- **Distributed Middleware Primitives & Security/Database Hardening (`std/`, `yazabase/`):** Added `std/storage/s3.yz` (SigV4), `std/redis/client.yz`, `std/outbox.yz`, pure-YAZA `std/pg/pool.yz`, YazaBase WAL pruning (`yaza_db_wal_prune_before_checkpoint_v1`), SQL identifier/parameter checks, REPL session preservation, and `pgwire v3` (`16.0 (YazaBase 1.3.0)`) bounded statement/portal hardening.
- **Toolchain, Packaging & Testing:** Bumped `VERSION`, `yaza` / `yaza-llvm` (`YAZA LLVM 1.3.0`), `yazabase-cli` (`yazabase 1.3.0`), VS Code extension (`1.3.0`), fixed missing `.inc` reactor runtime inclusion across `scripts/package-release-target.sh`, `scripts/package-windows-release.sh`, and `scripts/build-macos-pkg.sh`, and added `tests/stdlib/qos_bulkhead_test.yz` + `scripts/validate-toml-profile-switch.sh`.

---

## [v1.2.0] — 2026-11-29

### Language Ergonomics & HTTP JSON Responses
- Added typed JSON object literals that encode nested objects, arrays, strings, booleans, numbers, and null values without hand-escaping JSON text. `http_response_json(status, { ... })` now accepts a typed object literal directly.
- Added list literal inference for supported contextual cases, including empty list construction, while preserving diagnostics for missing or inconsistent element types.
- Added prefix `?` propagation for compatible `Result`-returning functions, with compile-time checks for operand, return type, and error-type compatibility.
- Added focused debug, optimized, sanitizer, and negative-diagnostic validation for the new syntax and HTTP response helper.

### Release & Compatibility
- Bumped the YAZA compiler, standalone YazaBase CLI, YazaBase C API, PostgreSQL wire server banner, and VS Code extension to `1.2.0`.
- Updated release documentation and installer-facing version references. Performance figures from v1.1.1 remain historical baselines; this release does not claim new benchmark results.

---

## [v1.1.1] — 2026-11-27

### Performance & Runtime Optimizations
1. **LLVM Guarded `for_range` Vectorization/SCEV & Read-View `list_count` (`compiler/core_llvm.yz`):**
   - Emitted `add nsw i64` on `for_range` induction steps and added a runtime-guarded (`first >= 0 && end <= 3000000000 && acc == 0`) provably-safe `add nsw i64` SSA accumulator fast path while keeping `@llvm.sadd.with.overflow.i64` trap semantics outside the guard (`4.5B` overflow trapped with exit `1`).
   - Added a `load atomic i64 acquire` active read-view fast path for `list_count`, falling back cleanly on concurrent mutations.
   - **Measured impact:** Core **Sum 10M integers** dropped **2.19×** (`4.992 ms` → **`2.279 ms`**), Core 7-workload mean dropped to **`5.459 ms`** (**beating Rust 1.99.1 `6.005 ms` & Nim `6.630 ms`**), and 5M Binary Search improved (`ListView` **`95.259 ms`** vs C `-O2` `102.696 ms`; `List[Number]` `340.4 ms` → **`325.171 ms`**, ahead of Go `1.27.3` `353.291 ms`).
2. **Arena Runtime Chunk Recycling, Fused Scope & TLS Context Elision (`runtime/src/yaza_runtime_v1.c`):**
   - Added a 64-shard `YazaRtV1ChunkCacheShard` cache to recycle `64 KiB` arena chunks across `arena_scope` cycles (with exit cleanup, ASan memory poisoning, and `YAZA_RT_V1_TESTING` fault-injection bypass).
   - Fused inline lexical scope entry/exit (`yaza_rt_v1_scope_enter_inplace` + `yaza_rt_v1_scope_leave`) into single tree-lock acquisitions and added a pure `_Thread_local` `yaza_rt_v1_is_current_context_arena` / `yaza_rt_v1_find_current_context_for_arena` fast path for `yaza_arena_v1_generation` and short-lived paired `yaza_list_v1_begin` / `yaza_list_v1_begin_typed` / `yaza_list_v1_end` (keeping explicit leases on long-lived iterators and mutable views).
   - **Measured impact:** 200k-scope soak improved **1.52×** (`57.74 ms` → **`38.11 ms`**, **`5.25M scopes/s`**, beating Node.js `v26` `45.45 ms` & Python `68.64 ms`), 1M C runtime cycles improved **+25.6%** (`29.57M/s` → **`37.15M scopes/s`**, `26.92 ns/scope`), and Cloud-Native Microservice Peak RSS dropped **-29.8%** (`12.44 MiB` → **`8.73 MiB`**).
3. **YazaBase Convex & Boundary Leaf Predicate Elision (`yazabase/btree_scan_v1.yz`):**
   - Added `yaza_db_btree_where_is_convex_integer_key_predicate_v1` + per-leaf `leaf_all_pk_match` validation and enabled `direct_mode == 1` (`COUNT(*)`) on boundary leaves (`start_after_key` / `end_key`) with strict per-slot fence checks, removing tuple materialization on filtered and narrow-range scans (`!=` and `OR` fall back to exact row evaluation).
   - **Measured impact:** In-process filtered range `COUNT(*)` (`5,001 / 10k` rows) improved **4.58×** (`0.398 ms` → **`0.0869 ms`**); 3-way `filtered_count` (`>=` / `<=` / `<`) dropped **`0.269/0.245/0.229 → 0.089/0.091/0.088 ms`** (**2.8× faster than PostgreSQL 18**) and `narrow_range` (`50` rows) dropped **`0.057/0.056 → 0.031/0.030 ms`**, allowing YazaBase to beat PostgreSQL 18 across **all 7/7 warm queries**.
4. **Fullstack Arena-SSR Wire & HTML Escaping (`std/web/response.yz`, `std/html.yz`):**
   - Switched `web_format_response` header assembly to single-pass `TextList` pushes and length-gated sanitization, and added a zero-allocation `text_byte` ASCII fast scan in `html_escape` returning `ok(value)` without intermediate buffers when no `& < > " '` exists.
   - **Measured impact:** Full SSR HTML (`c=8`) achieved lowest `p50` latency (**`138 µs`** vs Go `170 µs` & Node `179 µs`, `34,651 req/s`), Hypermedia Fragment **`66,634 req/s`** (**1.82× Go & 1.71× Node**), and Static CSS **`68,673 req/s` (#1)** at **`6.70 MiB` Peak RSS** (`247.5 KB` binary).
5. **Toolchain & Driver Synchronization (`v1.1.1`):**
   - Bumped `yaza` / `yaza-llvm` (`YAZA LLVM 1.1.1`), `yazabase-cli` (`yazabase 1.1.1`), `libyazabase` C API, `pg_wire_v1` (`16.0 (YazaBase 1.1.1)`), `yazabase-jdbc-1.1.1.jar`, VS Code extension (`1.1.1`), macOS installers (`yaza-1.1.1-darwin-arm64.tar.gz`, `yaza-1.1.1-macos-arm64.pkg`, `yazabase-1.1.1-darwin-arm64.tar.gz`), and all 10 cross-platform bootstrap IR archives (`bootstrap/*.ll.xz`).

---

## [v1.1.0] — 2026-11-26

### Highlights & New Capabilities
1. **YazaBase Tier 1 / Tier 2 / Tier 3 Enterprise Capabilities:**
   - **Tier 1 — Transparent Page Encryption (`page_crypto_v1.yz`, `YDE1`):** 16 KiB page-level AES-256-CTR + HMAC encryption (`399.5 µs/page` write / `391.4 µs/page` read) with key derivation/rotation and ASan/UBSan verification.
   - **Tier 2 — Concurrent Engine, Vector Search, FTS BM25, PITR & CDC (`concurrent_engine_v1.yz`, `vector_index_v1.yz`, `fts_bm25_v1.yz`, `pitr_cdc_v1.yz`):** Coalescing Group-Commit actor pipeline (`100 commits / 50 batches / 50 fsyncs` in `299.6 ms`), CLOCK LRU striped buffer pool, flat & HNSW cosine/L2 vector search (`3.67 ms` flat / `11.58 ms` HNSW), BM25 full-text search (`8.5 µs/query`), point-in-time recovery (PITR), and change-data-capture (CDC) streaming.
   - **Tier 3 — Horizontal Sharding, Online Migrations & Native Binary JSONB (`shard_router_v1.yz`, `schema_migration_v1.yz`, `jsonb_v1.yz`):** FNV-1a consistent hash-shard routing (`68.8 ns/route`, `14.5M routes/s`), declarative versioned schema migrations, and native binary `YJB1` JSONB (`3.06 ms` 500× encode / `1.03 ms` path extract / `1.55 ms` containment / GIN-style index lookups).
   - **JDBC 4.2 Driver `v1.1.0` (`yazabase-jdbc-1.1.0.jar`):** Synchronized with `yazabase 1.1.0` & PostgreSQL Wire Protocol v3 (`pg_wire_v1` reporting `16.0 (YazaBase 1.1.0)`).

2. **Compiler Memory Reduction (`compiler/core_llvm.yz`):**
   - Eliminated redundant duplicate `verify_core_yir(program)` passes inside `lower_core_yir_to_llvm`, `lower_core_yir_to_llvm_module`, and `lower_core_yir_to_llvm_request_module` (already verified once on load in `load_core_yir`).
   - Reduced `emit-llvm compiler/yazabase_cli.yz` peak memory footprint from `32.34 GB` (`OOM`) down to **`17.74 GB`** (`6.14 GB` RSS) in `64.69s`, and refreshed all 10 cross-platform bootstrap IR archives (`bootstrap/*.ll.xz`).

3. **Mobile Native Engine SDK `v1.1.0` & Packaging Parity:**
   - Rebuilt `yaza-1.1.0-mobile-sdk.tar.gz` (`android-arm64/libyaza_mobile.so` **`217,264 B`**, `ios-arm64/libyaza_mobile.a` **`293,344 B`**, `ios-simulator-arm64/libyaza_mobile.a` **`289,240 B`**) + `yaza_mobile_v1.h`.
   - Added standalone `yazabase` binary parity to Windows x64 archives (`scripts/package-windows-release.sh`), dynamic versioning in macOS `.pkg` postinstall (`scripts/build-macos-pkg.sh`), and bumped VS Code extension to `1.1.0`.

4. **Fresh Ecosystem Benchmarks (`2026-11-26` · Apple M5 · `-O2` · [Full Report](docs/benchmarks/v1.1.0-2026-11-26.md)):**
   - **Cloud-Native Microservice (6 runtimes, persistent 10k-row embedded DB + HMAC-SHA256):** **`116,072 req/s`** Quote+HMAC (`c=32`, #1 overall ahead of Go `113,342` & Rust `110,442`), **`88,816 req/s`** (`c=8`), **`65,118 req/s`** persistent YazaBase lookup (`c=8`, within 3.3% of Rust+SQLite3), **`12.44 MiB` RSS** (vs Node `79.45 MiB`).
   - **HTTP/1.1 Loopback API (7 runtimes):** **`88,138 req/s`** (`c=8`) / **`102,337 req/s`** (`c=32`) 1-item JSON, **`87,414 req/s`** `POST /api/echo` (`c=8`).
   - **Fullstack Arena-SSR (`c=8`):** **`68,557 req/s`** Hypermedia Fragment, **`79,362 req/s`** JSON API, **`32,356 req/s`** Full SSR at **`7.13 MB` RSS** (`246.8 KB` binary).
   - **Core & Binary Search:** **`6.136 ms`** Core mean of 7 medians (beats Rust `6.234 ms` & Nim `6.762 ms`); **`97.224 ms`** 5M binary search (`ListView`, beats C/Rust noinline, Nim, Go).
   - **YazaBase & YBIF:** **`3.560 µs`** Warm Point SELECT (`page_read=0`), **`111.0 µs`** 10k `COUNT(*)`, **`130.6 µs`** `SUM(val)`, Embedded durable INSERT `3.151 ms` p50 (**16×** faster than v1.0.2 at `16.50 MiB` RSS), **1.4×** faster PK & **1.3×** faster Full Scan than PostgreSQL 18; YBIF **`2.17×` faster** / `24.6%` smaller (C 16-row batch) & **`1.86×` faster** / `31.9%` smaller (YAZA scalar).
   - **Data Science & Mobile C ABI:** Welford 1M **`9.13 ms`** (**37.5×** Python), OLS 1M **`6.97 ms`** (**23.2×**), DataFrame 5K ETL **`3.84 ms`**, **86/86 SciPy golden PASS** (`max_rel_err = 2.10e-15`); Mobile C ABI `0.167 µs` (`create+destroy`), `0.291 µs` (`1 B`), `0.792 µs` (`1 KiB`), `15.834 µs` (`32 KiB`) at `2.188 MiB` RSS.

---

## [v1.0.2] — 2026-11-21

### YazaBase Phase A/B/C & Performance Update — 2026-11-25
- **Clustered Server, Replication & HA (`buffer_pool_v1.yz`, `plan_cache_v1.yz`, `explicit_tx_v1.yz`, `group_commit_v1.yz`, `replication_v1.yz`, `cluster_ha_v1.yz`, `router_v1.yz`, `autoscale_v1.yz`, `pg_wire_v1.yz`):**
  - Added CLOCK LRU buffer pool (`page_read = 0` on warm reads), 64-entry prepared `SELECT` plan cache, single-shot staged dirty-page overlay + deferred checkpointing, Group Commit (`100 tx → 1 WAL fsync`), explicit multi-statement MVCC transactions (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`), Physical WAL Streaming Replication, Raft-Lite leader election/failover, Lag-Aware R/W & FNV-1a Hash-Shard routing, autoscale policies, and PostgreSQL Wire Protocol v3 (`pg_wire_v1`).
- **Write & Scan Engine Optimizations (`sql_insert_write_v1.yz`, `page_v1.yz`, `btree_scan_v1.yz`, `page_wal_v1.yz`):**
  - Eliminated redundant `2×N` preflight page CRC32C decodes via fence- & cursor-aware leaf caching, replaced `can_append` per-slot allocations with zero-alloc bulk leaf slot writing, and added direct page streaming aggregate scans (`COUNT(*)`, scalar `SUM`/`MIN`/`MAX` over fixed numeric/float64 columns).
  - Measured (`-O2`, Apple M5): Warm Point `SELECT` **`3.57 µs`** median (`3.49 µs` min), 10k Full Scan `COUNT(*)` **`111 µs`** (**27.4×** faster) & `SUM(val)` **`130 µs`** (**21.4×** faster), `INSERT` Batch **`0.85 ms` p50 / 50 rows** (`26.94 ms` across `10×50`), `UPDATE` Batch **`~40.7k rows/s`**, `DELETE` Batch **`~47.3k rows/s`**.

### Highlights
`v1.0.2` is the post-audit production hardening, performance optimization, and full ecosystem synchronization release across the **4 Core Technology Pillars**:

1. **Mobile Native Engine (RFC 0010 — Android & iOS ARM64):**
   - **LLVM AOT ARM64 Native Core Engine** (no JIT, no GC) executing domain rules, state reducers, task arenas, and embedded `YazaBase` (`--export-request` compatible `std/db/yazabase_mobile_kv` re-exported via `std/db/yazabase_embedded`), bridged to 100% native **Kotlin** (Android) and **Swift / SwiftUI** (iOS) UI shells via the versioned **Thin C ABI Bridge** (`runtime/mobile/include/yaza_mobile_v1.h`).
   - Added request-safe mobile embedded KV persistence (`yaza_db_embedded_kv_load_v1`, `yaza_db_embedded_kv_store_v1`) wired into `templates/mobile/src/mobile_engine.yz` (`YAZA_MOBILE_STORAGE_DIR`).
   - Hardened JNI adapter (`runtime/mobile/android/yaza_mobile_jni.c`) against OOM and partial array copy failures with strict `ExceptionCheck` guards and deterministic `yaza_mobile_v1_buffer_release`.
   - Production ARM64 artifact footprints:
     - `android-arm64/libyaza_mobile.so`: **`190,432 B`** (~190 KB)
     - `ios-arm64/libyaza_mobile.a`: **`237,480 B`** (~237 KB)
     - `ios-simulator-arm64/libyaza_mobile.a`: **`233,440 B`** (~233 KB)
   - Measured C ABI bridge latency (`-O2`, Apple M5):
     - Cold `create + destroy`: **`0.125 µs`** p50 (`6,238,634 ops/s`)
     - `1 B` event dispatch + release: **`0.166 µs`** p50 (`6,048,753 ops/s`)
     - `1 KiB` snapshot + release: **`0.708 µs`** p50 (`1,373,551 ops/s`)
     - `32 KiB` snapshot + release: **`19.750 µs`** p50 (`52,219 ops/s`)
     - Peak RSS: **`~2.141 MiB`**, `0 leaks / 0 bytes` verified under `ASan+UBSan`, `TSan`, and `leaks --atExit`.

2. **Arena-SSR MVC & HTML-over-the-Wire (`std/web/*`, `std/json.yz`, `std/html.yz`):**
   - Added zero-allocation ASCII fast-path and contiguous safe-segment slicing in `json_escape_text` (`std/json.yz`) and `html_escape_bytes` (`std/html.yz`), accelerating JSON API Parity by **+135% (2.35×)** and Full SSR HTML throughput.
   - All 6 CLI project starters verified end-to-end: `--minimal-api`, `--api`, `--web`, `--mvc` (alias `--fullstack`), `--microservice`, and `--mobile`.
   - Post-audit loopback benchmarks (`c = 8`, vs Node.js `v26.0.0`):
     - **Full SSR HTML (16 rows + CSP):** **`53,668 req/s`** (`p50 = 142 µs`, `p95 = 236 µs`, **`7.05 MB` Peak RSS** vs Node.js v26 `36,960 req/s` & `73.53 MB` RSS)
     - **Hypermedia Fragment (`X-Yaza-Fragment` + `yaza-live.js`):** **`49,703 req/s`** (`p50 = 131 µs` vs Node.js v26 `37,612 req/s`)
     - **JSON API Parity (16 items):** **`69,571 req/s`** (`p50 = 113 µs`, `p95 = 195 µs`)
     - **Static CSS (`200 OK` / `304 ETag`):** **`59,683 req/s`** / **`75,454 req/s`**
     - **Internal Multi-Route Content SSR App (`448.6 KB` binary, 114 sections / 6,236 records):** **`1,337.0 req/s`** full 114-section SSR (`55,624 B`), **`5,951.4 req/s`** fragment filter, **`3,488.2 req/s`** JSON API.

3. **Security-by-Construction (Runtime & Standard Library Audit Hardening):**
   - **Auto HTML/Attribute Escaping (`std/web/view.yz`):** Context-aware escaping blocking `<svg>`, `<math>`, `srcdoc`, `javascript:`, `data:`, and `on*` event attributes by construction.
   - **Session-Bound CSRF & Cookie Hardening (`std/web/csrf.yz`, `std/http.yz`):** Session-bound CSRF tokens verified in constant time; `HttpOnly`, `Secure`, `SameSite` cookies; automatic `Content-Security-Policy`, `X-Frame-Options: DENY`, and `X-Content-Type-Options: nosniff` headers.
   - **Strict HTTP/1.1 Wire Framing (`std/http.yz`):** Rejects bare-LF headers, spaces before header colons, malformed `Content-Length`, and `Transfer-Encoding` + `Content-Length` smuggling combinations; keeps connections synchronized across keep-alive cycles.
   - **Capability-Rooted VFS & Multipart Magic-Byte Checks (`runtime/src/yaza_runtime_v1.c`, `std/web/upload.yz`):** Enforces `O_NOFOLLOW` and descriptor-relative path confinement against symlink and `..` traversal; verifies magic bytes on binary uploads.
   - **Cryptographic Zeroization (`std/crypto.yz`, `std/security.yz`, `runtime/src/yaza_runtime_v1.c`):** Compiler-barrier `volatile` memory wipe + `atomic_signal_fence` across key material, password buffers, and SCRAM proofs.
   - **Native PostgreSQL Socket TLS & Query Cancel (`runtime/src/yaza_runtime_v1.c`, `std/pg/transport.yz`):** Added `yaza_net_v1_tls_client_with_ca` (PostgreSQL `SSLRequest` negotiation + `libcurl` TLS upgrade), `yaza_net_v1_peer_is_loopback` (`getpeername` inspection), and `yaza_net_v1_pg_cancel` (native 16-byte `CancelRequest` packet).

4. **YazaBase & Binary Format YBIF (`std/ybif.yz` & `runtime/src/yazabase_c_api.c`):**
   - **Per-Statement `arena_scope` Session Isolation (`yazabase/session_v1.yz`, `std/db/yazabase_embedded.yz`):** Clones surviving catalog/session handles across transient statement arenas, reducing embedded loop Peak RSS **14.8×** (from `554.4 MiB` to **`37.3 MiB`**) while achieving **`9,995.2 SELECT/s`** (`p50 = 0.099 ms`) and **`882.7 rows/s`** batched transactional `INSERT` (**42.7×** faster than standalone `F_FULLFSYNC`).
   - **Direct C Binary YBIF Encoder (`yazabase_result_encode_ybif` in `runtime/src/yazabase_c_api.c`):** Encodes YazaBase query results directly into a single linear binary buffer (`YBIF` magic + typed cells), achieving **2.13× faster** throughput than JSON on 16-row SQL batches (`2.59M ops/s`, `7.723 ms` vs `16.419 ms`, **24.6% smaller** payload at `896 B` vs `1,188 B`) and **6.22× faster** throughput on scalar records (`3.26M ops/s`, **31.9% smaller**).

---

## [v1.0.1] — 2026-11-19

- Shipped Fullstack MVC Monolith starter (`yaza new --mvc`), native `view` SSR syntax, YAZA UI v1.0 design system, and `yaza-live.js` Hypermedia Fragment updates.
- Added Zero-GC Data Science, Statistical Computing, ML & Visualization suite (`std/data/*`) with 18 zero-JS SVG chart types and 6 terminal CLI chart types.
- Initial Mobile Native Engine (RFC 0010) C ABI bridge (`yaza_mobile_v1.h`) and Android/iOS project scaffolding (`yaza new --mobile`).

---

## [v1.0.0] — 2026-11-18

- Initial official release of the self-hosted YAZA LLVM compiler (`yaza`), deterministic scoped arenas (`arena_scope`), `YazaBase` ACID B+Tree SQL storage engine (`yazabase`), and multi-database wire-protocol adapters (PostgreSQL, MySQL, MSSQL, Redis, MongoDB).
