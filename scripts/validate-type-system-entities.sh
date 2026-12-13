#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
LLVM_COMPILER=${YAZA_LLVM_BIN:-"$PROJECT_DIR/build/yaza-llvm"}

if [ ! -x "$LLVM_COMPILER" ]; then
  printf 'error: LLVM compiler is not executable: %s\n' "$LLVM_COMPILER" >&2
  exit 127
fi

OUT_DIR=${TMPDIR:-/tmp}
BIN="$OUT_DIR/yaza-type-system-entities-smoke"

printf '==> Compiling explicit-width type + entity smoke...\n'
"$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-entities-smoke.yz" -o "$BIN" >/dev/null
"$BIN" >/dev/null
printf '  [PASS] type-system-entities-smoke.yz\n'
rm -f "$BIN"

printf '==> Compiling bounded-width range smoke...\n'
"$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-range-check.yz" -o "$BIN" >/dev/null
"$BIN" >/dev/null
printf '  [PASS] type-system-range-check.yz\n'
rm -f "$BIN"

printf '==> Compiling imported @table shape smoke...\n'
"$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-entity-module-smoke.yz" -o "$BIN" >/dev/null
"$BIN" >/dev/null
printf '  [PASS] type-system-entity-module-smoke.yz\n'
rm -f "$BIN"

printf '==> Compiling enum payload match smoke...\n'
"$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-enum-payload.yz" -o "$BIN" >/dev/null
"$BIN" >/dev/null
printf '  [PASS] type-system-enum-payload.yz\n'
rm -f "$BIN"

printf '==> Compiling Int32 literal smoke...\n'
"$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-int32-literal.yz" -o "$BIN" >/dev/null
"$BIN" >/dev/null
printf '  [PASS] type-system-int32-literal.yz\n'
rm -f "$BIN"

YAZABASE_CLI=${YAZABASE_BIN:-"$PROJECT_DIR/build/yazabase-cli"}
if [ -x "$YAZABASE_CLI" ]; then
  printf '==> Running YazaBase db_insert round-trip...\n'
  rm -rf /tmp/yaza_type_system_entities_db
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-entities-db-smoke.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-entities-db-smoke.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_entities_db
  printf '==> Running YazaBase db_create_table attribute round-trip...\n'
  rm -rf /tmp/yaza_type_system_entities_ddl
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-entities-ddl.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-entities-ddl.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_entities_ddl
  printf '==> Running YazaBase variant column round-trip...\n'
  rm -rf /tmp/yaza_type_system_variant
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-variant-column.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-variant-column.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_variant
  printf '==> Running YazaBase Option column round-trip...\n'
  rm -rf /tmp/yaza_type_system_option
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-option-column.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-option-column.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_option
  printf '==> Running YazaBase enum alias round-trip...\n'
  rm -rf /tmp/yaza_type_system_enum
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-enum-alias.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-enum-alias.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_enum
  printf '==> Running YazaBase unknown variant text guard...\n'
  rm -rf /tmp/yaza_type_system_variant_text_fail
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-variant-text-fail.yz" -o "$BIN" >/dev/null
  status=0
  out=$(YAZABASE_BIN="$YAZABASE_CLI" "$BIN" 2>&1) || status=$?
  if [ "$status" -eq 0 ]; then
    printf 'error: unknown variant text did not stop the program, got:\n%s\n' "$out" >&2
    exit 1
  fi
  if ! printf '%s' "$out" | grep -F "does not match a case of variant 'UserRole'" >/dev/null; then
    printf 'error: expected variant text diagnostic, got:\n%s\n' "$out" >&2
    exit 1
  fi
  if printf '%s' "$out" | grep -F 'fell back to the first case' >/dev/null; then
    printf 'error: variant parser silently fell back to the first case:\n%s\n' "$out" >&2
    exit 1
  fi
  if printf '%s' "$out" | grep -F 'unexpected pass' >/dev/null; then
    printf 'error: variant parser continued past the unknown case:\n%s\n' "$out" >&2
    exit 1
  fi
  printf '  [PASS] type-system-variant-text-fail.yz -> "does not match a case of variant UserRole"\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_variant_text_fail
  printf '==> Running YazaBase @max bound enforcement...\n'
  rm -rf /tmp/yaza_type_system_entities_max
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-max-fail.yz" -o "$BIN" >/dev/null
  out=$(YAZABASE_BIN="$YAZABASE_CLI" "$BIN" 2>&1 || true)
  if ! printf '%s' "$out" | grep -F 'exceeds the declared @max(32) bound' >/dev/null; then
    printf 'error: expected @max runtime diagnostic, got:\n%s\n' "$out" >&2
    exit 1
  fi
  printf '  [PASS] type-system-max-fail.yz -> "exceeds the declared @max(32) bound"\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_entities_max
  printf '==> Running YazaBase @max enforcement on Option[Text]...\n'
  rm -rf /tmp/yaza_type_system_option_max
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-option-max-fail.yz" -o "$BIN" >/dev/null
  out=$(YAZABASE_BIN="$YAZABASE_CLI" "$BIN" 2>&1 || true)
  if ! printf '%s' "$out" | grep -F 'exceeds the declared @max(8) bound' >/dev/null; then
    printf 'error: expected Option[Text] @max runtime diagnostic, got:\n%s\n' "$out" >&2
    exit 1
  fi
  printf '  [PASS] type-system-option-max-fail.yz -> "exceeds the declared @max(8) bound"\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_option_max
  printf '==> Running YazaBase NOT NULL rejection...\n'
  rm -rf /tmp/yaza_type_system_not_null_fail
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-not-null-fail.yz" -o "$BIN" >/dev/null
  out=$(YAZABASE_BIN="$YAZABASE_CLI" "$BIN" 2>&1 || true)
  if ! printf '%s' "$out" | grep -F 'NOT NULL' >/dev/null; then
    printf 'error: expected NOT NULL diagnostic, got:\n%s\n' "$out" >&2
    exit 1
  fi
  printf '  [PASS] type-system-not-null-fail.yz -> "NOT NULL"\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_not_null_fail
  printf '==> Running YazaBase query builder round-trip...\n'
  rm -rf /tmp/yaza_query_builder
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-query-builder.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-query-builder.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_query_builder
  printf '==> Running YazaBase transaction rollback...\n'
  rm -rf /tmp/yaza_type_system_tx_rollback
  YAZA_STDLIB_DIR="$PROJECT_DIR/std" "$LLVM_COMPILER" build "$PROJECT_DIR/examples/type-system-transaction-rollback.yz" -o "$BIN" >/dev/null
  YAZABASE_BIN="$YAZABASE_CLI" "$BIN" >/dev/null
  printf '  [PASS] type-system-transaction-rollback.yz\n'
  rm -f "$BIN"
  rm -rf /tmp/yaza_type_system_tx_rollback
