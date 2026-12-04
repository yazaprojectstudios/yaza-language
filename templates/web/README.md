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

Static assets under `[web].public_dir` use `static_cache_load_default` / `static_cache_serve` (immutable bounded startup RAM cache up to 512 KiB/file & 16 MiB total with precomputed SHA-256 ETags and VFS `O_NOFOLLOW` fallback; set `YAZA_STATIC_CACHE=0` or `YAZA_ENV=development` for live disk reads). Need embedded YazaBase SQL, Argon2id Login, and CSRF? Scaffold with `yaza new --mvc my_app`.
