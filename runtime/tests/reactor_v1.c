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

int main(void) {
    yaza_rt_v1_init();
    test_ttl_cache_and_sync_handles();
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

    printf("reactor_v1 tests PASSED cleanly!\n");
    return 0;
}
