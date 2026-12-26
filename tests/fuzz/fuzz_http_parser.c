/*
 * Fuzz harness for YAZA HTTP parser, HTML escaper, and JSON escaper.
 * Supports both -DYAZA_LIBFUZZER (LLVMFuzzerTestOneInput) and standalone deterministic mutator.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yaza_runtime_v1.h"

extern YazaTextV1 *yaza_rt_v1_json_escape_fast(const YazaTextV1 *raw);
extern YazaTextV1 *yaza_rt_v1_html_escape_fast(const YazaTextV1 *raw);
extern int32_t yaza_rt_v1_http_wants_close(const unsigned char *data, uint64_t length);
extern int32_t yaza_rt_v1_http_parse_meta(const YazaBytesV1 *raw, int64_t require_complete, void **out_list, char **out_error);
extern int32_t yaza_rt_v1_html_escape_strict(const YazaTextV1 *raw, uint64_t *out_text_bits, char **out_error);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size > 65536) return 0;
    void *scope = yaza_rt_v1_scope_enter(1048576);
    if (scope == NULL) return 0;

    YazaTextV1 txt;
    txt.data = (const unsigned char *)data;
    txt.length = (uint64_t)size;

    YazaBytesV1 raw;
    raw.data = (unsigned char *)(uintptr_t)data;
    raw.length = (uint64_t)size;

    (void)yaza_rt_v1_http_wants_close(data, (uint64_t)size);
    (void)yaza_rt_v1_json_escape_fast(&txt);
    (void)yaza_rt_v1_html_escape_fast(&txt);

    void *meta_out = NULL;
    char *err_msg = NULL;
    (void)yaza_rt_v1_http_parse_meta(&raw, 0, &meta_out, &err_msg);

    uint64_t esc_bits = 0;
    err_msg = NULL;
    (void)yaza_rt_v1_html_escape_strict(&txt, &esc_bits, &err_msg);

    (void)yaza_rt_v1_scope_leave(scope);
    return 0;
}

#if !defined(YAZA_LIBFUZZER)
static uint64_t rng_state = 0x9e3779b97f4a7c15ULL;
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
    static const char *seeds[] = {
        "GET /api/items?a=1 HTTP/1.1\r\nHost: localhost\r\nConnection: keep-alive\r\n\r\n",
        "POST /login HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\nhello",
        "<script>alert(1)</script>\"'&`\\",
        "{\"key\":\"val\n\t\r\\\"\x01\x7f\"}",
        "GET /\r\n\r\n",
        ""
    };
    const size_t seed_count = sizeof(seeds) / sizeof(seeds[0]);
    uint8_t buf[2048];
    for (size_t i = 0; i < iterations; ++i) {
        const char *s = seeds[i % seed_count];
        size_t len = strlen(s);
        memcpy(buf, s, len);
        uint64_t flips = 1 + (xorshift64() % 12);
        if (i >= seed_count) {
            if ((xorshift64() % 4) == 0) {
                len = (size_t)(xorshift64() % 512);
                for (size_t j = 0; j < len; ++j) buf[j] = (uint8_t)(xorshift64() & 0xffU);
            } else {
                for (uint64_t f = 0; f < flips && len > 0; ++f) {
                    size_t pos = (size_t)(xorshift64() % len);
                    buf[pos] = (uint8_t)(xorshift64() & 0xffU);
                }
                if ((xorshift64() % 3) == 0 && len < sizeof(buf) - 16) {
                    size_t extra = (size_t)(xorshift64() % 16);
                    for (size_t e = 0; e < extra; ++e) buf[len++] = (uint8_t)(xorshift64() & 0xffU);
                }
            }
        }
        (void)LLVMFuzzerTestOneInput(buf, len);
    }
    printf("fuzz_http_parser: PASS (%zu iterations, 0 crashes)\n", iterations);
    return 0;
}
#endif
