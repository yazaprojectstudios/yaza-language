"""
YAZA Backend Server Core — Native ctypes binding for Python / FastAPI / Flask / Django.
"""

from __future__ import annotations

import ctypes
from dataclasses import dataclass
import json
import os
import sys
import time
from typing import Any, Dict, List, Optional


class YazaCoreError(Exception):
    pass


class _RateLimitDecision(ctypes.Structure):
    _fields_ = [
        ("allowed", ctypes.c_int32),
        ("status", ctypes.c_int32),
        ("remaining", ctypes.c_int64),
        ("retry_after_ms", ctypes.c_int64),
    ]


@dataclass(frozen=True)
class RateLimitDecision:
    allowed: bool
    remaining: int
    retry_after_ms: int


def _resolve_library_path(hint: Optional[str] = None) -> str:
    if sys.platform == "darwin":
        ext = "dylib"
    elif sys.platform.startswith("win"):
        ext = "dll"
    else:
        ext = "so"
    candidates = [
        hint,
        os.environ.get("YAZA_CORE_LIB"),
        os.path.abspath(os.path.join(os.path.dirname(__file__), f"../../build/libyaza_core.{ext}")),
        os.path.abspath(os.path.join(os.path.dirname(__file__), f"../../lib/libyaza_core.{ext}")),
        os.path.abspath(os.path.join(os.getcwd(), f"build/libyaza_core.{ext}")),
        os.path.expanduser(f"~/.yaza/lib/libyaza_core.{ext}"),
        f"/usr/local/lib/libyaza_core.{ext}",
    ]
    for candidate in candidates:
        if candidate and os.path.isfile(candidate):
            return candidate
    raise FileNotFoundError(
        f"Could not locate libyaza_core.{ext}. Run ./scripts/build-backend-core.sh or set YAZA_CORE_LIB."
    )


_LIB_CACHE: Optional[ctypes.CDLL] = None


