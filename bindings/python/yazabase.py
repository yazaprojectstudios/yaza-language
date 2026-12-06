"""
YazaBase Python Driver — Native Embedded Database Engine (via libyaza_core persistent session pool).
Usable from FastAPI, Flask, Django, Data Science, and standard Python scripts.
"""

from __future__ import annotations

import ctypes
import json
import os
import re
import shutil
from typing import Any, Dict, List, Optional, Sequence

from yaza_core import YazaCoreError, _consume_owned_str, get_core_lib

_EXPLICIT_TYPE_RE = re.compile(
    r"^(boolean|smallint|integer|bigint|double|text|date|uuid|time|timestamp|timestamptz|null|decimal\(\d+,\d+\)):"
)


def _encode_param(val: Any) -> str:
    if val is None:
        return "null:text"
    if isinstance(val, bool):
        return f"boolean:{'true' if val else 'false'}"
    if isinstance(val, int):
        return f"integer:{val}" if -2147483648 <= val <= 2147483647 else f"bigint:{val}"
    if isinstance(val, float):
        return f"double:{val}"
    s = str(val)
    if _EXPLICIT_TYPE_RE.match(s):
        return s
    return f"text:{s}"


class YazaBaseError(YazaCoreError):
    pass


class YazaBaseConnection:
    def __init__(self, dir_path: str, db_name: str = "main", cli_path: Optional[str] = None):
        self.dir_path = os.path.abspath(dir_path)
        self.db_name = db_name
        self.cli_path = cli_path or self._find_cli()
        self._lib = get_core_lib()
        os.makedirs(self.dir_path, exist_ok=True)
        self._handle = self._lib.yaza_core_v1_db_open(
            self.cli_path.encode("utf-8"),
            self.dir_path.encode("utf-8"),
            self.db_name.encode("utf-8"),
        )
        if not self._handle:
            raise YazaBaseError("Failed to open native YazaBase handle")

    def _find_cli(self) -> str:
        candidates = [
            os.environ.get("YAZA_YAZABASE_BIN"),
            os.path.abspath(os.path.join(os.path.dirname(__file__), "../../build/yazabase-cli")),
            os.path.abspath(os.path.join(os.path.dirname(__file__), "../../build/yazabase")),
            "yazabase-cli",
            "yazabase",
            os.path.expanduser("~/.yaza/bin/yazabase"),
            "/usr/local/bin/yazabase",
        ]
        for c in candidates:
            if not c:
                continue
            resolved = shutil.which(c) or (os.path.isfile(c) and os.access(c, os.X_OK) and c)
            if resolved:
                return resolved
        return "yazabase-cli"

    def execute(self, sql: str, params: Optional[Sequence[Any]] = None) -> List[Dict[str, Any]]:
        if not self._handle:
            raise YazaBaseError("Database connection is closed")
        sql_bytes = sql.encode("utf-8")
        params_list = [_encode_param(p) for p in params] if params else []
        count = len(params_list)
        param_arr = (ctypes.c_char_p * count)(*(p.encode("utf-8") for p in params_list)) if count > 0 else None
        out_p = ctypes.c_void_p()
        out_l = ctypes.c_size_t()
        rc = self._lib.yaza_core_v1_db_query_json(
            self._handle,
            sql_bytes,
            len(sql_bytes),
            param_arr,
            count,
            ctypes.byref(out_p),
            ctypes.byref(out_l),
        )
        if rc != 0:
            if out_p.value:
                self._lib.yaza_core_v1_free(out_p.value)
            err = self._lib.yaza_core_v1_db_last_error(self._handle)
            msg = err.decode("utf-8") if err else "unknown error"
            raise YazaBaseError(f"SQL execution failed: {msg}")
        payload = json.loads(_consume_owned_str(self._lib, out_p, out_l))
        return payload.get("rows", [])

    def close(self) -> None:
        if getattr(self, "_handle", None):
            self._lib.yaza_core_v1_db_close(self._handle)
            self._handle = None

    def __enter__(self) -> "YazaBaseConnection":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def __del__(self) -> None:
        self.close()


def connect(dir_path: str, db_name: str = "main", cli_path: Optional[str] = None) -> YazaBaseConnection:
    return YazaBaseConnection(dir_path, db_name, cli_path)
