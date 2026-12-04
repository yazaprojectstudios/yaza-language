# {{project_name}}

A minimal YAZA HTTP API starter using `std/server.yz` (Multi-Reactor `kqueue`/`epoll` + `worker_threads = "auto"` + bounded `arena_scope`). It keeps routes in `src/main.yz`; it does not scaffold controllers, services, repositories, or database files.

## Run

```sh
yaza check
yaza build --release src/main.yz -o {{project_name}}
YAZA_SELF_TEST=1 ./{{project_name}}
./{{project_name}}
# or: yaza run --port 8080
```

By default `yaza.toml` binds `http://127.0.0.1:8080`. Try the root route:

```sh
curl http://127.0.0.1:8080/
```

The runtime also provides `/healthz`, `/readyz`, and `/metrics`.

## Generate API documents

```sh
yaza generate
```

This writes the Postman collection, OpenAPI 3.1 document, and Swagger-compatible JSON into `docs/api/`. Use `yaza generate --postman`, `yaza generate --openapi`, or `yaza generate --swagger` to generate one artifact.