def get_core_lib(lib_path: Optional[str] = None) -> ctypes.CDLL:
    global _LIB_CACHE
    if _LIB_CACHE is not None:
        return _LIB_CACHE
    path = _resolve_library_path(lib_path)
    lib = ctypes.CDLL(path)

    c_uint8_p = ctypes.POINTER(ctypes.c_uint8)
    c_char_pp = ctypes.POINTER(ctypes.c_void_p)
    c_size_p = ctypes.POINTER(ctypes.c_size_t)

    lib.yaza_core_v1_abi_version.argtypes = []
    lib.yaza_core_v1_abi_version.restype = ctypes.c_uint32
    lib.yaza_core_v1_version.argtypes = []
    lib.yaza_core_v1_version.restype = ctypes.c_char_p
    lib.yaza_core_v1_has_argon2.argtypes = []
    lib.yaza_core_v1_has_argon2.restype = ctypes.c_int32
    lib.yaza_core_v1_has_asymmetric_jwt.argtypes = []
    lib.yaza_core_v1_has_asymmetric_jwt.restype = ctypes.c_int32
    lib.yaza_core_v1_free.argtypes = [ctypes.c_void_p]
    lib.yaza_core_v1_free.restype = None

    lib.yaza_core_v1_constant_time_eq.argtypes = [c_uint8_p, ctypes.c_size_t, c_uint8_p, ctypes.c_size_t]
    lib.yaza_core_v1_constant_time_eq.restype = ctypes.c_int32

    lib.yaza_core_v1_limiter_create.argtypes = [ctypes.c_int64, ctypes.c_int64, ctypes.c_int64]
    lib.yaza_core_v1_limiter_create.restype = ctypes.c_int64
    lib.yaza_core_v1_limiter_create_shared.argtypes = [
        ctypes.c_char_p, ctypes.c_int64, ctypes.c_int64, ctypes.c_int64
    ]
    lib.yaza_core_v1_limiter_create_shared.restype = ctypes.c_int64
    lib.yaza_core_v1_limiter_unlink_shared.argtypes = [ctypes.c_char_p]
    lib.yaza_core_v1_limiter_unlink_shared.restype = ctypes.c_int32
    lib.yaza_core_v1_limiter_allow.argtypes = [
        ctypes.c_int64,
        ctypes.c_char_p,
        ctypes.c_size_t,
        ctypes.c_int64,
        ctypes.POINTER(_RateLimitDecision),
    ]
    lib.yaza_core_v1_limiter_allow.restype = ctypes.c_int32
    lib.yaza_core_v1_limiter_destroy.argtypes = [ctypes.c_int64]
    lib.yaza_core_v1_limiter_destroy.restype = ctypes.c_int32

    lib.yaza_core_v1_sha256_hex.argtypes = [c_uint8_p, ctypes.c_size_t, ctypes.c_char_p]
    lib.yaza_core_v1_sha256_hex.restype = ctypes.c_int32
    lib.yaza_core_v1_hmac_sha256_hex.argtypes = [c_uint8_p, ctypes.c_size_t, c_uint8_p, ctypes.c_size_t, ctypes.c_char_p]
    lib.yaza_core_v1_hmac_sha256_hex.restype = ctypes.c_int32

    lib.yaza_core_v1_jwt_sign_hs256.argtypes = [
        ctypes.c_char_p, ctypes.c_size_t, c_uint8_p, ctypes.c_size_t, c_char_pp, c_size_p
    ]
    lib.yaza_core_v1_jwt_sign_hs256.restype = ctypes.c_int32
    lib.yaza_core_v1_jwt_verify_hs256.argtypes = [
        ctypes.c_char_p, ctypes.c_size_t, c_uint8_p, ctypes.c_size_t,
        ctypes.c_int64, ctypes.c_int64, c_char_pp, c_size_p
    ]
    lib.yaza_core_v1_jwt_verify_hs256.restype = ctypes.c_int32
    lib.yaza_core_v1_jwt_verify_asymmetric.argtypes = [
        ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t,
        ctypes.c_char_p, ctypes.c_int64, ctypes.c_int64, c_char_pp, c_size_p
    ]
    lib.yaza_core_v1_jwt_verify_asymmetric.restype = ctypes.c_int32

    lib.yaza_core_v1_webhook_sign_v1.argtypes = [
        ctypes.c_int64, c_uint8_p, ctypes.c_size_t, c_uint8_p, ctypes.c_size_t, c_char_pp, c_size_p
    ]
    lib.yaza_core_v1_webhook_sign_v1.restype = ctypes.c_int32
    lib.yaza_core_v1_webhook_verify_v1.argtypes = [
        ctypes.c_char_p, ctypes.c_size_t, c_uint8_p, ctypes.c_size_t,
        c_uint8_p, ctypes.c_size_t, ctypes.c_int64, ctypes.c_int64
    ]
    lib.yaza_core_v1_webhook_verify_v1.restype = ctypes.c_int32

    lib.yaza_core_v1_password_hash.argtypes = [ctypes.c_char_p, ctypes.c_size_t, c_char_pp, c_size_p]
    lib.yaza_core_v1_password_hash.restype = ctypes.c_int32
    lib.yaza_core_v1_password_verify.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    lib.yaza_core_v1_password_verify.restype = ctypes.c_int32

    lib.yaza_core_v1_html_escape.argtypes = [ctypes.c_char_p, ctypes.c_size_t, c_char_pp, c_size_p]
    lib.yaza_core_v1_html_escape.restype = ctypes.c_int32
    lib.yaza_core_v1_canonicalize_path.argtypes = [ctypes.c_char_p, ctypes.c_size_t, c_char_pp, c_size_p]
    lib.yaza_core_v1_canonicalize_path.restype = ctypes.c_int32
    lib.yaza_core_v1_ssrf_is_reserved_ip.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
    lib.yaza_core_v1_ssrf_is_reserved_ip.restype = ctypes.c_int32

    lib.yaza_core_v1_db_open.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p]
    lib.yaza_core_v1_db_open.restype = ctypes.c_void_p
    lib.yaza_core_v1_db_last_error.argtypes = [ctypes.c_void_p]
    lib.yaza_core_v1_db_last_error.restype = ctypes.c_char_p
    lib.yaza_core_v1_db_query_json.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t,
        ctypes.POINTER(ctypes.c_char_p), ctypes.c_size_t, c_char_pp, c_size_p
    ]
    lib.yaza_core_v1_db_query_json.restype = ctypes.c_int32
    lib.yaza_core_v1_db_close.argtypes = [ctypes.c_void_p]
    lib.yaza_core_v1_db_close.restype = ctypes.c_int32

    lib.yaza_core_v1_module_open.argtypes = [ctypes.c_char_p]
    lib.yaza_core_v1_module_open.restype = ctypes.c_void_p
    lib.yaza_core_v1_module_last_error.argtypes = [ctypes.c_void_p]
    lib.yaza_core_v1_module_last_error.restype = ctypes.c_char_p
    lib.yaza_core_v1_module_call_request.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p),
        ctypes.POINTER(ctypes.c_size_t), ctypes.c_size_t, c_char_pp, c_size_p, ctypes.POINTER(ctypes.c_int32)
    ]
    lib.yaza_core_v1_module_call_request.restype = ctypes.c_int32
    lib.yaza_core_v1_module_call_number.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_int64),
        ctypes.c_size_t, ctypes.POINTER(ctypes.c_int64)
    ]
    lib.yaza_core_v1_module_call_number.restype = ctypes.c_int32
    lib.yaza_core_v1_module_close.argtypes = [ctypes.c_void_p]
    lib.yaza_core_v1_module_close.restype = None

    _LIB_CACHE = lib
    return lib


