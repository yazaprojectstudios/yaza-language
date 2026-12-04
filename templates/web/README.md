# {{project_name}} — YAZA Web Starter

Lightweight single-binary **Arena-SSR Web Server** powered by Multi-Reactor `std/server.yz` (`reactor_threads = "auto"`, `worker_threads = "auto"`), `std/web/*`, `[web]` config (`public_dir`), **YAZA UI** (`public/yaza-ui.css`), ETag `304`, and strict Web CSP.

## Quick Start
```sh
yaza config
yaza check
yaza build --release src/main.yz -o {{project_name}}
YAZA_SELF_TEST=1 ./{{project_name}}
./{{project_name}}
# Open http://127.0.0.1:8080/
```

Note: `static_serve_public_dir` reads static assets from VFS and computes SHA-256 ETags per request; place a CDN or reverse proxy (Nginx/Cloudflare/Caddy) in front for static-heavy traffic, or use `yaza new --mvc my_app` for embedded YazaBase SQL, Argon2id Login, and CSRF.
