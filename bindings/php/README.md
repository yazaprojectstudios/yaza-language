# YAZA Backend Server Core — PHP & Laravel (`yaza/core`)

Drop-in native C11 core engine for PHP 8.1+ and Laravel over `ext-ffi` (`libyaza_core.dylib` / `libyaza_core.so`).

## What You Get
- **64-Shard Native Token-Bucket Rate Limiter (`YazaRateLimiter`)** — zero Redis dependency for single-node bursts, thread-safe LRU bounded key tracking
- **Constant-Time Auth & Security Core (`YazaSecurity`)** — SHA-256, HMAC-SHA256, pinned HS256 JWT (`alg=none` rejected), Stripe-style anti-replay webhook signing (`t=...,v1=...`), Argon2id OWASP password hashing (`$argon2id$`), XSS HTML escaping, path traversal canonicalization, and SSRF IPv4/IPv6 firewall
- **Persistent YazaBase Embedded SQL (`YazaBase`)** — backed by YAZA's persistent session pipe pool (`yazabase session`)
- **Compiled `.yz` Native Modules (`YazaModule`)** — call business logic written in YAZA and compiled via `yaza build --shared` at native C speed
- **Laravel Provider & Middleware** — `YazaServiceProvider`, `YazaRateLimit`, `YazaJwtAuth`

## Build & Run
```sh
./scripts/build-backend-core.sh
php -d ffi.enable=1 -r 'require "bindings/php/src/YazaCore.php"; echo Yaza\Core\YazaCore::version() . "\n";'
```
