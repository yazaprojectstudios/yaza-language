# Type System & Entity Attributes

YAZA accepts named integer and floating-point widths in every type position:
shape fields, parameters, return types, and local annotations.

## Explicit-width types

| Declaration | Stored as | Notes |
| :--- | :--- | :--- |
| `Byte`, `U8`, `U16`, `U32`, `U64`, `USize` | `Number` (`i64`) | Unsigned intent, 64-bit storage. |
| `I8`, `I16`, `I64`, `Int64` | `Number` (`i64`) | Signed 64-bit storage. |
| `I32` | `Int32` (`i32`) | An integer literal in the Int32 range assigns directly. Convert values with `int32_from_number` / `number_from_int32`. |
| `F32`, `F64`, `Float` | `Float64` (`double`) | IEEE 754 double. |
| `Text`, `Boolean`, `Bytes` | unchanged | Core types. |

The width names are aliases: they type-check and lower through the canonical
type, so `Option[U8]`, `List[U16]`, and `Result[I64, Text]` work the same way.
`I32` stays a distinct type because the runtime keeps a real `i32` slot.

```yaza
shape Metrics:
    hits: U64
    level: U8
    ratio: F32
    age: I32
```

## Shape attributes

```yaza
@table("users")
shape UserRow:
    @pk
    @max(36)
    id: Text
    @unique
    @max(32)
    username: Text
    @index
    email: Text
    @default(0)
    wallet: U64
```

| Attribute | Position | Meaning |
| :--- | :--- | :--- |
| `@table("name")` | before `shape` | Physical table name. Enables `db_insert`. |
| `@pk` | field | Primary key marker. |
| `@unique` | field | Unique column marker. |
| `@index` | field | Indexed column marker. |
| `@max(N)` | field | Maximum length in characters for `Text`. |
| `@default(value)` | field | Default literal for DDL generation. |

Unknown attributes stop compilation with a parser diagnostic.

## Insert without SQL

```yaza
fn insert_user(conn: YazaBaseConnection, row: UserRow) -> Result[Number, Text]:
    return db_insert(conn, row)
```

`db_insert` reads the `@table` name and every field of the row shape. It builds
`INSERT INTO users (id, username, email, ...) VALUES (?, ?, ?, ...)` and binds
each field as a typed parameter (`text:`, `bigint:`, `float:`, `bool:`, `null`
for `Option` fields). No table name or column list is written at the call site.

A shape without `@table` fails with:

```
YIR type check: shape 'PlainRow' needs @table("...") before db_insert
```

## Bounded widths

`U8`, `U16`, `U32`, `I8`, `I16`, and `F32` keep their storage size but carry a
range. Every value that enters a bounded binding is checked at runtime and stops
the program when it is outside the range:

- `U8`/`Byte`: 0 to 255
- `U16`: 0 to 65535
- `U32`: 0 to 4294967295
- `I8`: -128 to 127
- `I16`: -32768 to 32767
- `F32`: finite values between -3.4028234663852886e38 and 3.4028234663852886e38

`I32` is not a bounded-width alias, but an integer literal that targets an
`I32` binding, field, or parameter must be inside -2147483648 to 2147483647.
A literal outside that range stops compilation:

```
YIR type check: Int32 literal 2147483648 is outside the range -2147483648 to 2147483647
```

The check runs on typed `let`/`var` bindings, on every shape constructor argument, on later `set` assignments to a bounded variable, on every argument passed to a bounded function parameter, and on `set row.field = value` writes to a bounded shape field (nested paths included). An `F32` binding accepts both `Number` and `Float64` values.

## DDL from attributes

`db_create_table[Shape](conn)` builds `CREATE TABLE` from the shape and its
attributes:

| Attribute | Effect |
| --- | --- |
| `@table("name")` | Table name. Required. |
| `@pk` | `PRIMARY KEY` on the column. |
| `@unique` | `UNIQUE` on the column. |
| `@index` | `CREATE INDEX` statement after the table. |
| `@default(v)` | `DEFAULT v` on the column. |
| `@max(n)` | Rejects longer `Text` values on `db_insert`, `db_update`, and `set row.field = value`. |
| (automatic) | A field whose type is not `Option[T]` is declared `NOT NULL`, so the database rejects a `NULL` the shape cannot read back. |

## Write helpers

| Call | SQL built |
| --- | --- |
| `db_insert(conn, row)` | `INSERT INTO table (cols) VALUES (@cols)` |
| `db_update(conn, row)` | `UPDATE table SET col = @col, ... WHERE pk = @pk` |
| `db_delete[Shape](conn, pk)` | `DELETE FROM table WHERE pk = @pk` |
| `db_create_table[Shape](conn)` | `CREATE TABLE table (...)` and its indexes |

All four read the table name and columns from the shape. You never write `INSERT
INTO` or the table name at the call site.

## Query builder

`std/db/query` builds a typed SELECT without a SQL string. `db_from[Shape]()`
reads the table name and the column list from the shape and its `@table`
attribute:

