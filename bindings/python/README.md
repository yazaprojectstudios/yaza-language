# YAZA Backend Server Core — Python & FastAPI (`yaza-core`)

Zero-dependency `ctypes` binding to `libyaza_core` giving Python, FastAPI, Django, and Flask apps native C11 speed for rate limiting, cryptography, security filters, compiled `.yz` modules, and persistent YazaBase SQL.

## Test Locally
```sh
./scripts/build-backend-core.sh
python3 bindings/python/test_yaza_core.py
```
