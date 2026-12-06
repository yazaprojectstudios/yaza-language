# YAZA Backend Server Core — Go (`bindings/go`)

In-process CGo binding to `libyaza_core` providing Go servers with YAZA's 64-shard LRU rate limiter, HS256 JWT verification, webhook HMAC signatures, Argon2id hashing, SSRF/XSS/path guards, persistent YazaBase SQL, and compiled `.yz` module invocation.

## Test Locally
```sh
./scripts/build-backend-core.sh
cd bindings/go && go test -v ./...
```
