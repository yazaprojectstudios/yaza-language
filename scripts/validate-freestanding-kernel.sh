#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
YAZA="$PROJECT_DIR/build/yaza"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/yaza-freestanding.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

if [ ! -x "$YAZA" ]; then
    echo "error: compiler not found: $YAZA" >&2
    exit 127
fi

echo "==> Freestanding Gate 1: x86_64-unknown-none-elf kernel object"
"$YAZA" build --freestanding --target-triple x86_64-unknown-none-elf --emit-obj -mno-red-zone -mgeneral-regs-only --release \
    "$PROJECT_DIR/tests/audit/freestanding_kernel_x86_64.yz" -o "$WORK/kernel_x86_64.o"
FILE_X86=$(file "$WORK/kernel_x86_64.o")
echo "  file: $FILE_X86"
printf '%s' "$FILE_X86" | grep -q "ELF 64-bit LSB relocatable, x86-64"
UNDEF_X86=$(nm -u "$WORK/kernel_x86_64.o" | tr -d '[:space:]')
if [ -n "$UNDEF_X86" ]; then
    echo "FAIL: x86_64 freestanding object has undefined symbols: $UNDEF_X86" >&2
    exit 1
fi
SECS_X86=$(objdump -h "$WORK/kernel_x86_64.o")
printf '%s' "$SECS_X86" | grep -q '\.text\.boot'
printf '%s' "$SECS_X86" | grep -q '\.multiboot'
printf '%s' "$SECS_X86" | grep -q '\.bss\.stack'
DIS_X86=$(objdump -d "$WORK/kernel_x86_64.o")
for ins in "cli" "hlt" "outb" "inb" "cr3" "lock" "cmpxchg"; do
    printf '%s' "$DIS_X86" | grep -q "$ins" || { echo "FAIL: x86_64 missing instruction '$ins'" >&2; exit 1; }
done
printf '%s' "$DIS_X86" | grep -Eq 'mfence|orl[[:space:]]+\$0x0,[[:space:]]*\(%rsp\)' || { echo "FAIL: x86_64 missing seq_cst fence (mfence or lock orl \$0x0, (%rsp))" >&2; exit 1; }
if printf '%s' "$DIS_X86" | grep -Eq '%(xmm|ymm|zmm|mm)[0-9]+'; then
    echo "FAIL: x86_64 kernel emitted SIMD/XMM register under -mgeneral-regs-only!" >&2
    exit 1
fi
if printf '%s' "$DIS_X86" | grep -Eq -e '-[0-9]+\(%rsp\)|-0x[0-9a-f]+\(%rsp\)'; then
    echo "FAIL: x86_64 kernel used red zone below %rsp under -mno-red-zone!" >&2
    exit 1
fi
echo "  [PASS] x86_64 freestanding ELF: 0 undef syms, 0 XMM/MMX, 0 red-zone, sections & asm verified"

echo "==> Freestanding Gate 2: aarch64-unknown-none-elf kernel object"
"$YAZA" build --freestanding --target-triple aarch64-unknown-none-elf --emit-obj -mgeneral-regs-only --release \
    "$PROJECT_DIR/tests/audit/freestanding_kernel_aarch64.yz" -o "$WORK/kernel_aarch64.o"
FILE_ARM=$(file "$WORK/kernel_aarch64.o")
echo "  file: $FILE_ARM"
printf '%s' "$FILE_ARM" | grep -q "ELF 64-bit LSB relocatable, ARM aarch64"
UNDEF_ARM=$(nm -u "$WORK/kernel_aarch64.o" | tr -d '[:space:]')
if [ -n "$UNDEF_ARM" ]; then
    echo "FAIL: aarch64 freestanding object has undefined symbols: $UNDEF_ARM" >&2
    exit 1
fi
SECS_ARM=$(objdump -h "$WORK/kernel_aarch64.o")
printf '%s' "$SECS_ARM" | grep -q '\.text\.boot'
printf '%s' "$SECS_ARM" | grep -q '\.bss\.stack'
DIS_ARM=$(objdump -d "$WORK/kernel_aarch64.o")
for ins in "mrs" "dsb" "isb" "wfi"; do
    printf '%s' "$DIS_ARM" | grep -q "$ins" || { echo "FAIL: aarch64 missing instruction '$ins'" >&2; exit 1; }
done
if printf '%s' "$DIS_ARM" | grep -Eq '(^|[[:space:],])[vqds]([0-9]|[12][0-9]|3[01])([,[:space:]]|$|\.)'; then
    echo "FAIL: aarch64 kernel emitted FP/NEON register under -mgeneral-regs-only!" >&2
    exit 1
fi
echo "  [PASS] aarch64 freestanding ELF: 0 undef syms, 0 FP/NEON, sections & asm verified"

echo "==> Freestanding Gate 3: Live hardware execution linked with ZERO YAZA runtime"
"$YAZA" build --freestanding --emit-obj --release \
    "$PROJECT_DIR/tests/audit/freestanding_live_exec.yz" -o "$WORK/live.o"
UNDEF_LIVE=$(nm -u "$WORK/live.o" | tr -d '[:space:]')
if [ -n "$UNDEF_LIVE" ]; then
    echo "FAIL: live freestanding object has undefined symbols: $UNDEF_LIVE" >&2
    exit 1
fi
clang -O2 -pthread "$PROJECT_DIR/tests/audit/freestanding_live_harness.c" "$WORK/live.o" -o "$WORK/live_exec"
"$WORK/live_exec"
clang -O1 -g -fsanitize=address,undefined -pthread "$PROJECT_DIR/tests/audit/freestanding_live_harness.c" "$WORK/live.o" -o "$WORK/live_exec_asan"
"$WORK/live_exec_asan"

echo "==> Freestanding Gate 4: Negative compile-time diagnostics"
expect_fail() {
    label="$1"
    code="$2"
    f="$WORK/neg.yz"
    printf '%s\n' "$code" > "$f"
    if "$YAZA" check --freestanding "$f" >/dev/null 2>&1; then
        echo "FAIL: negative gate '$label' unexpectedly passed!" >&2
        exit 1
    fi
    echo "  [PASS] rejected: $label"
}

expect_fail "hosted say" 'fn k() -> Unit:
    say "hi"'
expect_fail "hosted arena_scope" 'fn k() -> Unit:
    arena_scope 1024:
        let x: Number = 1'
expect_fail "hosted List alloc" 'fn k() -> Number:
    let l: List[Number] = List[Number]()
    return 0'
expect_fail "invalid atomic_load order" 'fn k(a: Number) -> Number:
    return atomic_load_u64(a, "release")'
expect_fail "invalid atomic_fence order" 'fn k() -> Unit:
    atomic_fence("relaxed")'
expect_fail "non-power-of-two align" '@align(3)
shape BadAlign:
    x: U64'

echo "validate-freestanding-kernel: PASS"