else
  printf '  [SKIP] YazaBase CLI not found; db_insert round-trip not executed\n'
fi

expect_failure() {
  fixture="$1"
  pattern="$2"
  out=$("$LLVM_COMPILER" build "$PROJECT_DIR/examples/$fixture" -o "$OUT_DIR/yaza-type-system-errors" 2>&1 || true)
  if ! printf '%s' "$out" | grep -F "$pattern" >/dev/null; then
    printf 'error: expected diagnostic "%s" in %s, got:\n%s\n' "$pattern" "$fixture" "$out" >&2
    exit 1
  fi
  printf '  [PASS] %s -> "%s"\n' "$fixture" "$pattern"
}

expect_runtime_failure() {
  fixture="$1"
  pattern="$2"
  if ! "$LLVM_COMPILER" build "$PROJECT_DIR/examples/$fixture" -o "$OUT_DIR/yaza-type-system-range" >/dev/null 2>&1; then
    printf 'error: %s did not compile\n' "$fixture" >&2
    exit 1
  fi
  out=$("$OUT_DIR/yaza-type-system-range" 2>&1 || true)
  if ! printf '%s' "$out" | grep -F "$pattern" >/dev/null; then
    printf 'error: expected runtime diagnostic "%s" in %s, got:\n%s\n' "$pattern" "$fixture" "$out" >&2
    exit 1
  fi
  rm -f "$OUT_DIR/yaza-type-system-range"
  printf '  [PASS] %s -> "%s"\n' "$fixture" "$pattern"
}

rm -f "$OUT_DIR/yaza-type-system-errors"
printf '==> Testing bounded-width range enforcement at runtime...\n'
expect_runtime_failure "type-system-range-fail.yz" 'U8 value out of range'
expect_runtime_failure "type-system-shape-range-fail.yz" 'U8 value out of range'
expect_runtime_failure "type-system-set-range-fail.yz" 'U8 value out of range'
expect_runtime_failure "type-system-param-range-fail.yz" 'U8 value out of range'
expect_runtime_failure "type-system-field-set-range-fail.yz" 'U8 value out of range'

printf '==> Testing @max on in-memory field writes...\n'
expect_runtime_failure "type-system-field-set-max-fail.yz" 'exceeds the declared @max(8) bound'
expect_runtime_failure "type-system-option-set-max-fail.yz" 'exceeds the declared @max(6) bound'

printf '==> Testing query builder column-name guard...\n'
expect_runtime_failure "type-system-query-builder-column-fail.yz" 'must be a plain identifier'

printf '==> Testing negative entity diagnostics...\n'
expect_failure "type-system-entities-errors.yz" 'needs @table'
expect_failure "type-system-attribute-errors.yz" "unsupported shape field attribute '@primary'"
expect_failure "type-system-payload-variant-errors.yz" 'needs no payload to be a TEXT column'
expect_failure "type-system-payload-variant-read-errors.yz" 'needs no payload to be a TEXT column'
expect_failure "type-system-option-errors.yz" "does not support field 'payload' of type 'Option[Bytes]'"
expect_failure "type-system-int32-overflow.yz" 'Int32 literal 2147483648 is outside the range -2147483648 to 2147483647'

printf '==> Type system + entities validated successfully!\n'
