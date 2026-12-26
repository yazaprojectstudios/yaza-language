/*
 * Fuzz harness for YAZA CRC-32C, CRC-32 IEEE slicing-by-8, YDBv1 checksum, SHA-256, and HMAC-SHA256.
 * Supports both -DYAZA_LIBFUZZER (LLVMFuzzerTestOneInput) and standalone deterministic mutator.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yaza_runtime_v1.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size > 65536) return 0;
    void *scope = yaza_rt_v1_scope_enter(1048576);
    if (scope == NULL) return 0;

    uint64_t c1 = yaza_bytes_v1_crc32c(data, (uint64_t)size);
    uint64_t c2 = yaza_bytes_v1_crc32_ieee(data, (uint64_t)size);
    uint64_t c3 = yaza_bytes_v1_ydbv1_checksum(data, (uint64_t)size);
    if (size >= 4) {
        size_t zoff = (size_t)(data[0] % size);
        size_t zlen = (size_t)(data[1] % (size - zoff));
        (void)yaza_bytes_v1_crc32c_zeroed_range(data, (uint64_t)size, (int64_t)zoff, (int64_t)zlen);
        (void)yaza_bytes_v1_ydbv1_checksum_zeroed_range(data, (uint64_t)size, (int64_t)zoff, (int64_t)zlen);
    }

    YazaBytesV1 out;
    memset(&out, 0, sizeof(out));
    yaza_crypto_v1_sha256(data, (uint64_t)size, &out);
    if (size >= 2) {
        size_t klen = size / 2;
        yaza_crypto_v1_hmac_sha256(data, (uint64_t)klen, data + klen, (uint64_t)(size - klen), &out);
    }
    (void)(c1 ^ c2 ^ c3);
    (void)yaza_rt_v1_scope_leave(scope);
    return 0;
}

#if !defined(YAZA_LIBFUZZER)
static uint64_t rng_state = 0xd1b54a32d192ed03ULL;
static uint64_t xorshift64(void) {
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

int main(int argc, char **argv) {
    size_t iterations = 50000;
    if (argc > 1) iterations = (size_t)strtoull(argv[1], NULL, 10);
    uint8_t buf[4096];
    for (size_t i = 0; i < iterations; ++i) {
        size_t len = (i < 64) ? i : (size_t)(xorshift64() % sizeof(buf));
        for (size_t j = 0; j < len; ++j) buf[j] = (uint8_t)(xorshift64() & 0xffU);
        (void)LLVMFuzzerTestOneInput(buf, len);
    }
    printf("fuzz_bytes_crc_crypto: PASS (%zu iterations, 0 crashes)\n", iterations);
    return 0;
}
#endif
