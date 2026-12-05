#include "yaza_runtime_v1.h"

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int connect_local(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    assert(inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) == 1);
    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    assert(rc == 0);
    return fd;
}

static void send_all(int fd, const char *s, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, s + sent, len - sent, 0);
        assert(n > 0);
        sent += (size_t)n;
    }
}

static size_t recv_until_contains(int fd, char *buf, size_t cap, const char *needle) {
    size_t total = 0;
    while (total + 1 < cap) {
        if (needle != NULL && total > 0) {
            buf[total] = '\0';
            if (strstr(buf, needle) != NULL) break;
        }
        ssize_t n = recv(fd, buf + total, cap - 1 - total, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    buf[total] = '\0';
    return total;
}

typedef struct WorkerCtx {
    int64_t srv;
    _Atomic int hold_slow_gate;
    _Atomic int slow_entered;
} WorkerCtx;

static void respond_wire(int64_t req_id, const char *hdr_and_body) {
    char *err = NULL;
    YazaBytesV1 wire;
    wire.data = (unsigned char *)hdr_and_body;
    wire.length = (uint64_t)strlen(hdr_and_body);
    int32_t ok = yaza_reactor_v1_req_respond(req_id, &wire, 0, &err);
    assert(ok == 1);
    assert(err == NULL);
}

static void *worker_fn(void *opaque) {
    WorkerCtx *w = (WorkerCtx *)opaque;
    for (;;) {
        char *err = NULL;
        int64_t req_id = 0;
        int32_t ok = yaza_reactor_v1_server_next_request(w->srv, 100, &req_id, &err);
        assert(ok == 1);
        if (req_id < 0) break;
        if (req_id == 0) continue;

        YazaBytesV1 raw = {NULL, 0};
        assert(yaza_reactor_v1_req_raw(req_id, &raw, &err) == 1);

        YazaBytesV1 ip = {NULL, 0};
        assert(yaza_reactor_v1_req_peer_ip_bytes(req_id, &ip, &err) == 1);
        assert(ip.length > 0);
        assert(strncmp((const char *)ip.data, "127.0.0.1", 9) == 0);

        char *req_str = (char *)malloc((size_t)raw.length + 1);
        assert(req_str != NULL);
        if (raw.length > 0) memcpy(req_str, raw.data, (size_t)raw.length);
        req_str[raw.length] = '\0';

        if (strncmp(req_str, "GET /hold", 9) == 0) {
            atomic_store(&w->slow_entered, 1);
            while (atomic_load(&w->hold_slow_gate) != 0) {
                (void)yaza_rt_v1_sleep_ms(5);
            }
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nHELD");
        } else if (strncmp(req_str, "HEAD /head", 10) == 0) {
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nHELLO");
        } else if (strncmp(req_str, "POST /chunked", 13) == 0) {
            assert(strstr(req_str, "Content-Length: 11\r\n") != NULL);
            assert(strstr(req_str, "hello world") != NULL);
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 7\r\n\r\nCHUNKOK");
        } else if (strncmp(req_str, "POST /expect", 12) == 0) {
            assert(strstr(req_str, "abc123") != NULL);
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\nEXP100");
        } else if (strncmp(req_str, "GET /one", 8) == 0) {
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nONE");
        } else if (strncmp(req_str, "GET /two", 8) == 0) {
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nTWO");
        } else {
            respond_wire(req_id, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK");
        }
        free(req_str);
    }
    return NULL;
}

static void test_ttl_cache_and_sync_handles(void) {
    YazaTextV1 k = {(const unsigned char *)"k1", 2};
    YazaTextV1 v = {(const unsigned char *)"val1", 4};
    assert(yaza_rt_v1_ttl_cache_set(&k, &v, 5000) == 1);
    YazaTextV1 *got = yaza_rt_v1_ttl_cache_get(&k);
    assert(got != NULL && got->length == 4 && memcmp(got->data, "val1", 4) == 0);
    assert(yaza_rt_v1_ttl_cache_remove(&k) == 1);
    assert(yaza_rt_v1_ttl_cache_get(&k) == NULL);

    YazaTextV1 k2 = {(const unsigned char *)"k2", 2};
    assert(yaza_rt_v1_ttl_cache_set(&k2, &v, 20) == 1);
    (void)yaza_rt_v1_sleep_ms(35);
    assert(yaza_rt_v1_ttl_cache_get(&k2) == NULL);

    int64_t ah = yaza_rt_v1_atomic_handle_create(41);
    assert(ah != 0);
    assert(yaza_rt_v1_atomic_handle_add(ah, 1) == 42);
    assert(yaza_rt_v1_atomic_handle_destroy(ah) == 1);
    assert(yaza_rt_v1_atomic_handle_destroy(ah) == 0);

    int64_t ch = yaza_rt_v1_channel_create(4);
    assert(ch != 0);
    assert(yaza_rt_v1_channel_send(ch, 99) == 1);
    int64_t cv = 0;
    assert(yaza_rt_v1_channel_recv(ch, &cv) == 1 && cv == 99);
    assert(yaza_rt_v1_channel_destroy(ch) == 1);
    assert(yaza_rt_v1_channel_destroy(ch) == 0);
}

typedef struct RlThreadCtx {
    int64_t rl;
    int tid;
    _Atomic int allowed_total;
} RlThreadCtx;

static void *rl_worker(void *arg) {
    RlThreadCtx *ctx = (RlThreadCtx *)arg;
    for (int i = 0; i < 60; i++) {
        char buf[32];
        int len = snprintf(buf, sizeof(buf), "k-%d-%d", ctx->tid, i % 20);
        YazaTextV1 k = {(const unsigned char *)buf, (uint64_t)len};
        int64_t rc = yaza_rt_v1_rate_limit_allow(ctx->rl, &k, 1);
        if (rc >= 0) atomic_fetch_add(&ctx->allowed_total, 1);
    }
    return NULL;
}

static void test_ssrf_and_rate_limiter(void) {
    struct sockaddr_in a4;
    memset(&a4, 0, sizeof(a4));
    a4.sin_family = AF_INET;
    assert(inet_pton(AF_INET, "127.0.0.1", &a4.sin_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a4) == 1);
    assert(inet_pton(AF_INET, "169.254.169.254", &a4.sin_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a4) == 1);
    assert(inet_pton(AF_INET, "10.12.0.5", &a4.sin_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a4) == 1);
    assert(inet_pton(AF_INET, "172.16.0.1", &a4.sin_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a4) == 1);
    assert(inet_pton(AF_INET, "192.168.1.1", &a4.sin_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a4) == 1);
    assert(inet_pton(AF_INET, "1.1.1.1", &a4.sin_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a4) == 0);

    struct sockaddr_in6 a6;
    memset(&a6, 0, sizeof(a6));
    a6.sin6_family = AF_INET6;
    assert(inet_pton(AF_INET6, "::1", &a6.sin6_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a6) == 1);
    assert(inet_pton(AF_INET6, "::ffff:127.0.0.1", &a6.sin6_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a6) == 1);
    assert(inet_pton(AF_INET6, "::ffff:8.8.8.8", &a6.sin6_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a6) == 0);
    assert(inet_pton(AF_INET6, "2002:0a00:0001::1", &a6.sin6_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a6) == 1);
    assert(inet_pton(AF_INET6, "2606:4700:4700::1111", &a6.sin6_addr) == 1);
    assert(yaza_net_v1_sockaddr_is_reserved(&a6) == 0);

    int64_t rl = yaza_rt_v1_rate_limit_create(2, 1, 64);
    assert(rl > 0);
    YazaTextV1 k1 = {(const unsigned char *)"ip:1", 4};
    assert(yaza_rt_v1_rate_limit_allow(rl, &k1, 1) == 1);
    assert(yaza_rt_v1_rate_limit_allow(rl, &k1, 1) == 0);
    assert(yaza_rt_v1_rate_limit_allow(rl, &k1, 1) < 0);

    pthread_t th[4];
    RlThreadCtx ctx = {rl, 0, 0};
    for (int t = 0; t < 4; t++) {
        (void)pthread_create(&th[t], NULL, rl_worker, &ctx);
    }
    for (int t = 0; t < 4; t++) {
        (void)pthread_join(th[t], NULL);
    }
    assert(atomic_load(&ctx.allowed_total) > 0);
    assert(yaza_rt_v1_rate_limit_destroy(rl) == 1);
    assert(yaza_rt_v1_rate_limit_destroy(rl) == 0);
}

static void test_socket_limit_above_256(void) {
    char *err = NULL;
    int64_t handles[160];
    int64_t peers[160];
    for (int i = 0; i < 160; i++) {
        assert(yaza_net_v1_pair_create(&handles[i], &err) == 1);
        assert(yaza_net_v1_pair_peer(handles[i], &peers[i], &err) == 1);
    }
    for (int i = 0; i < 160; i++) {
        assert(yaza_net_v1_close(handles[i], &err) == 1);
        assert(yaza_net_v1_close(peers[i], &err) == 1);
    }
}

static void run_core_reactor_tests(void) {
    yaza_rt_v1_init();
    test_ttl_cache_and_sync_handles();
    test_ssrf_and_rate_limiter();
    test_socket_limit_above_256();

    YazaTextV1 host = {(const unsigned char *)"127.0.0.1", 9};
    char *err = NULL;
    int64_t srv = 0;
    assert(yaza_reactor_v1_server_create(&host, 0, 256, 2, &srv, &err) == 1);
    assert(yaza_reactor_v1_server_set_limits(srv, 64, 512, 2, 250, 2000, 100, &err) == 1);
    assert(yaza_reactor_v1_server_start(srv, &err) == 1);

    int64_t port = 0;
    assert(yaza_reactor_v1_server_port(srv, &port, &err) == 1 && port > 0);

    WorkerCtx wctx = {srv, ATOMIC_VAR_INIT(0), ATOMIC_VAR_INIT(0)};
    pthread_t workers[3];
    for (int i = 0; i < 3; i++) {
        assert(pthread_create(&workers[i], NULL, worker_fn, &wctx) == 0);
    }

    /* 1. Keep-alive + Pipelining */
    int fd1 = connect_local((int)port);
    const char *pipe_reqs = "GET /one HTTP/1.1\r\nHost: x\r\n\r\nGET /two HTTP/1.1\r\nHost: x\r\n\r\n";
    send_all(fd1, pipe_reqs, strlen(pipe_reqs));
    char buf[4096];
    recv_until_contains(fd1, buf, sizeof(buf), "TWO");
    assert(strstr(buf, "ONE") != NULL && strstr(buf, "TWO") != NULL);
    close(fd1);

    /* 2. Transfer-Encoding: chunked */
    int fd2 = connect_local((int)port);
    const char *chunk_req = "POST /chunked HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
    send_all(fd2, chunk_req, strlen(chunk_req));
    recv_until_contains(fd2, buf, sizeof(buf), "CHUNKOK");
    assert(strstr(buf, "CHUNKOK") != NULL);
    close(fd2);

    /* 3. Expect: 100-continue */
    int fd3 = connect_local((int)port);
    const char *exp_hdr = "POST /expect HTTP/1.1\r\nHost: x\r\nExpect: 100-continue\r\nContent-Length: 6\r\n\r\n";
    send_all(fd3, exp_hdr, strlen(exp_hdr));
    recv_until_contains(fd3, buf, sizeof(buf), "100 Continue\r\n\r\n");
    assert(strstr(buf, "100 Continue") != NULL);
    send_all(fd3, "abc123", 6);
    recv_until_contains(fd3, buf, sizeof(buf), "EXP100");
    assert(strstr(buf, "EXP100") != NULL);
    close(fd3);

    /* 4. HEAD body suppression */
    int fd4 = connect_local((int)port);
    const char *head_req = "HEAD /head HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n";
    send_all(fd4, head_req, strlen(head_req));
    recv_until_contains(fd4, buf, sizeof(buf), NULL);
    assert(strstr(buf, "Content-Length: 5") != NULL);
    assert(strstr(buf, "HELLO") == NULL);
    close(fd4);

    /* 5. Oversized header -> 431 */
    int fd5 = connect_local((int)port);
    char big_hdr[700];
    memset(big_hdr, 'A', 600);
    big_hdr[600] = '\0';
    char req431[800];
    snprintf(req431, sizeof(req431), "GET / HTTP/1.1\r\nHost: x\r\nX-Big: %s\r\n\r\n", big_hdr);
    send_all(fd5, req431, strlen(req431));
    recv_until_contains(fd5, buf, sizeof(buf), NULL);
    assert(strstr(buf, "431 ") != NULL);
    close(fd5);

    /* 6. Oversized body -> 413 */
    int fd6 = connect_local((int)port);
    const char *req413 = "POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 1024\r\n\r\n";
    send_all(fd6, req413, strlen(req413));
    recv_until_contains(fd6, buf, sizeof(buf), NULL);
    assert(strstr(buf, "413 ") != NULL);
    close(fd6);

    /* 7. Slowloris -> 408 */
    int fd7 = connect_local((int)port);
    send_all(fd7, "GET /slow", 9);
    recv_until_contains(fd7, buf, sizeof(buf), NULL);
    assert(strstr(buf, "408 ") != NULL);
    close(fd7);

    /* 8. max_in_flight=2 overload -> 503 Retry-After: 1 */
    atomic_store(&wctx.hold_slow_gate, 1);
    int hfd1 = connect_local((int)port);
    int hfd2 = connect_local((int)port);
    send_all(hfd1, "GET /hold HTTP/1.1\r\nHost: x\r\n\r\n", 31);
    send_all(hfd2, "GET /hold HTTP/1.1\r\nHost: x\r\n\r\n", 31);
    (void)yaza_rt_v1_sleep_ms(120);
    assert(atomic_load(&wctx.slow_entered) == 1);

    int fd8 = connect_local((int)port);
    send_all(fd8, "GET /overflow HTTP/1.1\r\nHost: x\r\n\r\n", 35);
    recv_until_contains(fd8, buf, sizeof(buf), NULL);
    assert(strstr(buf, "503 ") != NULL);
    assert(strstr(buf, "Retry-After: 1") != NULL);
    close(fd8);

    atomic_store(&wctx.hold_slow_gate, 0);
    recv_until_contains(hfd1, buf, sizeof(buf), "HELD");
    recv_until_contains(hfd2, buf, sizeof(buf), "HELD");
    close(hfd1);
    close(hfd2);

    YazaBytesV1 metrics = {NULL, 0};
    assert(yaza_reactor_v1_server_metrics_prom(srv, &metrics, &err) == 1);
    assert(metrics.length > 0);
    assert(strstr((const char *)metrics.data, "yaza_reactor_rejected_total{code=\"503\"} 1") != NULL);

    assert(yaza_reactor_v1_server_stop(srv, 2000, &err) == 1);
    for (int i = 0; i < 3; i++) {
        (void)pthread_join(workers[i], NULL);
    }
}

static void *qos_worker_fn(void *opaque) {
    WorkerCtx *w = (WorkerCtx *)opaque;
    for (;;) {
        char *err = NULL;
        int64_t req_id = 0;
        int32_t ok = yaza_reactor_v1_server_next_request(w->srv, 100, &req_id, &err);
        assert(ok == 1);
        if (req_id < 0) break;
        if (req_id == 0) continue;

        YazaBytesV1 raw = {NULL, 0};
        assert(yaza_reactor_v1_req_raw(req_id, &raw, &err) == 1);
        int64_t req_b = 0;
        int64_t ren_b = 0;
        int64_t work_u = 0;
        assert(yaza_reactor_v1_req_arena_budget(req_id, &req_b, &err) == 1);
        assert(yaza_reactor_v1_req_render_budget(req_id, &ren_b, &err) == 1);
        assert(yaza_reactor_v1_req_work_units(req_id, &work_u, &err) == 1);

        char *req_str = (char *)malloc((size_t)raw.length + 1);
        assert(req_str != NULL);
        if (raw.length > 0) memcpy(req_str, raw.data, (size_t)raw.length);
        req_str[raw.length] = '\0';

        if (strstr(req_str, "/api/v1/media/") != NULL || strstr(req_str, "/api/v1/imports/") != NULL) {
            if (strstr(req_str, "hold=1") != NULL) {
                atomic_store(&w->slow_entered, 1);
                while (atomic_load(&w->hold_slow_gate) != 0) {
                    (void)yaza_rt_v1_sleep_ms(5);
                }
            }
        }
        char body[128];
        int blen = snprintf(body, sizeof(body), "%lld:%lld:%lld",
            (long long)req_b, (long long)ren_b, (long long)work_u);
        assert(blen > 0);
        char wire[256];
        snprintf(wire, sizeof(wire),
            "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n%s", blen, body);
        respond_wire(req_id, wire);
        free(req_str);
    }
    return NULL;
}

static void test_rfc0013_qos_bulkheads(void) {
    YazaTextV1 host = {(const unsigned char *)"127.0.0.1", 9};
    char *err = NULL;
    int64_t srv = 0;
    assert(yaza_reactor_v1_server_create(&host, 0, 256, 2, &srv, &err) == 1);
    assert(yaza_reactor_v1_server_set_limits(srv, 64, 4096, 8, 2000, 5000, 100, &err) == 1);

    YazaTextV1 n_probe = {(const unsigned char *)"probe", 5};
    YazaTextV1 n_std = {(const unsigned char *)"standard", 8};
    YazaTextV1 n_heavy = {(const unsigned char *)"heavy_upload", 12};
    YazaTextV1 n_rep = {(const unsigned char *)"report_export", 13};
    int64_t p_probe = -1, p_std = -1, p_heavy = -1, p_rep = -1;

    assert(yaza_reactor_v1_server_add_profile(srv, &n_probe, 0, 1000, 0, 1, 131072, 131072, &p_probe, &err) == 1);
    assert(yaza_reactor_v1_server_set_profile_work_units(srv, p_probe, 5000, &err) == 1);
    assert(yaza_reactor_v1_server_add_profile(srv, &n_std, 64, 2000, 0, 1, 4194304, 1048576, &p_std, &err) == 1);
    assert(yaza_reactor_v1_server_set_profile_work_units(srv, p_std, 100000, &err) == 1);
    assert(yaza_reactor_v1_server_add_profile(srv, &n_heavy, 4096, 5000, 2, 2, 67108864, 4194304, &p_heavy, &err) == 1);
    assert(yaza_reactor_v1_server_set_profile_work_units(srv, p_heavy, 250000, &err) == 1);
    assert(yaza_reactor_v1_server_add_profile(srv, &n_rep, 256, 3000, 4, 3, 33554432, 8388608, &p_rep, &err) == 1);
    assert(yaza_reactor_v1_server_set_profile_work_units(srv, p_rep, 500000, &err) == 1);
    assert(yaza_reactor_v1_server_set_default_profile(srv, p_std, 4194304, 1048576, 100000, 1, &err) == 1);

    /* Shorthand routes */
    YazaTextV1 m_gh = {(const unsigned char *)"GET|HEAD", 8};
    YazaTextV1 r_hz = {(const unsigned char *)"/healthz", 8};
    assert(yaza_reactor_v1_server_bind_route(srv, &m_gh, &r_hz, 0, p_probe, -1, &err) == 1);

    YazaTextV1 m_gp = {(const unsigned char *)"GET|POST", 8};
    YazaTextV1 r_rep = {(const unsigned char *)"/api/v1/reports/", 16};
    assert(yaza_reactor_v1_server_bind_route(srv, &m_gp, &r_rep, 1, p_rep, -1, &err) == 1);

    /* Grouped endpoint pool with sub-cap = 1 out of heavy_upload pool = 2 */
    int64_t g_att = -1, g_av = -1;
    assert(yaza_reactor_v1_server_add_route_group(srv, 1, -1, 0, 0, 0, 0, 0, &g_att, &err) == 1);
    YazaTextV1 m_post = {(const unsigned char *)"POST", 4};
    YazaTextV1 r_att = {(const unsigned char *)"/api/v1/media/attachment", 24};
    YazaTextV1 r_csv = {(const unsigned char *)"/api/v1/imports/csv", 19};
    assert(yaza_reactor_v1_server_bind_route(srv, &m_post, &r_att, 0, p_heavy, g_att, &err) == 1);
    assert(yaza_reactor_v1_server_bind_route(srv, &m_post, &r_csv, 0, p_heavy, g_att, &err) == 1);

    /* Avatar endpoint with sub-cap = 1 and max_body override = 512 */
    assert(yaza_reactor_v1_server_add_route_group(srv, 1, 512, 0, 0, 0, 0, 0, &g_av, &err) == 1);
    YazaTextV1 r_av = {(const unsigned char *)"/api/v1/media/avatar", 20};
    assert(yaza_reactor_v1_server_bind_route(srv, &m_post, &r_av, 0, p_heavy, g_av, &err) == 1);

    /* Fallback unbound route on heavy_upload pool */
    YazaTextV1 r_bulk = {(const unsigned char *)"/api/v1/media/bulk", 18};
    assert(yaza_reactor_v1_server_bind_route(srv, &m_post, &r_bulk, 0, p_heavy, -1, &err) == 1);

    assert(yaza_reactor_v1_server_start(srv, &err) == 1);
    int64_t port = 0;
    assert(yaza_reactor_v1_server_port(srv, &port, &err) == 1 && port > 0);

    WorkerCtx wctx = {srv, ATOMIC_VAR_INIT(0), ATOMIC_VAR_INIT(0)};
    pthread_t workers[6];
    for (int i = 0; i < 6; i++) {
        assert(pthread_create(&workers[i], NULL, qos_worker_fn, &wctx) == 0);
    }

    char buf[4096];

    /* A. Keep-alive across different routes checks distinct arena/render/work budgets */
    int ka = connect_local((int)port);
    const char *req_ka1 = "GET /healthz HTTP/1.1\r\nHost: x\r\n\r\n";
    send_all(ka, req_ka1, strlen(req_ka1));
    recv_until_contains(ka, buf, sizeof(buf), "131072:131072:5000");
    assert(strstr(buf, "131072:131072:5000") != NULL);

    const char *req_ka2 = "GET /api/v1/reports/sales HTTP/1.1\r\nHost: x\r\n\r\n";
    send_all(ka, req_ka2, strlen(req_ka2));
    recv_until_contains(ka, buf, sizeof(buf), "33554432:8388608:500000");
    assert(strstr(buf, "33554432:8388608:500000") != NULL);

    const char *req_ka3 = "GET /api/v1/orders HTTP/1.1\r\nHost: x\r\n\r\n";
    send_all(ka, req_ka3, strlen(req_ka3));
    recv_until_contains(ka, buf, sizeof(buf), "4194304:1048576:100000");
    assert(strstr(buf, "4194304:1048576:100000") != NULL);
    close(ka);

    /* B. Probe rejects CL > 0 AND chunked (max_body == 0) immediately with 413 */
    int p1 = connect_local((int)port);
    const char *probe_cl = "GET /healthz HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\n\r\n";
    send_all(p1, probe_cl, strlen(probe_cl));
    recv_until_contains(p1, buf, sizeof(buf), NULL);
    assert(strstr(buf, "413 ") != NULL);
    close(p1);

    int p2 = connect_local((int)port);
    const char *probe_chk = "GET /healthz HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n";
    send_all(p2, probe_chk, strlen(probe_chk));
    recv_until_contains(p2, buf, sizeof(buf), NULL);
    assert(strstr(buf, "413 ") != NULL);
    close(p2);

    /* C. Avatar group override max_body=512 rejects 1024-byte upload while Attachment (4096) allows 1024 */
    int av_big = connect_local((int)port);
    const char *av_req = "POST /api/v1/media/avatar HTTP/1.1\r\nHost: x\r\nContent-Length: 1024\r\n\r\n";
    send_all(av_big, av_req, strlen(av_req));
    recv_until_contains(av_big, buf, sizeof(buf), NULL);
    assert(strstr(buf, "413 ") != NULL);
    close(av_big);

    char payload1024[1025];
    memset(payload1024, 'x', 1024);
    payload1024[1024] = '\0';
    int att_ok = connect_local((int)port);
    char att_req[1200];
    snprintf(att_req, sizeof(att_req),
        "POST /api/v1/media/attachment HTTP/1.1\r\nHost: x\r\nContent-Length: 1024\r\n\r\n%s", payload1024);
    send_all(att_ok, att_req, strlen(att_req));
    recv_until_contains(att_ok, buf, sizeof(buf), "67108864:4194304:250000");
    assert(strstr(buf, "67108864:4194304:250000") != NULL);
    close(att_ok);

    /* D. Path traversal / slash smuggling rejected as 400 before route match */
    int tr1 = connect_local((int)port);
    const char *bad_path = "GET /healthz/../api/v1/media/avatar HTTP/1.1\r\nHost: x\r\n\r\n";
    send_all(tr1, bad_path, strlen(bad_path));
    recv_until_contains(tr1, buf, sizeof(buf), NULL);
    assert(strstr(buf, "400 ") != NULL);
    close(tr1);

    /* E. 3-Level Bulkhead Isolation + Dynamic Retry-After: 2 */
    atomic_store(&wctx.hold_slow_gate, 1);
    atomic_store(&wctx.slow_entered, 0);
    int h_att = connect_local((int)port);
    const char *att_hold = "POST /api/v1/media/attachment?hold=1 HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n";
    send_all(h_att, att_hold, strlen(att_hold));
    (void)yaza_rt_v1_sleep_ms(100);
    assert(atomic_load(&wctx.slow_entered) == 1);

    /* E1: Sub-cap 1 on g_att saturated -> sibling /api/v1/imports/csv gets 503 Retry-After: 2 */
    int csv_rej = connect_local((int)port);
    const char *csv_req = "POST /api/v1/imports/csv HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n";
    send_all(csv_rej, csv_req, strlen(csv_req));
    recv_until_contains(csv_rej, buf, sizeof(buf), NULL);
    assert(strstr(buf, "503 ") != NULL);
    assert(strstr(buf, "Retry-After: 2") != NULL);
    close(csv_rej);

    /* E2: Avatar has its own slot (1 remaining in heavy_upload pool=2) -> enters and holds! */
    int h_av = connect_local((int)port);
    const char *av_hold = "POST /api/v1/media/avatar?hold=1 HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n";
    send_all(h_av, av_hold, strlen(av_hold));
    (void)yaza_rt_v1_sleep_ms(100);

    /* E3: Now heavy_upload profile pool = 2/2 full -> /api/v1/media/bulk rejected with 503 Retry-After: 2 */
    int bulk_rej = connect_local((int)port);
    const char *bulk_req = "POST /api/v1/media/bulk HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n";
    send_all(bulk_rej, bulk_req, strlen(bulk_req));
    recv_until_contains(bulk_rej, buf, sizeof(buf), NULL);
    assert(strstr(buf, "503 ") != NULL);
    assert(strstr(buf, "Retry-After: 2") != NULL);
    close(bulk_rej);

    /* E4: Meanwhile /healthz (probe) & /api/v1/orders (standard) remain 100% isolated -> 200 OK! */
    int iso = connect_local((int)port);
    send_all(iso, "GET /healthz HTTP/1.1\r\nHost: x\r\n\r\n", 34);
    recv_until_contains(iso, buf, sizeof(buf), "131072:131072:5000");
    assert(strstr(buf, "200 OK") != NULL);
    send_all(iso, "GET /api/v1/orders HTTP/1.1\r\nHost: x\r\n\r\n", 40);
    recv_until_contains(iso, buf, sizeof(buf), "4194304:1048576:100000");
    assert(strstr(buf, "200 OK") != NULL);
    close(iso);

    /* Release held requests and drain */
    atomic_store(&wctx.hold_slow_gate, 0);
    recv_until_contains(h_att, buf, sizeof(buf), "67108864:4194304:250000");
    recv_until_contains(h_av, buf, sizeof(buf), "67108864:4194304:250000");
    close(h_att);
    close(h_av);

    YazaBytesV1 metrics = {NULL, 0};
    assert(yaza_reactor_v1_server_metrics_prom(srv, &metrics, &err) == 1);
    assert(strstr((const char *)metrics.data, "yaza_reactor_profile_in_flight{profile=\"heavy_upload\"} 0") != NULL);
    assert(strstr((const char *)metrics.data, "yaza_reactor_profile_rejected_total{profile=\"heavy_upload\",code=\"503\"} 2") != NULL);
    assert(strstr((const char *)metrics.data, "yaza_reactor_profile_rejected_total{profile=\"probe\",code=\"413\"} 2") != NULL);

    assert(yaza_reactor_v1_server_stop(srv, 2000, &err) == 1);
    for (int i = 0; i < 6; i++) {
        (void)pthread_join(workers[i], NULL);
    }
}

int main(void) {
    run_core_reactor_tests();
    test_rfc0013_qos_bulkheads();
    printf("reactor_v1 tests PASSED cleanly!\n");
    return 0;
}