```yaza
use "std/db/query"

let q: DbQuery = db_from[Product]()
let filtered: DbQuery = q_where_eq_text(q, "category", "book")
let sorted: DbQuery = q_order_by(filtered, "price_minor DESC")
let page: DbQuery = q_limit(sorted, 20)
let rows: Result[List[Product], Text] = db_exec_query[Product](conn, page)
```

| Call | Effect |
| --- | --- |
| `db_from[Shape]()` | `SELECT <shape cols> FROM <@table name>` |
| `q_where_eq_text(q, col, value)` | `col = ?` with a `Text` value |
| `q_where_eq_number(q, col, value)` | `col = ?` with a `Number` value |
| `q_where_gt` / `q_where_lt` | `col > ?` / `col < ?` with a `Number` value |
| `q_where_eq_bool(q, col, value)` | `col = ?` with a `Boolean` value |
| `q_where_like(q, col, pattern)` | `col LIKE ?` with a `Text` pattern |
| `q_order_by(q, order)` | Appends `ORDER BY`; call it before `q_limit` |
| `q_limit(q, count)` | Appends `LIMIT` |
| `db_exec_query[Shape](conn, q)` | Binds the values and maps rows with `from_row[Shape]` |

Conditions join with `AND`. Every value is a bind parameter, and column and
ORDER BY text accept plain identifiers only, so a value cannot change the
query shape. Call `q_order_by` before `q_limit`.

## Transactions

`yazabase_begin(conn)`, `yazabase_commit(conn)`, and `yazabase_rollback(conn)`
wrap several `db_insert`/`db_update` calls in one transaction: a later failure
rolls back the earlier writes. Aliases `yazabase_begin_transaction`,
`yazabase_commit_transaction`, `yazabase_rollback_transaction`, `yazabase_tx_begin`,
`yazabase_tx_commit`, `yazabase_tx_rollback`, `yazabase_transaction_begin`,
`yazabase_transaction_commit`, and `yazabase_transaction_rollback` are also provided.

Column types: `Text` → `TEXT`, `Number` → `BIGINT`, `Int32` → `INTEGER`,
`Float64` → `DOUBLE`, `Boolean` → `BOOLEAN`, `Bytes` → `BLOB`, and any variant
with no payload fields → `TEXT`. A variant column stores the case name, for
example `Seller`. A variant with payload fields is rejected by `db_create_table`
and `from_row` with: `a variant needs no payload to be a TEXT column`. `db_insert` and `db_update` write the case name, and a shape
read with `db_query_one`/`from_row` parses the case name back into the variant. The YazaBase engine has no `VARCHAR`, so
`@max(n)` is enforced by `db_insert`, `db_update`, and `set row.field = value`, not by the column type. It also applies to an `Option[Text]` field: a `some(...)` value is checked, and `none` stays `NULL`.

`enum` is an alias for `variant`. A declaration that starts with `enum Name:`
builds the same type, and `Name::Case` constructs its cases as usual.

`Option[T]` uses the column type of `T` and allows `NULL`. A read maps a `NULL`
cell to `none` and any other cell to `some(...)`. `from_row` and `db_query_one`
support `Option[Text]`, `Option[Number]`, `Option[Int32]`, `Option[Float64]`,
`Option[Boolean]`, and `Option[<variant without payload>]`. Any other payload
stops compilation:

```
YIR type check: from_row[BrokenRow] does not support field 'payload' of type 'Option[Bytes]'
```

## Validation

```sh
sh scripts/validate-type-system-entities.sh
```

The script builds and runs `examples/type-system-entities-smoke.yz` and
`examples/type-system-range-check.yz`. It also runs three YazaBase round-trips
when the YazaBase CLI is available: `db_insert` plus `db_query_one`
(`type-system-entities-db-smoke.yz`), `db_create_table` with `@pk`, `@unique`,
`@index`, `@max`, and `@default` (`type-system-entities-ddl.yz`), and the
`@max` bound failure (`type-system-max-fail.yz`).

It runs the query builder round-trip (`type-system-query-builder.yz`) and checks
that `type-system-query-builder-column-fail.yz` stops with
`must be a plain identifier`.

It then checks the runtime range traps `type-system-range-fail.yz`,
`type-system-shape-range-fail.yz`, `type-system-set-range-fail.yz`, and
`type-system-param-range-fail.yz`, and the negative fixtures
`type-system-entities-errors.yz` and `type-system-attribute-errors.yz`.

The DDL round-trip also covers `db_update(conn, row)` (updates every column
except `@pk`) and `db_delete[Shape](conn, pk_value)` (deletes by `@pk`).

The `enum` alias round-trip (`type-system-enum-alias.yz`) declares an `enum`,
creates its table, inserts a row, and reads the case back with `db_query_one`.
`type-system-enum-payload.yz` declares an `enum` with payload cases next to a
matching `variant`, then checks that construction and `match` give the same
result for empty, payload and shape-payload cases.

The Option round-trip (`type-system-option-column.yz`) inserts one row with
`some` values and one row with `none` values, reads both back through
`db_query_one`, and checks `from_row` directly against a `\N` (NULL) cell.