def _u8_ptr(data: bytes):
    if not data:
        return (ctypes.c_uint8 * 1)()
    return (ctypes.c_uint8 * len(data)).from_buffer_copy(data)


def _consume_owned_str(lib: ctypes.CDLL, ptr_box: ctypes.c_void_p, len_box: ctypes.c_size_t) -> str:
    if not ptr_box.value:
        return ""
    try:
        raw = ctypes.string_at(ptr_box.value, len_box.value)
        return raw.decode("utf-8")
    finally:
        lib.yaza_core_v1_free(ptr_box.value)


class YazaRateLimiter:
    def __init__(
        self,
        capacity: int = 120,
        refill_per_sec: int = 20,
        max_keys: int = 65536,
        shared_name: Optional[str] = None,
    ):
        self._lib = get_core_lib()
        if shared_name:
            self._handle = int(
                self._lib.yaza_core_v1_limiter_create_shared(
                    shared_name.encode("utf-8"), capacity, refill_per_sec, max_keys
                )
            )
        else:
            self._handle = int(self._lib.yaza_core_v1_limiter_create(capacity, refill_per_sec, max_keys))
        if self._handle <= 0:
            raise YazaCoreError("Failed to create native rate limiter")

    @staticmethod
    def unlink_shared(shared_name: str) -> None:
        get_core_lib().yaza_core_v1_limiter_unlink_shared(shared_name.encode("utf-8"))

    def allow(self, key: str, cost: int = 1) -> RateLimitDecision:
        if self._handle <= 0:
            raise YazaCoreError("YazaRateLimiter is closed")
        kb = key.encode("utf-8")
        dec = _RateLimitDecision()
        rc = self._lib.yaza_core_v1_limiter_allow(self._handle, kb, len(kb), cost, ctypes.byref(dec))
        if rc == -1:
            raise ValueError("Invalid key or cost passed to YazaRateLimiter.allow")
        return RateLimitDecision(
            allowed=(dec.allowed == 1),
            remaining=int(dec.remaining),
            retry_after_ms=int(dec.retry_after_ms),
        )

    def close(self) -> None:
        if getattr(self, "_handle", 0) > 0:
            self._lib.yaza_core_v1_limiter_destroy(self._handle)
            self._handle = 0

    def __del__(self) -> None:
        self.close()


