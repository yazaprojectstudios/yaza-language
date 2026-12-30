# Security Policy

## Supported versions

| Version | Supported |
| --- | --- |
| `1.6.x` | Yes |
| `< 1.6.0` | No (upgrade to latest `1.6.x`) |

## Reporting a vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities in the YAZA compiler, C runtime, standard library, or YazaBase database/HTTP API.

Instead, report vulnerabilities privately through:
- GitHub Security Advisories on `yazaprojectstudios/yaza-language`
- Email: `security@yazastudios.id`
- Security reference: https://yazastudios.id/docs/security/

Please include:
- Affected component and version/commit SHA
- Minimal reproduction steps or proof of concept
- Potential impact and suggested remediation (if known)

We aim to acknowledge private vulnerability reports within 72 hours and coordinate a fix before public disclosure.

## Security design principles

- **Fail-closed defaults**: No built-in default database passwords (`YAZABASE_USER` / `YAZABASE_PASSWORD` must be explicitly provisioned with `yaza db set-user`).
- **Strong token signing**: `YAZA_AUTH_SECRET` / `YAZABASE_API_SECRET` requires at least 32 characters (`HS256` JWT / `YWT` v1) with real Unix epoch expiry validation and algorithm pinning.
- **Argon2id & SCRAM-SHA-256**: Stored `.yaza_credentials` hashes use salted Argon2id (`libargon2`), and YazaBase wire auth supports `SCRAM-SHA-256` with RBAC.
- **Loopback / TLS boundary**: Plain HTTP binding on non-loopback addresses is rejected unless explicitly fronted by a TLS-terminating reverse proxy (`YAZA_TRUST_TLS_PROXY=1`). Built-in TLS 1.2/1.3 + mTLS uses OpenSSL.
- **Application security primitives**: Connect-time SSRF guard, CIDR `trusted_proxies`, 64-shard LRU rate limiting, safe CORS defaults, and webhook replay protection in the standard library.
