#include <assert.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern uint8_t KERNEL_BUF[256];

extern int64_t yaza_layout_gdt_size(void);
extern int64_t yaza_layout_gdt_align(void);
extern int64_t yaza_layout_gdt_off_base(void);
extern int64_t yaza_layout_mixed_size(void);
extern int64_t yaza_layout_mixed_off_b(void);
extern int64_t yaza_layout_mixed_off_c(void);
extern int64_t yaza_layout_mixed_off_d(void);
extern int64_t yaza_layout_cache_align(void);
extern int64_t yaza_check_stack_align64(void);
extern int64_t yaza_pack_gdt_check(uintptr_t dst_addr, int64_t limit, int64_t base);
extern int64_t yaza_mmio_roundtrip(uintptr_t addr);
extern int64_t yaza_asm_add42(int64_t x);
extern uintptr_t yaza_fill_static_buf(int64_t val);
extern void yaza_reset_counter(void);
extern void yaza_spinlock_inc(int64_t iters);
extern int64_t yaza_get_counter(void);

struct __attribute__((packed)) C_GdtDesc {
    uint16_t limit;
    uint64_t base;
};

struct C_MixedC {
    uint8_t a;
    uint32_t b;
    uint16_t c;
    uint64_t d;
};

static void *worker_fn(void *arg) {
    (void)arg;
    yaza_spinlock_inc(25000);
    return NULL;
}

int main(void) {
    /* 1. Layout parity with C ABI */
    assert(yaza_layout_gdt_size() == (int64_t)sizeof(struct C_GdtDesc));
    assert(yaza_layout_gdt_size() == 10);
    assert(yaza_layout_gdt_align() == 1);
    assert(yaza_layout_gdt_off_base() == (int64_t)offsetof(struct C_GdtDesc, base));
    assert(yaza_layout_gdt_off_base() == 2);

    assert(yaza_layout_mixed_size() == (int64_t)sizeof(struct C_MixedC));
    assert(yaza_layout_mixed_size() == 24);
    assert(yaza_layout_mixed_off_b() == (int64_t)offsetof(struct C_MixedC, b));
    assert(yaza_layout_mixed_off_c() == (int64_t)offsetof(struct C_MixedC, c));
    assert(yaza_layout_mixed_off_d() == (int64_t)offsetof(struct C_MixedC, d));

    assert(yaza_layout_cache_align() == 64);
    assert(yaza_check_stack_align64() == 0);

    /* 2. Packed write parity */
    struct C_GdtDesc gdt;
    memset(&gdt, 0, sizeof(gdt));
    int64_t sum = yaza_pack_gdt_check((uintptr_t)&gdt, 4095, 0x123456789ABCDEFLL);
    assert(gdt.limit == 4095);
    assert(gdt.base == 0x123456789ABCDEFULL);
    assert(sum == 4095LL + 0x123456789ABCDEFLL);

    /* 3. Volatile MMIO roundtrip */
    _Alignas(8) uint8_t mmio[64];
    memset(mmio, 0, sizeof(mmio));
    assert(yaza_mmio_roundtrip((uintptr_t)mmio) == 1);

    /* 4. Live inline asm */
    assert(yaza_asm_add42(100) == 142);
    assert(yaza_asm_add42(-42) == 0);

    /* 5. Static buffer + mem_zero */
    uintptr_t buf_addr = yaza_fill_static_buf(90);
    assert(buf_addr == (uintptr_t)KERNEL_BUF);
    assert(KERNEL_BUF[0] == 90);
    assert(KERNEL_BUF[1] == 91);
    assert(KERNEL_BUF[128] == 0);
    assert(KERNEL_BUF[255] == 97);

    /* 6. 4-thread atomic spinlock + fetch_add (4 * 25,000 = 100,000) */
    yaza_reset_counter();
    pthread_t th[4];
    for (int i = 0; i < 4; i++) assert(pthread_create(&th[i], NULL, worker_fn, NULL) == 0);
    for (int i = 0; i < 4; i++) assert(pthread_join(th[i], NULL) == 0);
    int64_t total = yaza_get_counter();
    assert(total == 100000);

    printf("FREESTANDING_LIVE_EXEC: PASS (gdt=10B/off=2, mixed=24B, align64=ok, mmio=ok, asm=142, static=ok, spinlock=%lld)\n", (long long)total);
    return 0;
}