class YazaSecurity:
    @staticmethod
    def version() -> str:
        return get_core_lib().yaza_core_v1_version().decode("utf-8")

    @staticmethod
    def has_argon2() -> bool:
        return get_core_lib().yaza_core_v1_has_argon2() == 1

    @staticmethod
    def has_asymmetric_jwt() -> bool:
        return get_core_lib().yaza_core_v1_has_asymmetric_jwt() == 1

    @staticmethod
    def sha256_hex(data: str | bytes) -> str:
        b = data.encode("utf-8") if isinstance(data, str) else data
        lib = get_core_lib()
        out = ctypes.create_string_buffer(65)
        if lib.yaza_core_v1_sha256_hex(_u8_ptr(b), len(b), out) != 0:
            raise YazaCoreError("SHA-256 failed")
        return out.value.decode("ascii")

    @staticmethod
    def hmac_sha256_hex(key: str | bytes, message: str | bytes) -> str:
        kb = key.encode("utf-8") if isinstance(key, str) else key
        mb = message.encode("utf-8") if isinstance(message, str) else message
        lib = get_core_lib()
        out = ctypes.create_string_buffer(65)
        if lib.yaza_core_v1_hmac_sha256_hex(_u8_ptr(kb), len(kb), _u8_ptr(mb), len(mb), out) != 0:
            raise YazaCoreError("HMAC-SHA-256 failed")
        return out.value.decode("ascii")

    @staticmethod
    def jwt_sign_hs256(claims: Dict[str, Any], secret: str | bytes) -> str:
        lib = get_core_lib()
        cj = json.dumps(claims, separators=(",", ":")).encode("utf-8")
        sb = secret.encode("utf-8") if isinstance(secret, str) else secret
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        if lib.yaza_core_v1_jwt_sign_hs256(cj, len(cj), _u8_ptr(sb), len(sb), ctypes.byref(out_p), ctypes.byref(out_l)) != 0:
            raise YazaCoreError("JWT signing failed")
        return _consume_owned_str(lib, out_p, out_l)

    @staticmethod
    def jwt_verify_hs256(
        token: str, secret: str | bytes, clock_skew_sec: int = 0, now_sec: Optional[int] = None
    ) -> Dict[str, Any]:
        lib = get_core_lib()
        tb = token.encode("utf-8")
        sb = secret.encode("utf-8") if isinstance(secret, str) else secret
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        rc = lib.yaza_core_v1_jwt_verify_hs256(
            tb, len(tb), _u8_ptr(sb), len(sb), int(now_sec or time.time()), clock_skew_sec,
            ctypes.byref(out_p), ctypes.byref(out_l)
        )
        if rc != 0:
            if out_p.value:
                lib.yaza_core_v1_free(out_p.value)
            raise YazaCoreError("Invalid, tampered, or expired JWT token")
        return json.loads(_consume_owned_str(lib, out_p, out_l))

    @staticmethod
    def jwt_verify_asymmetric(
        token: str,
        public_key_or_jwk: str | Dict[str, Any],
        expected_alg: str = "RS256",
        clock_skew_sec: int = 0,
        now_sec: Optional[int] = None,
    ) -> Dict[str, Any]:
        lib = get_core_lib()
        tb = token.encode("utf-8")
        key_str = json.dumps(public_key_or_jwk) if isinstance(public_key_or_jwk, dict) else str(public_key_or_jwk)
        kb = key_str.encode("utf-8")
        ab = expected_alg.encode("utf-8")
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        rc = lib.yaza_core_v1_jwt_verify_asymmetric(
            tb, len(tb), kb, len(kb), ab, int(now_sec or time.time()), clock_skew_sec,
            ctypes.byref(out_p), ctypes.byref(out_l)
        )
        if rc != 0:
            if out_p.value:
                lib.yaza_core_v1_free(out_p.value)
            raise YazaCoreError("Invalid, tampered, or expired asymmetric JWT token")
        return json.loads(_consume_owned_str(lib, out_p, out_l))

    @staticmethod
    def webhook_sign_v1(payload: str | bytes, secret: str | bytes, timestamp_sec: Optional[int] = None) -> str:
        lib = get_core_lib()
        pb = payload.encode("utf-8") if isinstance(payload, str) else payload
        sb = secret.encode("utf-8") if isinstance(secret, str) else secret
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        if lib.yaza_core_v1_webhook_sign_v1(
            int(timestamp_sec or time.time()), _u8_ptr(pb), len(pb), _u8_ptr(sb), len(sb),
            ctypes.byref(out_p), ctypes.byref(out_l)
        ) != 0:
            raise YazaCoreError("Webhook signing failed")
        return _consume_owned_str(lib, out_p, out_l)

    @staticmethod
    def webhook_verify_v1(
        header: str, payload: str | bytes, secret: str | bytes, tolerance_sec: int = 300, now_sec: Optional[int] = None
    ) -> bool:
        lib = get_core_lib()
        hb = header.encode("utf-8")
        pb = payload.encode("utf-8") if isinstance(payload, str) else payload
        sb = secret.encode("utf-8") if isinstance(secret, str) else secret
        return lib.yaza_core_v1_webhook_verify_v1(
            hb, len(hb), _u8_ptr(pb), len(pb), _u8_ptr(sb), len(sb),
            int(now_sec or time.time()), tolerance_sec
        ) == 0

    @staticmethod
    def password_hash(password: str) -> str:
        lib = get_core_lib()
        pb = password.encode("utf-8")
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        if lib.yaza_core_v1_password_hash(pb, len(pb), ctypes.byref(out_p), ctypes.byref(out_l)) != 0:
            raise YazaCoreError("Password hashing failed")
        return _consume_owned_str(lib, out_p, out_l)

    @staticmethod
    def password_verify(password: str, encoded: str) -> bool:
        lib = get_core_lib()
        pb = password.encode("utf-8")
        eb = encoded.encode("utf-8")
        return lib.yaza_core_v1_password_verify(pb, len(pb), eb, len(eb)) == 0

    @staticmethod
    def html_escape(raw: str) -> str:
        lib = get_core_lib()
        rb = raw.encode("utf-8")
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        if lib.yaza_core_v1_html_escape(rb, len(rb), ctypes.byref(out_p), ctypes.byref(out_l)) != 0:
            raise YazaCoreError("HTML escape failed")
        return _consume_owned_str(lib, out_p, out_l)

    @staticmethod
    def canonicalize_path(raw_path: str) -> str:
        lib = get_core_lib()
        rb = raw_path.encode("utf-8")
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        if lib.yaza_core_v1_canonicalize_path(rb, len(rb), ctypes.byref(out_p), ctypes.byref(out_l)) != 0:
            raise YazaCoreError("Path traversal or invalid escape rejected")
        return _consume_owned_str(lib, out_p, out_l)

    @staticmethod
    def is_reserved_ip(ip_str: str) -> bool:
        lib = get_core_lib()
        ib = ip_str.encode("utf-8")
        rc = lib.yaza_core_v1_ssrf_is_reserved_ip(ib, len(ib))
        if rc < 0:
            raise ValueError(f"Invalid IP address: {ip_str}")
        return rc == 1


