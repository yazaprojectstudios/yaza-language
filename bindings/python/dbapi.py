"""
PEP 249 DB-API 2.0 compliant driver for YazaBase (Full Engine Replacement mode).
Allows drop-in usage from standard Python libraries expecting DB-API 2.0 cursors,
positional `?` or `%s` placeholders, and transactional context managers.
"""

from __future__ import annotations

from typing import Any, Iterator, List, Optional, Sequence, Tuple

from yazabase import YazaBaseConnection, YazaBaseError

apilevel = "2.0"
threadsafety = 1
paramstyle = "qmark"

Error = YazaBaseError
DatabaseError = YazaBaseError


def _normalize_placeholders(sql: str) -> str:
    """Rewrite unquoted `%s` placeholders to YazaBase `?` placeholders."""
    out: List[str] = []
    i = 0
    n = len(sql)
    in_single = False
    in_double = False
    while i < n:
        ch = sql[i]
        if ch == "'" and not in_double:
            out.append(ch)
            if in_single and i + 1 < n and sql[i + 1] == "'":
                out.append("'")
                i += 2
                continue
            in_single = not in_single
        elif ch == '"' and not in_single:
            in_double = not in_double
            out.append(ch)
        elif not in_single and not in_double and ch == "%" and i + 1 < n and sql[i + 1] == "s":
            out.append("?")
            i += 2
            continue
        else:
            out.append(ch)
        i += 1
    return "".join(out)


class Cursor:
    def __init__(self, conn: "Connection"):
        self._conn = conn
        self._rows: List[Tuple[Any, ...]] = []
        self._pos = 0
        self.description: Optional[List[Tuple[str, None, None, None, None, None, None]]] = None
        self.rowcount: int = -1
        self.arraysize: int = 1

    def execute(self, operation: str, parameters: Optional[Sequence[Any]] = None) -> "Cursor":
        if self._conn._closed:
            raise Error("Cannot operate on a closed database connection.")
        sql = _normalize_placeholders(operation)
        dict_rows = self._conn._native.execute(sql, parameters)
        self._pos = 0
        if not dict_rows:
            self._rows = []
            self.description = None
            self.rowcount = 0
            return self
        cols = list(dict_rows[0].keys())
        self.description = [(c, None, None, None, None, None, None) for c in cols]
        self._rows = [tuple(r.get(c) for c in cols) for r in dict_rows]
        self.rowcount = len(self._rows)
        return self

    def executemany(self, operation: str, seq_of_parameters: Sequence[Sequence[Any]]) -> "Cursor":
        total = 0
        for params in seq_of_parameters:
            self.execute(operation, params)
            if self.rowcount > 0:
                total += self.rowcount
        self.rowcount = total
        return self

    def fetchone(self) -> Optional[Tuple[Any, ...]]:
        if self._pos >= len(self._rows):
            return None
        row = self._rows[self._pos]
        self._pos += 1
        return row

    def fetchmany(self, size: Optional[int] = None) -> List[Tuple[Any, ...]]:
        count = self.arraysize if size is None else size
        if count <= 0:
            return []
        chunk = self._rows[self._pos : self._pos + count]
        self._pos += len(chunk)
        return chunk

    def fetchall(self) -> List[Tuple[Any, ...]]:
        rest = self._rows[self._pos :]
        self._pos = len(self._rows)
        return rest

    def close(self) -> None:
        self._rows = []

    def __iter__(self) -> Iterator[Tuple[Any, ...]]:
        return self

    def __next__(self) -> Tuple[Any, ...]:
        row = self.fetchone()
        if row is None:
            raise StopIteration
        return row


class Connection:
    def __init__(self, dir_path: str, db_name: str = "main", cli_path: Optional[str] = None):
        self._native = YazaBaseConnection(dir_path, db_name, cli_path)
        self._closed = False
        self._in_tx = False

    def cursor(self) -> Cursor:
        if self._closed:
            raise Error("Cannot create cursor on closed connection.")
        return Cursor(self)

    def begin(self) -> None:
        if not self._in_tx:
            self._native.execute("BEGIN TRANSACTION;")
            self._in_tx = True

    def commit(self) -> None:
        if self._in_tx:
            self._native.execute("COMMIT;")
            self._in_tx = False

    def rollback(self) -> None:
        if self._in_tx:
            self._native.execute("ROLLBACK;")
            self._in_tx = False

    def close(self) -> None:
        if not self._closed:
            self._native.close()
            self._closed = True

    def __enter__(self) -> "Connection":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        try:
            if exc_type is not None and self._in_tx:
                self.rollback()
            elif self._in_tx:
                self.commit()
        finally:
            self.close()


def connect(dir_path: str, db_name: str = "main", cli_path: Optional[str] = None) -> Connection:
    return Connection(dir_path, db_name, cli_path)