class YazaModule:
    def __init__(self, shared_lib_path: str):
        self._lib = get_core_lib()
        self._handle = self._lib.yaza_core_v1_module_open(os.path.abspath(shared_lib_path).encode("utf-8"))
        if not self._handle:
            raise YazaCoreError(f"Failed to open compiled YAZA shared library: {shared_lib_path}")

    def call_request(self, fn_name: str, *inputs: str) -> str:
        if not self._handle:
            raise YazaCoreError("YazaModule is closed")
        enc_inputs = [s.encode("utf-8") for s in inputs]
        count = len(enc_inputs)
        arr_t = ctypes.c_char_p * max(1, count)
        len_t = ctypes.c_size_t * max(1, count)
        ptrs = arr_t(*enc_inputs) if count else None
        lens = len_t(*(len(b) for b in enc_inputs)) if count else None
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        app_status = ctypes.c_int32()
        rc = self._lib.yaza_core_v1_module_call_request(
            self._handle, fn_name.encode("utf-8"), ptrs, lens, count,
            ctypes.byref(out_p), ctypes.byref(out_l), ctypes.byref(app_status)
        )
        out_str = _consume_owned_str(self._lib, out_p, out_l)
        if rc != 0:
            err = self._lib.yaza_core_v1_module_last_error(self._handle)
            raise YazaCoreError(out_str or (err.decode("utf-8") if err else "Module call failed"))
        return out_str

    def call_number(self, fn_name: str, *args: int) -> int:
        if not self._handle:
            raise YazaCoreError("YazaModule is closed")
        count = len(args)
        arr = (ctypes.c_int64 * count)(*args) if count else None
        out_val = ctypes.c_int64()
        rc = self._lib.yaza_core_v1_module_call_number(
            self._handle, fn_name.encode("utf-8"), arr, count, ctypes.byref(out_val)
        )
        if rc != 0:
            err = self._lib.yaza_core_v1_module_last_error(self._handle)
            raise YazaCoreError(err.decode("utf-8") if err else "Numeric module call failed")
        return int(out_val.value)

    def close(self) -> None:
        if getattr(self, "_handle", None):
            self._lib.yaza_core_v1_module_close(self._handle)
            self._handle = None

    def __del__(self) -> None:
        self.close()
