/* Non-blocking Multi-Reactor HTTP/1.1 Server Engine (SO_REUSEPORT + kqueue/epoll).
 * Included by runtime/src/yaza_runtime_v1.c.
 */

#if !defined(_WIN32)
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define YAZA_REACTOR_USE_KQUEUE 1
#include <sys/event.h>
#elif defined(__linux__)
#define YAZA_REACTOR_USE_EPOLL 1
#include <sys/epoll.h>
#include <sys/eventfd.h>
#endif
#endif

#define YAZA_REACTOR_MAX_SERVERS 64U
#define YAZA_REACTOR_MAX_PROFILES 64U
#define YAZA_REACTOR_MAX_GROUPS 128U
#define YAZA_REACTOR_MAX_ROUTES 256U
#define YAZA_REACTOR_DEFAULT_HEADER_MAX 16384LL
#define YAZA_REACTOR_MAX_HEADER_CEILING (256LL * 1024LL)
#define YAZA_REACTOR_DEFAULT_BODY_MAX (16LL * 1024LL * 1024LL)
#define YAZA_REACTOR_MAX_BODY_CEILING (64LL * 1024LL * 1024LL)
#define YAZA_REACTOR_DEFAULT_READ_TIMEOUT_MS 15000LL
#define YAZA_REACTOR_DEFAULT_IDLE_TIMEOUT_MS 30000LL
#define YAZA_REACTOR_DEFAULT_MAX_KEEPALIVE 100000LL

typedef enum YazaReactorConnState {
    YAZA_RCONN_FREE = 0,
    YAZA_RCONN_READING_HDR = 1,
    YAZA_RCONN_READING_BODY = 2,
    YAZA_RCONN_WAITING_APP = 3,
    YAZA_RCONN_WRITING = 4
} YazaReactorConnState;

typedef struct YazaReactorProfile {
    int in_use;
    char name[64];
    int64_t max_body_bytes;
    int64_t read_timeout_ms;
    int64_t max_in_flight;
    int64_t retry_after_sec;
    int64_t req_arena_budget;
    int64_t render_arena_budget;
    int64_t work_units;
    _Atomic int64_t in_flight;
    _Atomic uint64_t rejected_413;
    _Atomic uint64_t rejected_503;
} YazaReactorProfile;

typedef struct YazaReactorRouteGroup {
    int in_use;
    int64_t max_in_flight;
    int64_t max_body_bytes;
    int64_t read_timeout_ms;
    int64_t retry_after_sec;
    int64_t req_arena_budget;
    int64_t render_arena_budget;
    int64_t work_units;
    _Atomic int64_t in_flight;
    _Atomic uint64_t rejected_503;
} YazaReactorRouteGroup;

typedef struct YazaReactorRouteRule {
    int in_use;
    char methods_pipe[64]; /* normalized "|GET|HEAD|" or "" when any_method=1 */
    int any_method;
    char pattern[256];
    size_t pattern_len;
    int is_prefix;
    int32_t profile_idx;
    int32_t group_idx;
    uint32_t specificity;
} YazaReactorRouteRule;

typedef struct YazaReactorConn {
    int in_use;
    yaza_net_sock_t fd;
    uint64_t gen;
    YazaReactorConnState state;
    char peer_ip[64];

    unsigned char *rbuf;
    size_t rlen;
    size_t rcap;

    unsigned char *wbuf;
    size_t wlen;
    size_t woff;
    int wbuf_is_heap;
    unsigned char inline_wbuf[4096];

    uint8_t armed_read;
    uint8_t armed_write;
    size_t hdr_end;
    int chunked;
    int expect_continue;
    int sent_100;
    int is_head;
    int client_close;
    int close_after_write;
    int64_t content_length;
    int64_t keepalive_served;
    int64_t started_read_ms;
    int64_t last_active_ms;

    int32_t eff_profile_idx;
    int32_t eff_group_idx;
    int64_t eff_max_body_bytes;
    int64_t eff_read_timeout_ms;
    int64_t eff_retry_after_sec;
    int64_t eff_req_arena_budget;
    int64_t eff_render_arena_budget;
    int64_t eff_work_units;
} YazaReactorConn;

typedef struct YazaReactorReqSlot {
    int in_use;
    uint64_t gen;
    uint32_t loop_index;
    int32_t conn_idx;
    uint64_t conn_gen;
    int is_head;
    int close_conn;
    int32_t profile_idx;
    int32_t group_idx;
    int64_t req_arena_budget;
    int64_t render_arena_budget;
    int64_t work_units;
    char peer_ip[64];
    unsigned char *raw_bytes;
    size_t raw_len;
    int raw_is_heap;
    unsigned char inline_raw[2048];
    struct YazaReactorReqSlot *q_next;
} YazaReactorReqSlot;

typedef struct YazaReactorRespMsg {
    int32_t conn_idx;
    uint64_t conn_gen;
    int close_after_write;
    unsigned char *bytes;
    size_t len;
    int is_heap;
    unsigned char inline_buf[4096];
    struct YazaReactorRespMsg *next;
} YazaReactorRespMsg;

struct YazaReactorServerV1;

typedef struct YazaReactorLoop {
    struct YazaReactorServerV1 *srv;
    uint32_t index;
    pthread_t thread;
    int thread_started;
    yaza_net_sock_t listen_fd;
    int wake_fd; /* kqueue fd on BSD/macOS, epoll_fd on Linux */
#if defined(YAZA_REACTOR_USE_EPOLL)
    int event_fd;
#elif !defined(YAZA_REACTOR_USE_KQUEUE) && !defined(_WIN32)
    int pipe_fds[2];
#endif
    YazaReactorConn *conns;
    size_t conns_cap;
    size_t conns_active;
    int32_t *conn_free_stack;
    size_t conn_free_top;
    size_t conn_free_cap;
    int64_t last_sweep_ms;

    YazaReactorReqSlot *direct_q_head;
    YazaReactorReqSlot *direct_q_tail;
    uint32_t *direct_free_stack;
    size_t direct_free_top;
    size_t direct_free_cap;

    pthread_mutex_t resp_mutex;
    YazaReactorRespMsg *resp_head;
    YazaReactorRespMsg *resp_tail;
    YazaReactorRespMsg *resp_pool;
    size_t resp_pool_count;
    yaza_net_sock_t *accept_q;
    size_t accept_q_len;
    size_t accept_q_cap;
    _Atomic uint32_t accept_pending_count;
} YazaReactorLoop;

typedef struct YazaReactorServerV1 {
    int in_use;
    uint64_t gen;
    uint32_t srv_index;

    char host[256];
    int64_t port;
    int64_t bound_port;
    int backlog;
    uint32_t reactor_count;

    int64_t max_body_bytes;
    int64_t max_effective_body_bytes;
    int64_t max_header_bytes;
    int64_t max_in_flight;
    int64_t read_timeout_ms;
    int64_t idle_timeout_ms;
    int64_t max_keepalive;

    int32_t default_profile_idx;
    int64_t default_retry_after_sec;
    int64_t default_req_arena_budget;
    int64_t default_render_arena_budget;
    int64_t default_work_units;
    uint32_t profile_count;
    YazaReactorProfile profiles[YAZA_REACTOR_MAX_PROFILES];
    uint32_t group_count;
    YazaReactorRouteGroup groups[YAZA_REACTOR_MAX_GROUPS];
    uint32_t route_count;
    YazaReactorRouteRule routes[YAZA_REACTOR_MAX_ROUTES];

    _Atomic int32_t started;
    _Atomic int32_t stopping;
    _Atomic int32_t force_close;
    _Atomic int64_t in_flight;
    _Atomic uint64_t accepted_conns;
    _Atomic uint64_t active_conns;
    _Atomic uint64_t completed_reqs;
    _Atomic uint64_t rejected_400;
    _Atomic uint64_t rejected_408;
    _Atomic uint64_t rejected_413;
    _Atomic uint64_t rejected_431;
    _Atomic uint64_t rejected_503;

    YazaReactorLoop *loops;

    pthread_mutex_t req_mutex;
    pthread_cond_t req_not_empty;
    pthread_cond_t req_drained;
    YazaReactorReqSlot *req_slots;
    size_t req_slots_cap;
    uint32_t *req_free_stack;
    size_t req_free_top;
    uint64_t next_req_gen;
    YazaReactorReqSlot *q_head;
    YazaReactorReqSlot *q_tail;
    size_t q_len;
    int direct_mode;
    _Atomic uint32_t direct_claimed;
    _Atomic uint32_t accept_rr;
} YazaReactorServerV1;

static pthread_mutex_t yaza_reactor_srv_table_lock = PTHREAD_MUTEX_INITIALIZER;
static YazaReactorServerV1 *yaza_reactor_servers[YAZA_REACTOR_MAX_SERVERS];
static uint64_t yaza_reactor_srv_next_gen = 1;

static YazaReactorServerV1 *yaza_reactor_acquire_srv(int64_t handle, char **out_error, const char *err_msg) {
    if (handle <= 0) {
        if (out_error) *out_error = (char *)err_msg;
        return NULL;
    }
    uint64_t token = (uint64_t)handle;
    uint32_t idx = (uint32_t)(token & 0x3fU);
    uint64_t gen = token >> 6;
    if (idx >= YAZA_REACTOR_MAX_SERVERS || gen == 0) {
        if (out_error) *out_error = (char *)err_msg;
        return NULL;
    }
    pthread_mutex_lock(&yaza_reactor_srv_table_lock);
    YazaReactorServerV1 *srv = yaza_reactor_servers[idx];
    if (srv == NULL || !srv->in_use || srv->gen != gen) {
        pthread_mutex_unlock(&yaza_reactor_srv_table_lock);
        if (out_error) *out_error = (char *)err_msg;
        return NULL;
    }
    pthread_mutex_unlock(&yaza_reactor_srv_table_lock);
    return srv;
}

static int yaza_reactor_decode_req(int64_t req_id, YazaReactorServerV1 **out_srv, uint32_t *out_req_idx, uint64_t *out_req_gen) {
    if (req_id <= 0) return 0;
    uint64_t tok = (uint64_t)req_id;
    uint32_t srv_idx = (uint32_t)((tok >> 56) & 0x3fU);
    uint64_t req_gen = (tok >> 20) & 0xfffffffffULL;
    uint32_t req_idx = (uint32_t)(tok & 0xfffffU);
    if (srv_idx >= YAZA_REACTOR_MAX_SERVERS || req_gen == 0) return 0;
    pthread_mutex_lock(&yaza_reactor_srv_table_lock);
    YazaReactorServerV1 *srv = yaza_reactor_servers[srv_idx];
    if (srv == NULL || !srv->in_use) {
        pthread_mutex_unlock(&yaza_reactor_srv_table_lock);
        return 0;
    }
    pthread_mutex_unlock(&yaza_reactor_srv_table_lock);
    *out_srv = srv;
    *out_req_idx = req_idx;
    *out_req_gen = req_gen;
    return 1;
}

static int64_t yaza_reactor_encode_req(uint32_t srv_idx, uint32_t req_idx, uint64_t req_gen) {
    uint64_t tok = (((uint64_t)(srv_idx & 0x3fU)) << 56) |
                   (((uint64_t)(req_gen & 0xfffffffffULL)) << 20) |
                   ((uint64_t)(req_idx & 0xfffffU));
    return (int64_t)tok;
}

static void yaza_reactor_loop_wakeup(YazaReactorLoop *loop) {
#if defined(YAZA_REACTOR_USE_KQUEUE)
    if (loop->wake_fd >= 0) {
        struct kevent kev;
        EV_SET(&kev, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0, NULL);
        (void)kevent(loop->wake_fd, &kev, 1, NULL, 0, NULL);
    }
#elif defined(YAZA_REACTOR_USE_EPOLL)
    if (loop->event_fd >= 0) {
        uint64_t one = 1;
        ssize_t ignored = write(loop->event_fd, &one, sizeof(one));
        (void)ignored;
    }
#elif !defined(_WIN32)
    if (loop->pipe_fds[1] >= 0) {
        char b = 1;
        ssize_t ignored = write(loop->pipe_fds[1], &b, 1);
        (void)ignored;
    }
#else
    (void)loop;
#endif
}

static int yaza_reactor_set_sock_opts(yaza_net_sock_t fd, int is_listener) {
    yaza_net_v1_set_cloexec(fd);
    yaza_net_v1_set_nonblocking(fd);
    int opt = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
#if defined(SO_NOSIGPIPE)
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&opt, sizeof(opt));
#endif
    if (is_listener) {
#if defined(SO_REUSEPORT)
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, (const char *)&opt, sizeof(opt));
#endif
    } else {
        (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&opt, sizeof(opt));
        (void)setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, (const char *)&opt, sizeof(opt));
    }
    return 1;
}

static int yaza_reactor_open_listener(const char *host, int64_t port, int backlog,
                                      yaza_net_sock_t *out_fd, int64_t *out_bound_port, char **out_error) {
#if defined(_WIN32)
    (void)host; (void)port; (void)backlog; (void)out_fd; (void)out_bound_port;
    *out_error = (char *)"reactor listener unsupported on win32";
    return 0;
#else
    char host_clean[256];
    const char *node = NULL;
    if (host != NULL && host[0] != '\0' && strcmp(host, "*") != 0) {
        size_t hlen = strlen(host);
        if (hlen >= 2 && host[0] == '[' && host[hlen - 1] == ']' && hlen - 2 < sizeof(host_clean)) {
            memcpy(host_clean, host + 1, hlen - 2);
            host_clean[hlen - 2] = '\0';
            node = host_clean;
        } else {
            node = host;
        }
    } else {
        node = "0.0.0.0";
    }
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%lld", (long long)port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE | AI_ADDRCONFIG;

    struct addrinfo *res = NULL;
    if (getaddrinfo(node, port_str, &hints, &res) != 0 || res == NULL) {
        *out_error = (char *)"reactor listen address resolution failed";
        return 0;
    }

    yaza_net_sock_t fd = YAZA_NET_INVALID_SOCKET;
    int64_t bound = 0;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        yaza_net_sock_t cand = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (cand == YAZA_NET_INVALID_SOCKET) continue;
        (void)yaza_reactor_set_sock_opts(cand, 1);
        if (ai->ai_family == AF_INET6) {
            int only = 0;
            (void)setsockopt(cand, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&only, sizeof(only));
        }
        if (bind(cand, ai->ai_addr, ai->ai_addrlen) == 0 && listen(cand, backlog) == 0) {
            struct sockaddr_storage ss;
            socklen_t sslen = sizeof(ss);
            if (getsockname(cand, (struct sockaddr *)&ss, &sslen) == 0) {
                if (ss.ss_family == AF_INET) {
                    bound = (int64_t)ntohs(((struct sockaddr_in *)&ss)->sin_port);
                } else if (ss.ss_family == AF_INET6) {
                    bound = (int64_t)ntohs(((struct sockaddr_in6 *)&ss)->sin6_port);
                }
            }
            fd = cand;
            break;
        }
        (void)yaza_net_v1_close_sock(cand);
    }
    freeaddrinfo(res);
    if (fd == YAZA_NET_INVALID_SOCKET) {
        *out_error = (char *)"reactor socket bind/listen failed";
        return 0;
    }
    *out_fd = fd;
    *out_bound_port = bound;
    return 1;
#endif
}

static void yaza_reactor_format_peer_ip(const struct sockaddr_storage *addr, char *buf, size_t cap) {
    if (cap == 0) return;
    buf[0] = '\0';
    if (addr->ss_family == AF_INET) {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)addr;
        if (inet_ntop(AF_INET, &s4->sin_addr, buf, (socklen_t)cap) != NULL) return;
    } else if (addr->ss_family == AF_INET6) {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)addr;
        if (IN6_IS_ADDR_V4MAPPED(&s6->sin6_addr)) {
            struct in_addr mapped;
            memcpy(&mapped, &s6->sin6_addr.s6_addr[12], 4);
            if (inet_ntop(AF_INET, &mapped, buf, (socklen_t)cap) != NULL) return;
        }
        if (inet_ntop(AF_INET6, &s6->sin6_addr, buf, (socklen_t)cap) != NULL) return;
    }
    snprintf(buf, cap, "unknown");
}

static int yaza_reactor_event_add_fd(YazaReactorLoop *loop, yaza_net_sock_t fd, int32_t conn_idx, int want_read, int want_write) {
    YazaReactorConn *c = (conn_idx >= 0 && (size_t)conn_idx < loop->conns_cap) ? &loop->conns[conn_idx] : NULL;
    uint8_t wr_want = want_write ? 1U : 0U;
    uint8_t rd_want = want_read ? 1U : 0U;
    if (c != NULL && c->in_use && c->armed_read == rd_want && c->armed_write == wr_want) {
        return 1;
    }
#if defined(YAZA_REACTOR_USE_KQUEUE)
    struct kevent evs[2];
    int n = 0;
#if defined(EV_DISPATCH)
    uint16_t rd_enable_flags = loop->srv->direct_mode ? (EV_ADD | EV_ENABLE) : (EV_ADD | EV_ENABLE | EV_DISPATCH);
#else
    uint16_t rd_enable_flags = (EV_ADD | EV_ENABLE);
#endif
    if (c == NULL || c->armed_read != rd_want) {
        uint16_t rflags = rd_want ? rd_enable_flags : (EV_ADD | EV_DISABLE);
        EV_SET(&evs[n++], (uintptr_t)fd, EVFILT_READ, rflags, 0, 0, (void *)(intptr_t)conn_idx);
    }
    if (conn_idx >= 0 && (c == NULL || c->armed_write != wr_want)) {
        uint16_t wflags = wr_want ? (EV_ADD | EV_ENABLE) : (EV_ADD | EV_DISABLE);
        EV_SET(&evs[n++], (uintptr_t)fd, EVFILT_WRITE, wflags, 0, 0, (void *)(intptr_t)conn_idx);
    }
    if (n == 0) return 1;
    if (kevent(loop->wake_fd, evs, n, NULL, 0, NULL) != 0) return 0;
    if (c != NULL) {
        c->armed_read = rd_want;
        c->armed_write = wr_want;
    }
    return 1;
#elif defined(YAZA_REACTOR_USE_EPOLL)
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = (rd_want ? EPOLLIN : 0U) | (wr_want ? EPOLLOUT : 0U) | EPOLLRDHUP;
    ev.data.u64 = (uint64_t)(int64_t)conn_idx;
    if (epoll_ctl(loop->wake_fd, EPOLL_CTL_MOD, fd, &ev) != 0) {
        if (epoll_ctl(loop->wake_fd, EPOLL_CTL_ADD, fd, &ev) != 0) return 0;
    }
    if (c != NULL) {
        c->armed_read = rd_want;
        c->armed_write = wr_want;
    }
    return 1;
#else
    (void)loop; (void)fd; (void)conn_idx; (void)want_read; (void)want_write;
    return 1;
#endif
}

static void yaza_reactor_event_del_fd(YazaReactorLoop *loop, yaza_net_sock_t fd) {
#if defined(YAZA_REACTOR_USE_KQUEUE)
    struct kevent evs[2];
    EV_SET(&evs[0], (uintptr_t)fd, EVFILT_READ, EV_DELETE, 0, 0, NULL);
    EV_SET(&evs[1], (uintptr_t)fd, EVFILT_WRITE, EV_DELETE, 0, 0, NULL);
    (void)kevent(loop->wake_fd, evs, 2, NULL, 0, NULL);
#elif defined(YAZA_REACTOR_USE_EPOLL)
    (void)epoll_ctl(loop->wake_fd, EPOLL_CTL_DEL, fd, NULL);
#else
    (void)loop; (void)fd;
#endif
}

static void yaza_reactor_close_conn(YazaReactorLoop *loop, int32_t conn_idx) {
    if (conn_idx < 0 || (size_t)conn_idx >= loop->conns_cap) return;
    YazaReactorConn *c = &loop->conns[conn_idx];
    if (!c->in_use) return;
    yaza_reactor_event_del_fd(loop, c->fd);
    (void)yaza_net_v1_close_sock(c->fd);
    free(c->rbuf);
    if (c->wbuf_is_heap) free(c->wbuf);
    memset(c, 0, sizeof(*c));
    c->fd = YAZA_NET_INVALID_SOCKET;
    if (loop->conn_free_top < loop->conn_free_cap) {
        loop->conn_free_stack[loop->conn_free_top++] = conn_idx;
    }
    if (loop->conns_active > 0) loop->conns_active -= 1;
    atomic_fetch_sub_explicit(&loop->srv->active_conns, 1, memory_order_relaxed);
}

static void yaza_reactor_send_canned_error(YazaReactorLoop *loop, int32_t conn_idx,
                                           int status_code, const char *status_text,
                                           const char *extra_hdr, const char *body_json) {
    YazaReactorConn *c = &loop->conns[conn_idx];
    char hdr[512];
    size_t blen = strlen(body_json);
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %zu\r\n"
        "%s"
        "Connection: close\r\n\r\n",
        status_code, status_text, blen, extra_hdr ? extra_hdr : "");
    if (hlen <= 0) {
        yaza_reactor_close_conn(loop, conn_idx);
        return;
    }
    size_t total = (size_t)hlen + blen;
    unsigned char *buf = NULL;
    int is_heap = 0;
    if (total <= sizeof(c->inline_wbuf)) {
        buf = c->inline_wbuf;
    } else {
        buf = (unsigned char *)malloc(total);
        if (buf == NULL) {
            yaza_reactor_close_conn(loop, conn_idx);
            return;
        }
        is_heap = 1;
    }
    memcpy(buf, hdr, (size_t)hlen);
    memcpy(buf + hlen, body_json, blen);
    if (c->wbuf_is_heap) free(c->wbuf);
    c->wbuf = buf;
    c->wlen = total;
    c->woff = 0;
    c->wbuf_is_heap = is_heap;
    c->close_after_write = 1;
    c->state = YAZA_RCONN_WRITING;
    (void)yaza_reactor_event_add_fd(loop, c->fd, conn_idx, 0, 1);
}

static int yaza_reactor_strncasecmp_ascii(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return (int)ca - (int)cb;
    }
    return 0;
}

static int yaza_reactor_contains_ci(const char *hay, size_t hlen, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0 || hlen < nlen) return 0;
    for (size_t i = 0; i <= hlen - nlen; i++) {
        if (yaza_reactor_strncasecmp_ascii(hay + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int yaza_reactor_find_header_end(const unsigned char *buf, size_t len, size_t *out_end) {
    if (len < 4) return 0;
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            *out_end = i + 4;
            return 1;
        }
    }
    return 0;
}

static int yaza_reactor_parse_u64_strict(const char *s, size_t len, int64_t *out_val) {
    size_t i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    while (len > i && (s[len - 1] == ' ' || s[len - 1] == '\t')) len--;
    if (i == len) return 0;
    uint64_t acc = 0;
    for (; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < '0' || ch > '9') return 0;
        uint64_t d = (uint64_t)(ch - '0');
        if (acc > (uint64_t)(INT64_MAX - (int64_t)d) / 10ULL) return 0;
        acc = acc * 10ULL + d;
    }
    *out_val = (int64_t)acc;
    return 1;
}

typedef enum YazaChunkStatus {
    YAZA_CHUNK_NEED_MORE = 0,
    YAZA_CHUNK_DONE = 1,
    YAZA_CHUNK_TOO_LARGE = 2,
    YAZA_CHUNK_BAD = 3
} YazaChunkStatus;

static YazaChunkStatus yaza_reactor_decode_chunked(const unsigned char *src, size_t src_len,
                                                   int64_t max_body, size_t *out_consumed,
                                                   unsigned char **out_body, size_t *out_body_len) {
    size_t pos = 0;
    size_t cap = 4096;
    if ((size_t)max_body < cap && max_body > 0) cap = (size_t)max_body;
    if (cap < 256) cap = 256;
    unsigned char *out = (unsigned char *)malloc(cap);
    if (out == NULL) return YAZA_CHUNK_BAD;
    size_t out_len = 0;

    for (;;) {
        size_t line_end = SIZE_MAX;
        for (size_t i = pos; i + 1 < src_len; i++) {
            if (src[i] == '\r' && src[i + 1] == '\n') {
                line_end = i;
                break;
            }
        }
        if (line_end == SIZE_MAX) {
            free(out);
            return YAZA_CHUNK_NEED_MORE;
        }
        if (line_end == pos) {
            free(out);
            return YAZA_CHUNK_BAD;
        }
        uint64_t chunk_sz = 0;
        int saw_digit = 0;
        for (size_t i = pos; i < line_end; i++) {
            unsigned char ch = src[i];
            if (ch == ';') break;
            uint64_t nib = 0;
            if (ch >= '0' && ch <= '9') nib = (uint64_t)(ch - '0');
            else if (ch >= 'a' && ch <= 'f') nib = (uint64_t)(10 + ch - 'a');
            else if (ch >= 'A' && ch <= 'F') nib = (uint64_t)(10 + ch - 'A');
            else if (ch == ' ' || ch == '\t') {
                if (saw_digit) break;
                free(out);
                return YAZA_CHUNK_BAD;
            } else {
                free(out);
                return YAZA_CHUNK_BAD;
            }
            saw_digit = 1;
            if (chunk_sz > (uint64_t)(max_body) >> 4) {
                free(out);
                return YAZA_CHUNK_TOO_LARGE;
            }
            chunk_sz = (chunk_sz << 4) | nib;
        }
        if (!saw_digit) {
            free(out);
            return YAZA_CHUNK_BAD;
        }
        pos = line_end + 2;
        if (chunk_sz == 0) {
            /* Parse optional trailers until blank line \r\n. */
            if (pos + 1 < src_len && src[pos] == '\r' && src[pos + 1] == '\n') {
                *out_consumed = pos + 2;
                *out_body = out;
                *out_body_len = out_len;
                return YAZA_CHUNK_DONE;
            }
            size_t trail_end = SIZE_MAX;
            for (size_t i = pos; i + 3 < src_len; i++) {
                if (src[i] == '\r' && src[i + 1] == '\n' && src[i + 2] == '\r' && src[i + 3] == '\n') {
                    trail_end = i + 4;
                    break;
                }
            }
            if (trail_end == SIZE_MAX) {
                free(out);
                return YAZA_CHUNK_NEED_MORE;
            }
            *out_consumed = trail_end;
            *out_body = out;
            *out_body_len = out_len;
            return YAZA_CHUNK_DONE;
        }
        if (chunk_sz > (uint64_t)max_body || (uint64_t)out_len + chunk_sz > (uint64_t)max_body) {
            free(out);
            return YAZA_CHUNK_TOO_LARGE;
        }
        if (pos + (size_t)chunk_sz + 2 > src_len) {
            free(out);
            return YAZA_CHUNK_NEED_MORE;
        }
        if (src[pos + (size_t)chunk_sz] != '\r' || src[pos + (size_t)chunk_sz + 1] != '\n') {
            free(out);
            return YAZA_CHUNK_BAD;
        }
        size_t need = out_len + (size_t)chunk_sz;
        if (need > cap) {
            size_t new_cap = cap;
            while (new_cap < need) {
                if (new_cap > (size_t)max_body / 2 + 1) { new_cap = need; break; }
                new_cap *= 2;
            }
            unsigned char *nb = (unsigned char *)realloc(out, new_cap);
            if (nb == NULL) {
                free(out);
                return YAZA_CHUNK_BAD;
            }
            out = nb;
            cap = new_cap;
        }
        memcpy(out + out_len, src + pos, (size_t)chunk_sz);
        out_len += (size_t)chunk_sz;
        pos += (size_t)chunk_sz + 2;
    }
}

static int yaza_reactor_canonicalize_target(const char *raw, size_t raw_len, char *out_path, size_t out_cap) {
    if (raw == NULL || raw_len == 0 || out_cap < 2) return 0;
    /* Support RFC 9112 asterisk-form OPTIONS * */
    if (raw_len == 1 && raw[0] == '*') {
        out_path[0] = '/';
        out_path[1] = '\0';
        return 1;
    }
    /* Require origin-form leading '/' and strip query string '?' */
    if (raw[0] != '/') return 0;
    size_t path_end = raw_len;
    for (size_t i = 0; i < raw_len; i++) {
        unsigned char ch = (unsigned char)raw[i];
        if (ch == '\0' || ch == '#' || ch < 0x20U || ch == 0x7fU) return 0;
        if (ch == '?') {
            path_end = i;
            break;
        }
    }
    /* Reject path traversal / slash smuggling in path component */
    for (size_t i = 0; i < path_end; i++) {
        unsigned char ch = (unsigned char)raw[i];
        if (ch == '\\') return 0;
        if (ch == '%' && i + 2 < path_end) {
            unsigned char a = (unsigned char)raw[i + 1];
            unsigned char b = (unsigned char)raw[i + 2];
            if ((a == '2' && (b == 'f' || b == 'F' || b == 'e' || b == 'E')) ||
                (a == '5' && (b == 'c' || b == 'C')) ||
                (a == '0' && b == '0')) {
                return 0;
            }
        }
    }
    size_t out_len = 0;
    int prev_slash = 0;
    for (size_t i = 0; i < path_end; i++) {
        char ch = raw[i];
        if (ch == '/') {
            if (prev_slash) continue;
            prev_slash = 1;
        } else {
            prev_slash = 0;
        }
        if (out_len + 1 >= out_cap) return 0;
        out_path[out_len++] = ch;
    }
    if (out_len == 0) out_path[out_len++] = '/';
    out_path[out_len] = '\0';
    /* Reject dot segments (/.. or /../ or /.) */
    size_t seg_start = 1;
    for (size_t i = 1; i <= out_len; i++) {
        if (i == out_len || out_path[i] == '/') {
            size_t slen = i - seg_start;
            if (slen == 2 && out_path[seg_start] == '.' && out_path[seg_start + 1] == '.') return 0;
            if (slen == 1 && out_path[seg_start] == '.') return 0;
            seg_start = i + 1;
        }
    }
    return 1;
}

static int yaza_reactor_rule_matches_method(const YazaReactorRouteRule *rule, const char *method, size_t method_len) {
    if (rule->any_method) return 1;
    if (method_len == 0 || method_len > 32) return 0;
    char needle[40];
    needle[0] = '|';
    for (size_t i = 0; i < method_len; i++) {
        unsigned char ch = (unsigned char)method[i];
        if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - ('a' - 'A'));
        needle[1 + i] = (char)ch;
    }
    needle[1 + method_len] = '|';
    needle[2 + method_len] = '\0';
    return strstr(rule->methods_pipe, needle) != NULL;
}

static void yaza_reactor_resolve_route_policy(YazaReactorServerV1 *srv, const char *method, size_t method_len,
                                              const char *norm_path, size_t path_len, YazaReactorConn *c) {
    int32_t chosen_profile = srv->default_profile_idx;
    int32_t chosen_group = -1;
    uint32_t best_score = 0;
    int matched = 0;

    for (uint32_t i = 0; i < srv->route_count; i++) {
        const YazaReactorRouteRule *r = &srv->routes[i];
        if (!r->in_use) continue;
        if (!yaza_reactor_rule_matches_method(r, method, method_len)) continue;
        if (r->is_prefix) {
            if (path_len < r->pattern_len) continue;
            if (r->pattern_len > 0 && memcmp(norm_path, r->pattern, r->pattern_len) != 0) continue;
        } else {
            if (path_len != r->pattern_len) continue;
            if (memcmp(norm_path, r->pattern, r->pattern_len) != 0) continue;
        }
        if (!matched || r->specificity > best_score) {
            matched = 1;
            best_score = r->specificity;
            chosen_profile = r->profile_idx;
            chosen_group = r->group_idx;
        }
    }

    c->eff_profile_idx = chosen_profile;
    c->eff_group_idx = chosen_group;
    c->eff_max_body_bytes = srv->max_body_bytes;
    c->eff_read_timeout_ms = srv->read_timeout_ms;
    c->eff_retry_after_sec = srv->default_retry_after_sec > 0 ? srv->default_retry_after_sec : 1;
    c->eff_req_arena_budget = srv->default_req_arena_budget;
    c->eff_render_arena_budget = srv->default_render_arena_budget;
    c->eff_work_units = srv->default_work_units;

    if (chosen_profile >= 0 && (uint32_t)chosen_profile < srv->profile_count && srv->profiles[chosen_profile].in_use) {
        const YazaReactorProfile *p = &srv->profiles[chosen_profile];
        if (p->max_body_bytes >= 0) c->eff_max_body_bytes = p->max_body_bytes;
        if (p->read_timeout_ms > 0) c->eff_read_timeout_ms = p->read_timeout_ms;
        if (p->retry_after_sec > 0) c->eff_retry_after_sec = p->retry_after_sec;
        if (p->req_arena_budget > 0) c->eff_req_arena_budget = p->req_arena_budget;
        if (p->render_arena_budget > 0) c->eff_render_arena_budget = p->render_arena_budget;
        if (p->work_units > 0) c->eff_work_units = p->work_units;
    }
    if (chosen_group >= 0 && (uint32_t)chosen_group < srv->group_count && srv->groups[chosen_group].in_use) {
        const YazaReactorRouteGroup *g = &srv->groups[chosen_group];
        if (g->max_body_bytes >= 0) c->eff_max_body_bytes = g->max_body_bytes;
        if (g->read_timeout_ms > 0) c->eff_read_timeout_ms = g->read_timeout_ms;
        if (g->retry_after_sec > 0) c->eff_retry_after_sec = g->retry_after_sec;
        if (g->req_arena_budget > 0) c->eff_req_arena_budget = g->req_arena_budget;
        if (g->render_arena_budget > 0) c->eff_render_arena_budget = g->render_arena_budget;
        if (g->work_units > 0) c->eff_work_units = g->work_units;
    }
}

static void yaza_reactor_fill_slot(YazaReactorReqSlot *slot, YazaReactorLoop *loop, YazaReactorConn *c,
                                   int32_t conn_idx, uint64_t rgen, int32_t pidx, int32_t gidx,
                                   int is_head, int close_conn, const unsigned char *raw, size_t raw_len, int raw_is_heap) {
    slot->in_use = 1;
    slot->gen = rgen;
    slot->loop_index = loop->index;
    slot->conn_idx = conn_idx;
    slot->conn_gen = c->gen;
    slot->is_head = is_head;
    slot->close_conn = close_conn;
    slot->profile_idx = pidx;
    slot->group_idx = gidx;
    slot->req_arena_budget = c->eff_req_arena_budget;
    slot->render_arena_budget = c->eff_render_arena_budget;
    slot->work_units = c->eff_work_units;
    slot->q_next = NULL;
    memcpy(slot->peer_ip, c->peer_ip, sizeof(slot->peer_ip));
    slot->raw_len = raw_len;
    if (!raw_is_heap && raw_len <= sizeof(slot->inline_raw)) {
        if (raw_len > 0) memcpy(slot->inline_raw, raw, raw_len);
        slot->raw_bytes = slot->inline_raw;
        slot->raw_is_heap = 0;
    } else if (!raw_is_heap) {
        unsigned char *hcopy = (unsigned char *)malloc(raw_len);
        if (hcopy != NULL) memcpy(hcopy, raw, raw_len);
        slot->raw_bytes = hcopy;
        slot->raw_is_heap = 1;
    } else {
        slot->raw_bytes = (unsigned char *)raw;
        slot->raw_is_heap = 1;
    }
}

static int yaza_reactor_enqueue_request(YazaReactorLoop *loop, int32_t conn_idx,
                                        const unsigned char *raw, size_t raw_len, int raw_is_heap,
                                        int is_head, int close_conn) {
    YazaReactorServerV1 *srv = loop->srv;
    YazaReactorConn *c = &loop->conns[conn_idx];
    int32_t pidx = c->eff_profile_idx;
    int32_t gidx = c->eff_group_idx;

    int64_t inflight = atomic_load_explicit(&srv->in_flight, memory_order_relaxed);
    if (inflight >= srv->max_in_flight) {
        if (pidx >= 0 && (uint32_t)pidx < srv->profile_count) {
            atomic_fetch_add_explicit(&srv->profiles[pidx].rejected_503, 1, memory_order_relaxed);
        }
        if (gidx >= 0 && (uint32_t)gidx < srv->group_count) {
            atomic_fetch_add_explicit(&srv->groups[gidx].rejected_503, 1, memory_order_relaxed);
        }
        return 0;
    }

    if (srv->direct_mode) {
        if (atomic_load_explicit(&srv->stopping, memory_order_relaxed) != 0) return 0;
        if (pidx >= 0 && (uint32_t)pidx < srv->profile_count && srv->profiles[pidx].in_use) {
            YazaReactorProfile *prof = &srv->profiles[pidx];
            if (prof->max_in_flight > 0 &&
                atomic_load_explicit(&prof->in_flight, memory_order_relaxed) >= prof->max_in_flight) {
                atomic_fetch_add_explicit(&prof->rejected_503, 1, memory_order_relaxed);
                return 0;
            }
        }
        if (gidx >= 0 && (uint32_t)gidx < srv->group_count && srv->groups[gidx].in_use) {
            YazaReactorRouteGroup *grp = &srv->groups[gidx];
            if (grp->max_in_flight > 0 &&
                atomic_load_explicit(&grp->in_flight, memory_order_relaxed) >= grp->max_in_flight) {
                atomic_fetch_add_explicit(&grp->rejected_503, 1, memory_order_relaxed);
                return 0;
            }
        }
        if (loop->direct_free_top == 0) return 0;
        uint32_t chosen = loop->direct_free_stack[--loop->direct_free_top];
        if (srv->next_req_gen == 0 || srv->next_req_gen >= 0xffffffff0ULL) srv->next_req_gen = 1;
        uint64_t rgen = srv->next_req_gen++;
        YazaReactorReqSlot *slot = &srv->req_slots[chosen];
        yaza_reactor_fill_slot(slot, loop, c, conn_idx, rgen, pidx, gidx, is_head, close_conn, raw, raw_len, raw_is_heap);
        if (slot->raw_is_heap && slot->raw_bytes == NULL && raw_len > 0) {
            slot->in_use = 0;
            loop->direct_free_stack[loop->direct_free_top++] = chosen;
            return 0;
        }
        if (loop->direct_q_tail == NULL) {
            loop->direct_q_head = slot;
            loop->direct_q_tail = slot;
        } else {
            loop->direct_q_tail->q_next = slot;
            loop->direct_q_tail = slot;
        }
        atomic_fetch_add_explicit(&srv->in_flight, 1, memory_order_relaxed);
        if (pidx >= 0 && (uint32_t)pidx < srv->profile_count && srv->profiles[pidx].in_use) {
            atomic_fetch_add_explicit(&srv->profiles[pidx].in_flight, 1, memory_order_relaxed);
        }
        if (gidx >= 0 && (uint32_t)gidx < srv->group_count && srv->groups[gidx].in_use) {
            atomic_fetch_add_explicit(&srv->groups[gidx].in_flight, 1, memory_order_relaxed);
        }
        return 1;
    }

    pthread_mutex_lock(&srv->req_mutex);
    if (atomic_load_explicit(&srv->stopping, memory_order_acquire) != 0 ||
        atomic_load_explicit(&srv->in_flight, memory_order_acquire) >= srv->max_in_flight ||
        (!srv->direct_mode && (int64_t)srv->q_len >= srv->max_in_flight)) {
        if (pidx >= 0 && (uint32_t)pidx < srv->profile_count) {
            atomic_fetch_add_explicit(&srv->profiles[pidx].rejected_503, 1, memory_order_relaxed);
        }
        if (gidx >= 0 && (uint32_t)gidx < srv->group_count) {
            atomic_fetch_add_explicit(&srv->groups[gidx].rejected_503, 1, memory_order_relaxed);
        }
        pthread_mutex_unlock(&srv->req_mutex);
        return 0;
    }
    if (pidx >= 0 && (uint32_t)pidx < srv->profile_count && srv->profiles[pidx].in_use) {
        YazaReactorProfile *prof = &srv->profiles[pidx];
        if (prof->max_in_flight > 0 &&
            atomic_load_explicit(&prof->in_flight, memory_order_acquire) >= prof->max_in_flight) {
            atomic_fetch_add_explicit(&prof->rejected_503, 1, memory_order_relaxed);
            pthread_mutex_unlock(&srv->req_mutex);
            return 0;
        }
    }
    if (gidx >= 0 && (uint32_t)gidx < srv->group_count && srv->groups[gidx].in_use) {
        YazaReactorRouteGroup *grp = &srv->groups[gidx];
        if (grp->max_in_flight > 0 &&
            atomic_load_explicit(&grp->in_flight, memory_order_acquire) >= grp->max_in_flight) {
            atomic_fetch_add_explicit(&grp->rejected_503, 1, memory_order_relaxed);
            if (pidx >= 0 && (uint32_t)pidx < srv->profile_count) {
                atomic_fetch_add_explicit(&srv->profiles[pidx].rejected_503, 1, memory_order_relaxed);
            }
            pthread_mutex_unlock(&srv->req_mutex);
            return 0;
        }
    }

    if (srv->req_free_top == 0) {
        pthread_mutex_unlock(&srv->req_mutex);
        return 0;
    }
    uint32_t chosen = srv->req_free_stack[--srv->req_free_top];

    if (srv->next_req_gen == 0 || srv->next_req_gen >= 0xffffffff0ULL) srv->next_req_gen = 1;
    uint64_t rgen = srv->next_req_gen++;
    YazaReactorReqSlot *slot = &srv->req_slots[chosen];
    yaza_reactor_fill_slot(slot, loop, c, conn_idx, rgen, pidx, gidx, is_head, close_conn, raw, raw_len, raw_is_heap);
    if (slot->raw_is_heap && slot->raw_bytes == NULL && raw_len > 0) {
        slot->in_use = 0;
        srv->req_free_stack[srv->req_free_top++] = chosen;
        pthread_mutex_unlock(&srv->req_mutex);
        return 0;
    }

    if (srv->direct_mode) {
        if (loop->direct_q_tail == NULL) {
            loop->direct_q_head = slot;
            loop->direct_q_tail = slot;
        } else {
            loop->direct_q_tail->q_next = slot;
            loop->direct_q_tail = slot;
        }
    } else {
        if (srv->q_tail == NULL) {
            srv->q_head = slot;
            srv->q_tail = slot;
        } else {
            srv->q_tail->q_next = slot;
            srv->q_tail = slot;
        }
        srv->q_len += 1;
    }
    atomic_fetch_add_explicit(&srv->in_flight, 1, memory_order_acq_rel);
    if (pidx >= 0 && (uint32_t)pidx < srv->profile_count && srv->profiles[pidx].in_use) {
        atomic_fetch_add_explicit(&srv->profiles[pidx].in_flight, 1, memory_order_acq_rel);
    }
    if (gidx >= 0 && (uint32_t)gidx < srv->group_count && srv->groups[gidx].in_use) {
        atomic_fetch_add_explicit(&srv->groups[gidx].in_flight, 1, memory_order_acq_rel);
    }
    if (!srv->direct_mode) (void)pthread_cond_signal(&srv->req_not_empty);
    pthread_mutex_unlock(&srv->req_mutex);
    return 1;
}

static unsigned char *yaza_reactor_normalize_chunked_wire(const unsigned char *hdr, size_t hdr_end,
                                                          const unsigned char *body, size_t body_len,
                                                          size_t *out_len) {
    /* Strip Transfer-Encoding header and append exact Content-Length before blank line. */
    size_t cap = hdr_end + 64 + body_len;
    unsigned char *out = (unsigned char *)malloc(cap);
    if (out == NULL) return NULL;
    size_t pos = 0;
    /* Copy request line + non-TE headers up to final \r\n (at hdr_end - 2). */
    size_t hdr_body_end = hdr_end >= 2 ? hdr_end - 2 : hdr_end;
    size_t line_start = 0;
    int first_line = 1;
    while (line_start < hdr_body_end) {
        size_t line_end = line_start;
        while (line_end + 1 < hdr_body_end && !(hdr[line_end] == '\r' && hdr[line_end + 1] == '\n')) {
            line_end++;
        }
        if (hdr[line_end] == '\r' && line_end + 1 < hdr_body_end && hdr[line_end + 1] == '\n') {
            line_end += 2;
        } else {
            line_end = hdr_body_end;
        }
        size_t llen = line_end - line_start;
        int skip = 0;
        if (!first_line && llen >= 18 && yaza_reactor_strncasecmp_ascii((const char *)(hdr + line_start), "transfer-encoding:", 18) == 0) {
            skip = 1;
        }
        if (!skip) {
            memcpy(out + pos, hdr + line_start, llen);
            pos += llen;
        }
        first_line = 0;
        line_start = line_end;
    }
    int cl_n = snprintf((char *)(out + pos), 64, "Content-Length: %zu\r\n\r\n", body_len);
    if (cl_n <= 0) {
        free(out);
        return NULL;
    }
    pos += (size_t)cl_n;
    if (body_len > 0) {
        memcpy(out + pos, body, body_len);
        pos += body_len;
    }
    *out_len = pos;
    return out;
}

static void yaza_reactor_try_parse_conn(YazaReactorLoop *loop, int32_t conn_idx) {
    YazaReactorConn *c = &loop->conns[conn_idx];
    YazaReactorServerV1 *srv = loop->srv;
    if (!c->in_use || (c->state != YAZA_RCONN_READING_HDR && c->state != YAZA_RCONN_READING_BODY)) {
        return;
    }

    if (c->state == YAZA_RCONN_READING_HDR) {
        size_t hend = 0;
        if (!yaza_reactor_find_header_end(c->rbuf, c->rlen, &hend)) {
            if ((int64_t)c->rlen > srv->max_header_bytes) {
                atomic_fetch_add_explicit(&srv->rejected_431, 1, memory_order_relaxed);
                yaza_reactor_send_canned_error(loop, conn_idx, 431, "Request Header Fields Too Large",
                    NULL, "{\"error\":\"request headers exceed configured limit\"}");
            }
            return;
        }
        if ((int64_t)hend > srv->max_header_bytes) {
            atomic_fetch_add_explicit(&srv->rejected_431, 1, memory_order_relaxed);
            yaza_reactor_send_canned_error(loop, conn_idx, 431, "Request Header Fields Too Large",
                NULL, "{\"error\":\"request headers exceed configured limit\"}");
            return;
        }
        c->hdr_end = hend;
        c->is_head = (hend >= 5 && memcmp(c->rbuf, "HEAD ", 5) == 0) ? 1 : 0;
        c->chunked = 0;
        c->expect_continue = 0;
        c->client_close = 0;
        c->content_length = 0;
        c->eff_profile_idx = srv->default_profile_idx;
        c->eff_group_idx = -1;
        c->eff_max_body_bytes = srv->max_body_bytes;
        c->eff_read_timeout_ms = srv->read_timeout_ms;
        c->eff_retry_after_sec = srv->default_retry_after_sec > 0 ? srv->default_retry_after_sec : 1;
        c->eff_req_arena_budget = srv->default_req_arena_budget;
        c->eff_render_arena_budget = srv->default_render_arena_budget;
        c->eff_work_units = srv->default_work_units;

        char norm_path[2048];
        norm_path[0] = '/';
        norm_path[1] = '\0';
        const char *req_method = NULL;
        size_t req_method_len = 0;

        int has_cl = 0;
        int has_te = 0;
        size_t pos = 0;
        int first = 1;
        while (pos + 1 < hend - 2) {
            size_t eol = pos;
            while (eol + 1 < hend && !(c->rbuf[eol] == '\r' && c->rbuf[eol + 1] == '\n')) eol++;
            const char *line = (const char *)(c->rbuf + pos);
            size_t llen = eol - pos;
            if (!first && llen > 0) {
                const char *colon = (const char *)memchr(line, ':', llen);
                if (colon == NULL) {
                    atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                    yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                        NULL, "{\"error\":\"malformed HTTP header line\"}");
                    return;
                }
                size_t klen = (size_t)(colon - line);
                const char *val = colon + 1;
                size_t vlen = llen - klen - 1;
                if (klen == 14 && yaza_reactor_strncasecmp_ascii(line, "Content-Length", 14) == 0) {
                    int64_t parsed_cl = -1;
                    if (!yaza_reactor_parse_u64_strict(val, vlen, &parsed_cl)) {
                        atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                        yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                            NULL, "{\"error\":\"invalid Content-Length header\"}");
                        return;
                    }
                    if (has_cl && parsed_cl != c->content_length) {
                        atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                        yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                            NULL, "{\"error\":\"conflicting Content-Length headers\"}");
                        return;
                    }
                    has_cl = 1;
                    c->content_length = parsed_cl;
                } else if (klen == 17 && yaza_reactor_strncasecmp_ascii(line, "Transfer-Encoding", 17) == 0) {
                    has_te = 1;
                    if (yaza_reactor_contains_ci(val, vlen, "chunked")) {
                        c->chunked = 1;
                    } else {
                        atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                        yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                            NULL, "{\"error\":\"unsupported Transfer-Encoding\"}");
                        return;
                    }
                } else if (klen == 10 && yaza_reactor_strncasecmp_ascii(line, "Connection", 10) == 0) {
                    if (yaza_reactor_contains_ci(val, vlen, "close")) c->client_close = 1;
                } else if (klen == 6 && yaza_reactor_strncasecmp_ascii(line, "Expect", 6) == 0) {
                    if (yaza_reactor_contains_ci(val, vlen, "100-continue")) c->expect_continue = 1;
                }
            } else if (first) {
                const char *sp1 = (const char *)memchr(line, ' ', llen);
                const char *sp2 = sp1 ? (const char *)memchr(sp1 + 1, ' ', llen - (size_t)(sp1 + 1 - line)) : NULL;
                if (sp1 == NULL || sp2 == NULL || sp1 == line || sp2 == sp1 + 1) {
                    atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                    yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                        NULL, "{\"error\":\"malformed HTTP request line\"}");
                    return;
                }
                req_method = line;
                req_method_len = (size_t)(sp1 - line);
                const char *target = sp1 + 1;
                size_t target_len = (size_t)(sp2 - target);
                const char *ver = sp2 + 1;
                size_t ver_len = llen - (size_t)(ver - line);
                if (req_method_len == 0 || req_method_len > 16 || ver_len != 8 ||
                    memcmp(ver, "HTTP/1.", 7) != 0 || (ver[7] != '0' && ver[7] != '1') ||
                    !yaza_reactor_canonicalize_target(target, target_len, norm_path, sizeof(norm_path))) {
                    atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                    yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                        NULL, "{\"error\":\"invalid HTTP request target or version\"}");
                    return;
                }
                /* HTTP/1.0 closes by default unless Keep-Alive requested. */
                if (ver[7] == '0' &&
                    !yaza_reactor_contains_ci((const char *)c->rbuf, hend, "Connection: keep-alive")) {
                    c->client_close = 1;
                }
            }
            first = 0;
            pos = eol + 2;
        }
        if (has_cl && has_te) {
            atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
            yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                NULL, "{\"error\":\"conflicting Content-Length and Transfer-Encoding\"}");
            return;
        }
        if (req_method != NULL) {
            yaza_reactor_resolve_route_policy(srv, req_method, req_method_len, norm_path, strlen(norm_path), c);
        }
        if (c->content_length > c->eff_max_body_bytes || (c->chunked && c->eff_max_body_bytes == 0)) {
            atomic_fetch_add_explicit(&srv->rejected_413, 1, memory_order_relaxed);
            if (c->eff_profile_idx >= 0 && (uint32_t)c->eff_profile_idx < srv->profile_count) {
                atomic_fetch_add_explicit(&srv->profiles[c->eff_profile_idx].rejected_413, 1, memory_order_relaxed);
            }
            yaza_reactor_send_canned_error(loop, conn_idx, 413, "Payload Too Large",
                NULL, "{\"error\":\"request body exceeds configured endpoint limit\"}");
            return;
        }
        if (c->expect_continue && !c->sent_100) {
            static const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";
            ssize_t ignored = send(c->fd, cont, sizeof(cont) - 1, MSG_NOSIGNAL);
            (void)ignored;
            c->sent_100 = 1;
        }
        c->state = YAZA_RCONN_READING_BODY;
    }

    if (c->state == YAZA_RCONN_READING_BODY) {
        unsigned char *req_wire = NULL;
        size_t req_wire_len = 0;
        size_t consumed = 0;

        int req_is_heap = 0;
        if (c->chunked) {
            unsigned char *decoded_body = NULL;
            size_t decoded_len = 0;
            size_t chunk_consumed = 0;
            YazaChunkStatus st = yaza_reactor_decode_chunked(
                c->rbuf + c->hdr_end, c->rlen - c->hdr_end,
                c->eff_max_body_bytes, &chunk_consumed, &decoded_body, &decoded_len);
            if (st == YAZA_CHUNK_NEED_MORE) return;
            if (st == YAZA_CHUNK_TOO_LARGE) {
                atomic_fetch_add_explicit(&srv->rejected_413, 1, memory_order_relaxed);
                if (c->eff_profile_idx >= 0 && (uint32_t)c->eff_profile_idx < srv->profile_count) {
                    atomic_fetch_add_explicit(&srv->profiles[c->eff_profile_idx].rejected_413, 1, memory_order_relaxed);
                }
                yaza_reactor_send_canned_error(loop, conn_idx, 413, "Payload Too Large",
                    NULL, "{\"error\":\"chunked request body exceeds configured endpoint limit\"}");
                return;
            }
            if (st == YAZA_CHUNK_BAD) {
                atomic_fetch_add_explicit(&srv->rejected_400, 1, memory_order_relaxed);
                yaza_reactor_send_canned_error(loop, conn_idx, 400, "Bad Request",
                    NULL, "{\"error\":\"malformed chunked request body\"}");
                return;
            }
            req_wire = yaza_reactor_normalize_chunked_wire(c->rbuf, c->hdr_end, decoded_body, decoded_len, &req_wire_len);
            free(decoded_body);
            if (req_wire == NULL) {
                yaza_reactor_close_conn(loop, conn_idx);
                return;
            }
            req_is_heap = 1;
            consumed = c->hdr_end + chunk_consumed;
        } else {
            size_t needed = c->hdr_end + (size_t)c->content_length;
            if (c->rlen < needed) return;
            req_wire = c->rbuf;
            req_wire_len = needed;
            req_is_heap = 0;
            consumed = needed;
        }

        c->keepalive_served += 1;
        int should_close = c->client_close || (c->keepalive_served >= srv->max_keepalive);

        int enq_ok = yaza_reactor_enqueue_request(loop, conn_idx, req_wire, req_wire_len, req_is_heap, c->is_head, should_close);
        /* Preserve pipelined trailing bytes for subsequent keep-alive request! */
        size_t rem = c->rlen - consumed;
        if (rem > 0) {
            memmove(c->rbuf, c->rbuf + consumed, rem);
        }
        c->rlen = rem;

        if (!enq_ok) {
            if (req_is_heap) free(req_wire);
            atomic_fetch_add_explicit(&srv->rejected_503, 1, memory_order_relaxed);
            int64_t retry_sec = c->eff_retry_after_sec > 0 ? c->eff_retry_after_sec : 1;
            char retry_hdr[64];
            snprintf(retry_hdr, sizeof(retry_hdr), "Retry-After: %lld\r\n", (long long)retry_sec);
            yaza_reactor_send_canned_error(loop, conn_idx, 503, "Service Unavailable",
                retry_hdr, "{\"error\":\"bulkhead overloaded; max_in_flight reached\"}");
            return;
        }

        c->state = YAZA_RCONN_WAITING_APP;
        if (!srv->direct_mode) {
            (void)yaza_reactor_event_add_fd(loop, c->fd, conn_idx, 0, 0);
        }
    }
}

static void yaza_reactor_handle_readable(YazaReactorLoop *loop, int32_t conn_idx) {
    YazaReactorConn *c = &loop->conns[conn_idx];
    if (!c->in_use) return;
    if (c->state == YAZA_RCONN_WAITING_APP || c->state == YAZA_RCONN_WRITING) return;

    int64_t now = yaza_rt_v1_monotonic_ms();
    if (c->rlen == 0 && c->state == YAZA_RCONN_READING_HDR) {
        c->started_read_ms = now;
    }
    c->last_active_ms = now;

    for (;;) {
        size_t body_cap = (c->state == YAZA_RCONN_READING_BODY)
            ? (size_t)(c->eff_max_body_bytes >= 0 ? c->eff_max_body_bytes : 0)
            : (size_t)(loop->srv->max_effective_body_bytes >= 0 ? loop->srv->max_effective_body_bytes : 0);
        size_t max_allowed = (size_t)loop->srv->max_header_bytes + body_cap + 65536U;
        if (c->rcap - c->rlen < 4096U) {
            size_t new_cap = c->rcap == 0 ? 16384U : c->rcap * 2U;
            if (new_cap > max_allowed) new_cap = max_allowed;
            if (new_cap <= c->rlen) {
                atomic_fetch_add_explicit(&loop->srv->rejected_413, 1, memory_order_relaxed);
                if (c->state == YAZA_RCONN_READING_BODY && c->eff_profile_idx >= 0 &&
                    (uint32_t)c->eff_profile_idx < loop->srv->profile_count) {
                    atomic_fetch_add_explicit(&loop->srv->profiles[c->eff_profile_idx].rejected_413, 1, memory_order_relaxed);
                }
                yaza_reactor_send_canned_error(loop, conn_idx, 413, "Payload Too Large",
                    NULL, "{\"error\":\"request exceeds maximum buffer limit\"}");
                return;
            }
            unsigned char *nb = (unsigned char *)realloc(c->rbuf, new_cap);
            if (nb == NULL) {
                yaza_reactor_close_conn(loop, conn_idx);
                return;
            }
            c->rbuf = nb;
            c->rcap = new_cap;
        }
        ssize_t n = recv(c->fd, (char *)(c->rbuf + c->rlen), c->rcap - c->rlen, 0);
        if (n > 0) {
            c->rlen += (size_t)n;
            yaza_reactor_try_parse_conn(loop, conn_idx);
            if (!c->in_use || c->state == YAZA_RCONN_WAITING_APP || c->state == YAZA_RCONN_WRITING) return;
            continue;
        }
        if (n == 0) {
            yaza_reactor_close_conn(loop, conn_idx);
            return;
        }
        if (yaza_net_v1_last_eintr()) continue;
        if (yaza_net_v1_last_wouldblock()) {
            if (!loop->srv->direct_mode &&
                (c->state == YAZA_RCONN_READING_HDR || c->state == YAZA_RCONN_READING_BODY)) {
                (void)yaza_reactor_event_add_fd(loop, c->fd, conn_idx, 1, 0);
            }
            break;
        }
        yaza_reactor_close_conn(loop, conn_idx);
        return;
    }
}

static void yaza_reactor_reset_conn_for_keepalive(YazaReactorLoop *loop, int32_t conn_idx) {
    YazaReactorConn *c = &loop->conns[conn_idx];
    int64_t now = yaza_rt_v1_monotonic_ms();
    c->state = YAZA_RCONN_READING_HDR;
    c->hdr_end = 0;
    c->chunked = 0;
    c->expect_continue = 0;
    c->sent_100 = 0;
    c->is_head = 0;
    c->client_close = 0;
    c->content_length = 0;
    c->eff_profile_idx = loop->srv->default_profile_idx;
    c->eff_group_idx = -1;
    c->eff_max_body_bytes = loop->srv->max_body_bytes;
    c->eff_read_timeout_ms = loop->srv->read_timeout_ms;
    c->eff_retry_after_sec = loop->srv->default_retry_after_sec > 0 ? loop->srv->default_retry_after_sec : 1;
    c->eff_req_arena_budget = loop->srv->default_req_arena_budget;
    c->eff_render_arena_budget = loop->srv->default_render_arena_budget;
    c->eff_work_units = loop->srv->default_work_units;
    c->started_read_ms = now;
    c->last_active_ms = now;
    if (!loop->srv->direct_mode) {
        (void)yaza_reactor_event_add_fd(loop, c->fd, conn_idx, 1, 0);
    } else if (!c->armed_read) {
        (void)yaza_reactor_event_add_fd(loop, c->fd, conn_idx, 1, 0);
    }
    if (c->rlen > 0) {
        yaza_reactor_try_parse_conn(loop, conn_idx);
    }
}

#if defined(YAZA_REACTOR_USE_KQUEUE) || defined(YAZA_REACTOR_USE_EPOLL)
static void yaza_reactor_handle_writable(YazaReactorLoop *loop, int32_t conn_idx) {
    YazaReactorConn *c = &loop->conns[conn_idx];
    if (!c->in_use || c->state != YAZA_RCONN_WRITING) return;
    while (c->woff < c->wlen) {
        ssize_t n = send(c->fd, (const char *)(c->wbuf + c->woff), c->wlen - c->woff, MSG_NOSIGNAL);
        if (n > 0) {
            c->woff += (size_t)n;
            c->last_active_ms = yaza_rt_v1_monotonic_ms();
            continue;
        }
        if (n < 0 && yaza_net_v1_last_eintr()) continue;
        if (n < 0 && yaza_net_v1_last_wouldblock()) return;
        yaza_reactor_close_conn(loop, conn_idx);
        return;
    }
    if (c->wbuf_is_heap) free(c->wbuf);
    c->wbuf = NULL;
    c->wbuf_is_heap = 0;
    c->wlen = 0;
    c->woff = 0;
    if (c->close_after_write || atomic_load_explicit(&loop->srv->stopping, memory_order_relaxed) != 0) {
        yaza_reactor_close_conn(loop, conn_idx);
        return;
    }
    yaza_reactor_reset_conn_for_keepalive(loop, conn_idx);
}
#endif

static void yaza_reactor_attach_accepted(YazaReactorLoop *loop, yaza_net_sock_t cfd, const struct sockaddr_storage *opt_ss) {
    YazaReactorServerV1 *srv = loop->srv;
    struct sockaddr_storage ss_local;
    const struct sockaddr_storage *ss_ptr = opt_ss;
    if (ss_ptr == NULL) {
        memset(&ss_local, 0, sizeof(ss_local));
        socklen_t slen = sizeof(ss_local);
        if (getpeername(cfd, (struct sockaddr *)&ss_local, &slen) == 0) {
            ss_ptr = &ss_local;
        }
    }
    (void)yaza_reactor_set_sock_opts(cfd, 0);
    int32_t chosen = -1;
    if (loop->conn_free_top > 0) {
        chosen = loop->conn_free_stack[--loop->conn_free_top];
    } else if (loop->conns_cap < 16384U) {
        size_t old_cap = loop->conns_cap;
        size_t new_cap = old_cap * 2U;
        YazaReactorConn *nc = (YazaReactorConn *)realloc(loop->conns, new_cap * sizeof(YazaReactorConn));
        int32_t *nfs = (int32_t *)realloc(loop->conn_free_stack, new_cap * sizeof(int32_t));
        if (nc != NULL && nfs != NULL) {
            memset(nc + old_cap, 0, (new_cap - old_cap) * sizeof(YazaReactorConn));
            loop->conns = nc;
            loop->conn_free_stack = nfs;
            loop->conns_cap = new_cap;
            loop->conn_free_cap = new_cap;
            for (size_t idx = new_cap; idx > old_cap + 1U; idx--) {
                loop->conn_free_stack[loop->conn_free_top++] = (int32_t)(idx - 1U);
            }
            chosen = (int32_t)old_cap;
        } else {
            if (nc != NULL) loop->conns = nc;
            if (nfs != NULL) loop->conn_free_stack = nfs;
        }
    }
    if (chosen < 0) {
        (void)yaza_net_v1_close_sock(cfd);
        return;
    }
    static _Atomic uint64_t conn_gen_seq = 1;
    YazaReactorConn *c = &loop->conns[chosen];
    memset(c, 0, sizeof(*c));
    c->in_use = 1;
    c->fd = cfd;
    c->gen = atomic_fetch_add_explicit(&conn_gen_seq, 1, memory_order_relaxed);
    c->state = YAZA_RCONN_READING_HDR;
    if (ss_ptr != NULL) {
        yaza_reactor_format_peer_ip(ss_ptr, c->peer_ip, sizeof(c->peer_ip));
    }
    int64_t now = yaza_rt_v1_monotonic_ms();
    c->started_read_ms = now;
    c->last_active_ms = now;
    loop->conns_active += 1;
    atomic_fetch_add_explicit(&srv->accepted_conns, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&srv->active_conns, 1, memory_order_relaxed);
    if (!yaza_reactor_event_add_fd(loop, cfd, chosen, 1, 0)) {
        yaza_reactor_close_conn(loop, chosen);
    } else {
        yaza_reactor_handle_readable(loop, chosen);
    }
}

static void yaza_reactor_drain_accepted(YazaReactorLoop *loop) {
    yaza_net_sock_t local_stack[64];
    yaza_net_sock_t *batch = local_stack;
    size_t count = 0;
    pthread_mutex_lock(&loop->resp_mutex);
    count = loop->accept_q_len;
    if (count > 0) {
        if (count > 64U) {
            batch = (yaza_net_sock_t *)malloc(count * sizeof(yaza_net_sock_t));
            if (batch == NULL) {
                batch = local_stack;
                count = 64U;
            }
        }
        memcpy(batch, loop->accept_q, count * sizeof(yaza_net_sock_t));
        if (count < loop->accept_q_len) {
            memmove(loop->accept_q, loop->accept_q + count, (loop->accept_q_len - count) * sizeof(yaza_net_sock_t));
            loop->accept_q_len -= count;
        } else {
            loop->accept_q_len = 0;
        }
        atomic_store_explicit(&loop->accept_pending_count, (uint32_t)loop->accept_q_len, memory_order_release);
    }
    pthread_mutex_unlock(&loop->resp_mutex);
    for (size_t i = 0; i < count; i++) {
        yaza_reactor_attach_accepted(loop, batch[i], NULL);
    }
    if (batch != local_stack) free(batch);
}

#if defined(YAZA_REACTOR_USE_KQUEUE) || defined(YAZA_REACTOR_USE_EPOLL)
static void yaza_reactor_accept_pending(YazaReactorLoop *loop) {
    YazaReactorServerV1 *srv = loop->srv;
    if (atomic_load_explicit(&srv->stopping, memory_order_relaxed) != 0) return;

    for (int iter = 0; iter < 128; iter++) {
        struct sockaddr_storage ss;
        socklen_t sslen = sizeof(ss);
        yaza_net_sock_t cfd = accept(loop->listen_fd, (struct sockaddr *)&ss, &sslen);
        if (cfd == YAZA_NET_INVALID_SOCKET) {
            if (yaza_net_v1_last_eintr()) continue;
            break;
        }
        if (srv->reactor_count > 1U) {
            uint32_t rr = atomic_fetch_add_explicit(&srv->accept_rr, 1U, memory_order_relaxed);
            YazaReactorLoop *target = &srv->loops[rr % srv->reactor_count];
            if (target != loop) {
                int pushed = 0;
                int was_empty = 0;
                pthread_mutex_lock(&target->resp_mutex);
                if (target->accept_q_len == target->accept_q_cap) {
                    size_t ncap = target->accept_q_cap == 0 ? 32U : target->accept_q_cap * 2U;
                    yaza_net_sock_t *nq = (yaza_net_sock_t *)realloc(target->accept_q, ncap * sizeof(yaza_net_sock_t));
                    if (nq != NULL) {
                        target->accept_q = nq;
                        target->accept_q_cap = ncap;
                    }
                }
                if (target->accept_q_len < target->accept_q_cap) {
                    was_empty = (target->accept_q_len == 0U);
                    target->accept_q[target->accept_q_len++] = cfd;
                    atomic_store_explicit(&target->accept_pending_count, (uint32_t)target->accept_q_len, memory_order_release);
                    pushed = 1;
                }
                pthread_mutex_unlock(&target->resp_mutex);
                if (pushed) {
                    if (was_empty) yaza_reactor_loop_wakeup(target);
                    continue;
                }
            }
        }
        yaza_reactor_attach_accepted(loop, cfd, &ss);
    }
}
#endif

static void yaza_reactor_write_direct_to_conn(YazaReactorLoop *loop, int32_t conn_idx, uint64_t conn_gen,
                                              const unsigned char *data, size_t len, int is_heap_owner, int close_after) {
    if (conn_idx < 0 || (size_t)conn_idx >= loop->conns_cap) {
        if (is_heap_owner) free((void *)data);
        return;
    }
    YazaReactorConn *c = &loop->conns[conn_idx];
    if (!c->in_use || c->gen != conn_gen) {
        if (is_heap_owner) free((void *)data);
        return;
    }
    if (c->wbuf_is_heap) free(c->wbuf);
    c->wbuf = NULL;
    c->wbuf_is_heap = 0;
    c->wlen = 0;
    c->woff = 0;
    c->close_after_write = close_after;

    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(c->fd, (const char *)(data + sent), len - sent, MSG_NOSIGNAL);
        if (n > 0) {
            sent += (size_t)n;
            continue;
        }
        if (n < 0 && yaza_net_v1_last_eintr()) continue;
        if (n < 0 && yaza_net_v1_last_wouldblock()) {
            size_t rem = len - sent;
            if (is_heap_owner && sent == 0) {
                c->wbuf = (unsigned char *)data;
                c->wbuf_is_heap = 1;
            } else if (rem <= sizeof(c->inline_wbuf)) {
                memcpy(c->inline_wbuf, data + sent, rem);
                c->wbuf = c->inline_wbuf;
                c->wbuf_is_heap = 0;
                if (is_heap_owner) free((void *)data);
            } else {
                unsigned char *wb = (unsigned char *)malloc(rem);
                if (wb == NULL) {
                    if (is_heap_owner) free((void *)data);
                    yaza_reactor_close_conn(loop, conn_idx);
                    return;
                }
                memcpy(wb, data + sent, rem);
                c->wbuf = wb;
                c->wbuf_is_heap = 1;
                if (is_heap_owner) free((void *)data);
            }
            c->wlen = rem;
            c->woff = 0;
            c->state = YAZA_RCONN_WRITING;
            c->last_active_ms = yaza_rt_v1_monotonic_ms();
            (void)yaza_reactor_event_add_fd(loop, c->fd, conn_idx, 0, 1);
            return;
        }
        if (is_heap_owner) free((void *)data);
        yaza_reactor_close_conn(loop, conn_idx);
        return;
    }

    if (is_heap_owner) free((void *)data);
    if (close_after || atomic_load_explicit(&loop->srv->stopping, memory_order_relaxed) != 0) {
        yaza_reactor_close_conn(loop, conn_idx);
        return;
    }
    yaza_reactor_reset_conn_for_keepalive(loop, conn_idx);
}

static void yaza_reactor_drain_responses(YazaReactorLoop *loop) {
    pthread_mutex_lock(&loop->resp_mutex);
    YazaReactorRespMsg *msg = loop->resp_head;
    loop->resp_head = NULL;
    loop->resp_tail = NULL;
    pthread_mutex_unlock(&loop->resp_mutex);

    YazaReactorRespMsg *ret_head = NULL;
    YazaReactorRespMsg *ret_tail = NULL;
    size_t ret_cnt = 0;
    while (msg != NULL) {
        YazaReactorRespMsg *next = msg->next;
        const unsigned char *src = msg->is_heap ? msg->bytes : msg->inline_buf;
        yaza_reactor_write_direct_to_conn(loop, msg->conn_idx, msg->conn_gen, src, msg->len, msg->is_heap, msg->close_after_write);
        msg->bytes = NULL;
        msg->is_heap = 0;
        msg->len = 0;
        if (loop->resp_pool_count + ret_cnt < 256U) {
            msg->next = ret_head;
            if (ret_tail == NULL) ret_tail = msg;
            ret_head = msg;
            ret_cnt += 1U;
        } else {
            free(msg);
        }
        msg = next;
    }
    if (ret_head != NULL) {
        pthread_mutex_lock(&loop->resp_mutex);
        ret_tail->next = loop->resp_pool;
        loop->resp_pool = ret_head;
        loop->resp_pool_count += ret_cnt;
        pthread_mutex_unlock(&loop->resp_mutex);
    }
}

static void yaza_reactor_sweep_timeouts(YazaReactorLoop *loop) {
    YazaReactorServerV1 *srv = loop->srv;
    int64_t now = yaza_rt_v1_monotonic_ms();
    int stopping = atomic_load_explicit(&srv->stopping, memory_order_relaxed);
    for (size_t i = 0; i < loop->conns_cap; i++) {
        YazaReactorConn *c = &loop->conns[i];
        if (!c->in_use) continue;
        if (c->state == YAZA_RCONN_READING_HDR || c->state == YAZA_RCONN_READING_BODY) {
            if (stopping) {
                yaza_reactor_close_conn(loop, (int32_t)i);
                continue;
            }
            if (c->rlen == 0 && c->state == YAZA_RCONN_READING_HDR) {
                if (now - c->last_active_ms >= srv->idle_timeout_ms) {
                    yaza_reactor_close_conn(loop, (int32_t)i);
                }
            } else {
                int64_t eff_rt = (c->state == YAZA_RCONN_READING_BODY && c->eff_read_timeout_ms > 0)
                    ? c->eff_read_timeout_ms
                    : srv->read_timeout_ms;
                if (now - c->started_read_ms >= eff_rt) {
                    atomic_fetch_add_explicit(&srv->rejected_408, 1, memory_order_relaxed);
                    yaza_reactor_send_canned_error(loop, (int32_t)i, 408, "Request Timeout",
                        NULL, "{\"error\":\"request read deadline exceeded\"}");
                }
            }
        } else if (c->state == YAZA_RCONN_WRITING) {
            if (now - c->last_active_ms >= srv->read_timeout_ms) {
                yaza_reactor_close_conn(loop, (int32_t)i);
            }
        }
    }
}

static int yaza_reactor_step_loop(YazaReactorLoop *loop, int wait_ms) {
    YazaReactorServerV1 *srv = loop->srv;
    if (atomic_load_explicit(&srv->stopping, memory_order_relaxed) != 0 && loop->listen_fd != YAZA_NET_INVALID_SOCKET) {
#if defined(YAZA_REACTOR_USE_KQUEUE)
        struct kevent del;
        EV_SET(&del, (uintptr_t)loop->listen_fd, EVFILT_READ, EV_DELETE, 0, 0, NULL);
        (void)kevent(loop->wake_fd, &del, 1, NULL, 0, NULL);
#elif defined(YAZA_REACTOR_USE_EPOLL)
        (void)epoll_ctl(loop->wake_fd, EPOLL_CTL_DEL, loop->listen_fd, NULL);
#endif
        (void)yaza_net_v1_close_sock(loop->listen_fd);
        loop->listen_fd = YAZA_NET_INVALID_SOCKET;
    }

#if defined(YAZA_REACTOR_USE_KQUEUE)
    struct kevent evs[128];
    struct timespec ts;
    ts.tv_sec = wait_ms / 1000;
    ts.tv_nsec = (long)(wait_ms % 1000) * 1000000L;
    int n = kevent(loop->wake_fd, NULL, 0, evs, 128, &ts);
    if (n < 0) {
        if (errno == EINTR) return 1;
        return 0;
    }
    for (int i = 0; i < n; i++) {
        if (evs[i].filter == EVFILT_USER) continue;
        int32_t tag = (int32_t)(intptr_t)evs[i].udata;
        if (tag == -1) {
            yaza_reactor_accept_pending(loop);
        } else if (tag >= 0 && (size_t)tag < loop->conns_cap) {
            if (evs[i].flags & EV_ERROR) {
                yaza_reactor_close_conn(loop, tag);
            } else if (evs[i].filter == EVFILT_READ) {
                if (!srv->direct_mode) {
                    loop->conns[tag].armed_read = 0U;
                }
                yaza_reactor_handle_readable(loop, tag);
            } else if (evs[i].filter == EVFILT_WRITE) {
                yaza_reactor_handle_writable(loop, tag);
            }
        }
    }
#elif defined(YAZA_REACTOR_USE_EPOLL)
    struct epoll_event evs[128];
    int n = epoll_wait(loop->wake_fd, evs, 128, wait_ms);
    if (n < 0) {
        if (errno == EINTR) return 1;
        return 0;
    }
    for (int i = 0; i < n; i++) {
        int64_t tag = (int64_t)evs[i].data.u64;
        if (tag == -2LL) {
            uint64_t val = 0;
            ssize_t ignored = read(loop->event_fd, &val, sizeof(val));
            (void)ignored;
        } else if (tag == -1LL) {
            yaza_reactor_accept_pending(loop);
        } else if (tag >= 0 && (size_t)tag < loop->conns_cap) {
            uint32_t events = evs[i].events;
            if (events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
                if (events & EPOLLIN) yaza_reactor_handle_readable(loop, (int32_t)tag);
                if (loop->conns[tag].in_use && (events & (EPOLLERR | EPOLLHUP))) {
                    yaza_reactor_close_conn(loop, (int32_t)tag);
                }
            } else {
                if (events & EPOLLIN) yaza_reactor_handle_readable(loop, (int32_t)tag);
                if (events & EPOLLOUT) yaza_reactor_handle_writable(loop, (int32_t)tag);
            }
        }
    }
#else
    (void)wait_ms;
#endif
    if (atomic_load_explicit(&loop->accept_pending_count, memory_order_acquire) != 0U) {
        yaza_reactor_drain_accepted(loop);
    }
    if (!srv->direct_mode || loop->resp_head != NULL) {
        yaza_reactor_drain_responses(loop);
    }
    int64_t now = yaza_rt_v1_monotonic_ms();
    if (now - loop->last_sweep_ms >= 200) {
        yaza_reactor_sweep_timeouts(loop);
        loop->last_sweep_ms = now;
    }
    return 1;
}

static void *yaza_reactor_loop_thread(void *opaque) {
    YazaReactorLoop *loop = (YazaReactorLoop *)opaque;
    YazaReactorServerV1 *srv = loop->srv;
    loop->last_sweep_ms = yaza_rt_v1_monotonic_ms();

    while (atomic_load_explicit(&srv->force_close, memory_order_acquire) == 0 &&
           (atomic_load_explicit(&srv->stopping, memory_order_acquire) == 0 || loop->conns_active > 0)) {
        if (!yaza_reactor_step_loop(loop, 100)) break;
        if (atomic_load_explicit(&srv->stopping, memory_order_relaxed) != 0 && loop->conns_active == 0) {
            break;
        }
    }
    for (size_t i = 0; i < loop->conns_cap; i++) {
        if (loop->conns[i].in_use) yaza_reactor_close_conn(loop, (int32_t)i);
    }
    return NULL;
}

int32_t yaza_reactor_v1_server_create(const YazaTextV1 *host, int64_t port, int64_t backlog,
                                      int64_t reactor_threads, int64_t *out_handle, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = (char *)"invalid reactor server arguments";
    if (out_handle == NULL) return 0;
    *out_handle = 0;
    *out_error = NULL;

    if (port < 0 || port > 65535) {
        *out_error = (char *)"reactor port must be between 0 and 65535";
        return 0;
    }
    if (host != NULL && host->length > 0 &&
        (host->data == NULL || host->length >= 256 ||
         memchr(host->data, '\0', (size_t)host->length) != NULL)) {
        *out_error = (char *)"reactor bind host is invalid or too long";
        return 0;
    }
    yaza_net_v1_ensure_init();
    yaza_rt_v1_init();

    uint32_t rcount = 1;
    if (reactor_threads <= 0) {
        int64_t cpus = yaza_rt_v1_processor_count();
        int64_t half = cpus / 2;
        if (half < 2) half = 2;
        if (half > 8) half = 8;
        rcount = (uint32_t)half;
    } else if (reactor_threads > 16) {
        rcount = 16;
    } else {
        rcount = (uint32_t)reactor_threads;
    }

    int eff_backlog = backlog <= 0 ? 1024 : (backlog > 4096 ? 4096 : (int)backlog);
    YazaReactorServerV1 *srv = (YazaReactorServerV1 *)calloc(1, sizeof(YazaReactorServerV1));
    if (srv == NULL) {
        *out_error = (char *)"out of memory allocating reactor server";
        return 0;
    }
    if (host != NULL && host->data != NULL && host->length > 0) {
        memcpy(srv->host, host->data, (size_t)host->length);
        srv->host[host->length] = '\0';
    } else {
        snprintf(srv->host, sizeof(srv->host), "127.0.0.1");
    }
    srv->port = port;
    srv->backlog = eff_backlog;
    srv->reactor_count = rcount;
    srv->max_body_bytes = YAZA_REACTOR_DEFAULT_BODY_MAX;
    srv->max_effective_body_bytes = YAZA_REACTOR_DEFAULT_BODY_MAX;
    srv->max_header_bytes = YAZA_REACTOR_DEFAULT_HEADER_MAX;
    srv->max_in_flight = 128;
    srv->read_timeout_ms = YAZA_REACTOR_DEFAULT_READ_TIMEOUT_MS;
    srv->idle_timeout_ms = YAZA_REACTOR_DEFAULT_IDLE_TIMEOUT_MS;
    srv->max_keepalive = YAZA_REACTOR_DEFAULT_MAX_KEEPALIVE;
    srv->default_profile_idx = -1;
    srv->default_retry_after_sec = 1;
    const char *env_direct = getenv("YAZA_REACTOR_DIRECT");
    srv->direct_mode = (env_direct != NULL && strcmp(env_direct, "1") == 0) ? 1 : 0;
    srv->req_slots_cap = 4096;
    srv->next_req_gen = 1;
    srv->req_slots = (YazaReactorReqSlot *)calloc(srv->req_slots_cap, sizeof(YazaReactorReqSlot));
    srv->req_free_stack = (uint32_t *)malloc(srv->req_slots_cap * sizeof(uint32_t));
    srv->loops = (YazaReactorLoop *)calloc(rcount, sizeof(YazaReactorLoop));
    if (srv->req_slots == NULL || srv->req_free_stack == NULL || srv->loops == NULL ||
        pthread_mutex_init(&srv->req_mutex, NULL) != 0 ||
        pthread_cond_init(&srv->req_not_empty, NULL) != 0 ||
        pthread_cond_init(&srv->req_drained, NULL) != 0) {
        free(srv->req_free_stack);
        free(srv->req_slots);
        free(srv->loops);
        free(srv);
        *out_error = (char *)"out of memory initializing reactor queues";
        return 0;
    }
    for (size_t i = 0; i < srv->req_slots_cap; i++) {
        srv->req_free_stack[i] = (uint32_t)(srv->req_slots_cap - 1U - i);
    }
    srv->req_free_top = srv->req_slots_cap;

    for (uint32_t i = 0; i < rcount; i++) {
        YazaReactorLoop *lp = &srv->loops[i];
        lp->srv = srv;
        lp->index = i;
        lp->listen_fd = YAZA_NET_INVALID_SOCKET;
        lp->wake_fd = -1;
#if defined(YAZA_REACTOR_USE_EPOLL)
        lp->event_fd = -1;
#elif !defined(YAZA_REACTOR_USE_KQUEUE) && !defined(_WIN32)
        lp->pipe_fds[0] = -1;
        lp->pipe_fds[1] = -1;
#endif
        lp->conns_cap = 256;
        lp->conns = (YazaReactorConn *)calloc(lp->conns_cap, sizeof(YazaReactorConn));
        lp->conn_free_cap = lp->conns_cap;
        lp->conn_free_stack = (int32_t *)malloc(lp->conn_free_cap * sizeof(int32_t));
        int resp_mutex_ok = 0;
        if (lp->conns != NULL && lp->conn_free_stack != NULL) {
            resp_mutex_ok = (pthread_mutex_init(&lp->resp_mutex, NULL) == 0);
        }
        if (lp->conns == NULL || lp->conn_free_stack == NULL || !resp_mutex_ok) {
            *out_error = (char *)"out of memory allocating reactor loop connections";
            for (uint32_t j = 0; j < i; j++) {
                (void)pthread_mutex_destroy(&srv->loops[j].resp_mutex);
                free(srv->loops[j].conn_free_stack);
                free(srv->loops[j].conns);
            }
            free(srv->loops[i].conn_free_stack);
            free(srv->loops[i].conns);
            (void)pthread_cond_destroy(&srv->req_not_empty);
            (void)pthread_cond_destroy(&srv->req_drained);
            (void)pthread_mutex_destroy(&srv->req_mutex);
            free(srv->loops);
            free(srv->req_free_stack);
            free(srv->req_slots);
            free(srv);
            return 0;
        }
        for (size_t c_i = 0; c_i < lp->conns_cap; c_i++) {
            lp->conn_free_stack[c_i] = (int32_t)(lp->conns_cap - 1U - c_i);
        }
        lp->conn_free_top = lp->conns_cap;
    }

    pthread_mutex_lock(&yaza_reactor_srv_table_lock);
    uint32_t chosen_idx = YAZA_REACTOR_MAX_SERVERS;
    for (uint32_t i = 0; i < YAZA_REACTOR_MAX_SERVERS; i++) {
        if (yaza_reactor_servers[i] == NULL) {
            chosen_idx = i;
            break;
        }
    }
    if (chosen_idx >= YAZA_REACTOR_MAX_SERVERS) {
        pthread_mutex_unlock(&yaza_reactor_srv_table_lock);
        for (uint32_t i = 0; i < rcount; i++) {
            (void)pthread_mutex_destroy(&srv->loops[i].resp_mutex);
            free(srv->loops[i].conn_free_stack);
            free(srv->loops[i].conns);
        }
        (void)pthread_cond_destroy(&srv->req_not_empty);
        (void)pthread_cond_destroy(&srv->req_drained);
        (void)pthread_mutex_destroy(&srv->req_mutex);
        free(srv->loops);
        free(srv->req_free_stack);
        free(srv->req_slots);
        free(srv);
        *out_error = (char *)"reactor server table exhausted";
        return 0;
    }
    if (yaza_reactor_srv_next_gen == 0) yaza_reactor_srv_next_gen = 1;
    uint64_t gen = yaza_reactor_srv_next_gen++;
    srv->in_use = 1;
    srv->gen = gen;
    srv->srv_index = chosen_idx;
    yaza_reactor_servers[chosen_idx] = srv;
    pthread_mutex_unlock(&yaza_reactor_srv_table_lock);

    *out_handle = (int64_t)((gen << 6) | (uint64_t)chosen_idx);
    return 1;
}

int32_t yaza_reactor_v1_server_set_limits(int64_t srv_handle, int64_t max_body_bytes, int64_t max_header_bytes,
                                          int64_t max_in_flight, int64_t read_timeout_ms,
                                          int64_t idle_timeout_ms, int64_t max_keepalive, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot change reactor limits after start";
        return 0;
    }
    if (max_body_bytes >= 0) {
        int64_t capped = max_body_bytes > YAZA_REACTOR_MAX_BODY_CEILING ? YAZA_REACTOR_MAX_BODY_CEILING : max_body_bytes;
        srv->max_body_bytes = capped;
        if (capped > srv->max_effective_body_bytes) {
            srv->max_effective_body_bytes = capped;
        } else if (srv->profile_count == 0 && srv->group_count == 0) {
            srv->max_effective_body_bytes = capped;
        }
    }
    if (max_header_bytes > 0) {
        srv->max_header_bytes = max_header_bytes > YAZA_REACTOR_MAX_HEADER_CEILING ? YAZA_REACTOR_MAX_HEADER_CEILING : max_header_bytes;
    }
    if (max_in_flight > 0) {
        srv->max_in_flight = max_in_flight > 65536 ? 65536 : max_in_flight;
        if ((size_t)srv->max_in_flight * 2U + 64U > srv->req_slots_cap) {
            size_t old_cap = srv->req_slots_cap;
            size_t new_cap = (size_t)srv->max_in_flight * 2U + 64U;
            YazaReactorReqSlot *ns = (YazaReactorReqSlot *)realloc(srv->req_slots, new_cap * sizeof(YazaReactorReqSlot));
            if (ns != NULL) {
                srv->req_slots = ns;
                uint32_t *nfs = (uint32_t *)realloc(srv->req_free_stack, new_cap * sizeof(uint32_t));
                if (nfs != NULL) {
                    srv->req_free_stack = nfs;
                    memset(srv->req_slots + old_cap, 0, (new_cap - old_cap) * sizeof(YazaReactorReqSlot));
                    for (size_t si = new_cap; si > old_cap; si--) {
                        srv->req_free_stack[srv->req_free_top++] = (uint32_t)(si - 1U);
                    }
                    srv->req_slots_cap = new_cap;
                }
            }
        }
    }
    if (read_timeout_ms > 0) srv->read_timeout_ms = read_timeout_ms;
    if (idle_timeout_ms > 0) srv->idle_timeout_ms = idle_timeout_ms;
    if (max_keepalive > 0) srv->max_keepalive = max_keepalive;
    return 1;
}

int32_t yaza_reactor_v1_server_set_default_profile(int64_t srv_handle, int64_t profile_idx,
                                                   int64_t req_arena_budget, int64_t render_arena_budget,
                                                   int64_t work_units, int64_t retry_after_sec, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot change reactor default profile after start";
        return 0;
    }
    if (profile_idx >= 0) {
        if ((uint32_t)profile_idx >= srv->profile_count || !srv->profiles[profile_idx].in_use) {
            *out_error = (char *)"invalid default profile index";
            return 0;
        }
        srv->default_profile_idx = (int32_t)profile_idx;
    } else {
        srv->default_profile_idx = -1;
    }
    if (req_arena_budget > 0) srv->default_req_arena_budget = req_arena_budget;
    if (render_arena_budget > 0) srv->default_render_arena_budget = render_arena_budget;
    if (work_units > 0) srv->default_work_units = work_units;
    if (retry_after_sec > 0) srv->default_retry_after_sec = retry_after_sec;
    return 1;
}

int32_t yaza_reactor_v1_server_add_profile(int64_t srv_handle, const YazaTextV1 *name, int64_t max_body_bytes,
                                           int64_t read_timeout_ms, int64_t max_in_flight, int64_t retry_after_sec,
                                           int64_t req_arena_budget, int64_t render_arena_budget,
                                           int64_t *out_profile_idx, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    if (out_profile_idx == NULL) {
        *out_error = (char *)"missing profile index output pointer";
        return 0;
    }
    *out_profile_idx = -1;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot add endpoint profile after reactor start";
        return 0;
    }
    if (srv->profile_count >= YAZA_REACTOR_MAX_PROFILES) {
        *out_error = (char *)"maximum reactor endpoint profile capacity reached";
        return 0;
    }
    if (name == NULL || name->data == NULL || name->length <= 0 || name->length >= 64) {
        *out_error = (char *)"endpoint profile name must be 1..63 bytes";
        return 0;
    }
    char pname[64];
    memcpy(pname, name->data, (size_t)name->length);
    pname[name->length] = '\0';
    for (uint32_t i = 0; i < srv->profile_count; i++) {
        if (srv->profiles[i].in_use && strcmp(srv->profiles[i].name, pname) == 0) {
            *out_error = (char *)"duplicate endpoint profile name";
            return 0;
        }
    }
    uint32_t idx = srv->profile_count++;
    YazaReactorProfile *p = &srv->profiles[idx];
    memset(p, 0, sizeof(*p));
    p->in_use = 1;
    memcpy(p->name, pname, strlen(pname) + 1);
    if (max_body_bytes >= 0) {
        p->max_body_bytes = max_body_bytes > YAZA_REACTOR_MAX_BODY_CEILING ? YAZA_REACTOR_MAX_BODY_CEILING : max_body_bytes;
        if (p->max_body_bytes > srv->max_effective_body_bytes) {
            srv->max_effective_body_bytes = p->max_body_bytes;
        }
    } else {
        p->max_body_bytes = -1;
    }
    p->read_timeout_ms = read_timeout_ms > 0 ? read_timeout_ms : 0;
    p->max_in_flight = max_in_flight > 0 ? (max_in_flight > 65536 ? 65536 : max_in_flight) : 0;
    p->retry_after_sec = retry_after_sec > 0 ? retry_after_sec : 1;
    p->req_arena_budget = req_arena_budget > 0 ? req_arena_budget : 0;
    p->render_arena_budget = render_arena_budget > 0 ? render_arena_budget : 0;
    p->work_units = 0;
    atomic_init(&p->in_flight, 0);
    atomic_init(&p->rejected_413, 0);
    atomic_init(&p->rejected_503, 0);
    *out_profile_idx = (int64_t)idx;
    return 1;
}

int32_t yaza_reactor_v1_server_set_profile_work_units(int64_t srv_handle, int64_t profile_idx,
                                                      int64_t work_units, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot modify endpoint profile after reactor start";
        return 0;
    }
    if (profile_idx < 0 || (uint32_t)profile_idx >= srv->profile_count || !srv->profiles[profile_idx].in_use) {
        *out_error = (char *)"invalid endpoint profile index";
        return 0;
    }
    if (work_units > 0) srv->profiles[profile_idx].work_units = work_units;
    return 1;
}

int32_t yaza_reactor_v1_server_add_route_group(int64_t srv_handle, int64_t max_in_flight, int64_t max_body_bytes,
                                               int64_t read_timeout_ms, int64_t retry_after_sec,
                                               int64_t req_arena_budget, int64_t render_arena_budget,
                                               int64_t work_units, int64_t *out_group_idx, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    if (out_group_idx == NULL) {
        *out_error = (char *)"missing group index output pointer";
        return 0;
    }
    *out_group_idx = -1;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot add route group after reactor start";
        return 0;
    }
    if (srv->group_count >= YAZA_REACTOR_MAX_GROUPS) {
        *out_error = (char *)"maximum reactor route group capacity reached";
        return 0;
    }
    uint32_t idx = srv->group_count++;
    YazaReactorRouteGroup *g = &srv->groups[idx];
    memset(g, 0, sizeof(*g));
    g->in_use = 1;
    g->max_in_flight = max_in_flight > 0 ? (max_in_flight > 65536 ? 65536 : max_in_flight) : 0;
    if (max_body_bytes >= 0) {
        g->max_body_bytes = max_body_bytes > YAZA_REACTOR_MAX_BODY_CEILING ? YAZA_REACTOR_MAX_BODY_CEILING : max_body_bytes;
        if (g->max_body_bytes > srv->max_effective_body_bytes) {
            srv->max_effective_body_bytes = g->max_body_bytes;
        }
    } else {
        g->max_body_bytes = -1;
    }
    g->read_timeout_ms = read_timeout_ms > 0 ? read_timeout_ms : 0;
    g->retry_after_sec = retry_after_sec > 0 ? retry_after_sec : 0;
    g->req_arena_budget = req_arena_budget > 0 ? req_arena_budget : 0;
    g->render_arena_budget = render_arena_budget > 0 ? render_arena_budget : 0;
    g->work_units = work_units > 0 ? work_units : 0;
    atomic_init(&g->in_flight, 0);
    atomic_init(&g->rejected_503, 0);
    *out_group_idx = (int64_t)idx;
    return 1;
}

int32_t yaza_reactor_v1_server_bind_route(int64_t srv_handle, const YazaTextV1 *methods_pipe,
                                          const YazaTextV1 *path_pattern, int64_t is_prefix,
                                          int64_t profile_idx, int64_t group_idx, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot bind routes after reactor start";
        return 0;
    }
    if (srv->route_count >= YAZA_REACTOR_MAX_ROUTES) {
        *out_error = (char *)"maximum reactor route table capacity reached";
        return 0;
    }
    if (profile_idx < 0 || (uint32_t)profile_idx >= srv->profile_count || !srv->profiles[profile_idx].in_use) {
        *out_error = (char *)"invalid profile index for route binding";
        return 0;
    }
    if (group_idx >= 0 && ((uint32_t)group_idx >= srv->group_count || !srv->groups[group_idx].in_use)) {
        *out_error = (char *)"invalid group index for route binding";
        return 0;
    }
    if (path_pattern == NULL || path_pattern->data == NULL || path_pattern->length <= 0 || path_pattern->length >= 256) {
        *out_error = (char *)"route path pattern must be 1..255 bytes";
        return 0;
    }
    YazaReactorRouteRule *r = &srv->routes[srv->route_count++];
    memset(r, 0, sizeof(*r));
    r->in_use = 1;
    memcpy(r->pattern, path_pattern->data, (size_t)path_pattern->length);
    r->pattern[path_pattern->length] = '\0';
    r->pattern_len = (size_t)path_pattern->length;
    r->is_prefix = is_prefix != 0 ? 1 : 0;
    r->profile_idx = (int32_t)profile_idx;
    r->group_idx = group_idx >= 0 ? (int32_t)group_idx : -1;

    if (methods_pipe == NULL || methods_pipe->data == NULL || methods_pipe->length <= 0 ||
        (methods_pipe->length == 1 && methods_pipe->data[0] == '*')) {
        r->any_method = 1;
        r->methods_pipe[0] = '\0';
    } else if (methods_pipe->length >= 60) {
        srv->route_count--;
        *out_error = (char *)"route method mask too long";
        return 0;
    } else {
        r->any_method = 0;
        size_t out_i = 0;
        r->methods_pipe[out_i++] = '|';
        for (size_t i = 0; i < (size_t)methods_pipe->length; i++) {
            unsigned char ch = (unsigned char)methods_pipe->data[i];
            if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - ('a' - 'A'));
            r->methods_pipe[out_i++] = (char)ch;
        }
        r->methods_pipe[out_i++] = '|';
        r->methods_pipe[out_i] = '\0';
    }
    uint32_t method_bonus = r->any_method ? 1U : 2U;
    r->specificity = r->is_prefix
        ? ((uint32_t)r->pattern_len * 4U + method_bonus)
        : (1000000U + (uint32_t)r->pattern_len * 4U + method_bonus);
    return 1;
}

static _Thread_local uint64_t yaza_tl_direct_srv_gen = 0;
static _Thread_local YazaReactorLoop *yaza_tl_direct_loop = NULL;

int32_t yaza_reactor_v1_server_set_direct(int64_t srv_handle, int64_t enable, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    if (atomic_load_explicit(&srv->started, memory_order_acquire) != 0) {
        *out_error = (char *)"cannot toggle direct mode after reactor start";
        return 0;
    }
    srv->direct_mode = (enable != 0) ? 1 : 0;
    return 1;
}

static void yaza_reactor_v1_rollback_start(YazaReactorServerV1 *srv, uint32_t up_to_inclusive) {
    atomic_store_explicit(&srv->stopping, 1, memory_order_release);
    for (uint32_t j = 0; j <= up_to_inclusive && j < srv->reactor_count; j++) {
        YazaReactorLoop *lp = &srv->loops[j];
        if (lp->thread_started) {
            yaza_reactor_loop_wakeup(lp);
            (void)pthread_join(lp->thread, NULL);
            lp->thread_started = 0;
        }
        if (lp->listen_fd != YAZA_NET_INVALID_SOCKET) {
            (void)yaza_net_v1_close_sock(lp->listen_fd);
            lp->listen_fd = YAZA_NET_INVALID_SOCKET;
        }
        if (lp->wake_fd >= 0) {
            close(lp->wake_fd);
            lp->wake_fd = -1;
        }
#if defined(YAZA_REACTOR_USE_EPOLL)
        if (lp->event_fd >= 0) {
            close(lp->event_fd);
            lp->event_fd = -1;
        }
#elif !defined(YAZA_REACTOR_USE_KQUEUE) && !defined(_WIN32)
        if (lp->pipe_fds[0] >= 0) {
            close(lp->pipe_fds[0]);
            lp->pipe_fds[0] = -1;
        }
        if (lp->pipe_fds[1] >= 0) {
            close(lp->pipe_fds[1]);
            lp->pipe_fds[1] = -1;
        }
#endif
        free(lp->direct_free_stack);
        lp->direct_free_stack = NULL;
        lp->direct_free_cap = 0;
        lp->direct_free_top = 0;
    }
    atomic_store_explicit(&srv->stopping, 0, memory_order_release);
    atomic_store_explicit(&srv->started, 0, memory_order_release);
}

int32_t yaza_reactor_v1_server_start(int64_t srv_handle, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    int32_t expected = 0;
    if (!atomic_compare_exchange_strong_explicit(&srv->started, &expected, 1, memory_order_acq_rel, memory_order_acquire)) {
        *out_error = (char *)"reactor server already started";
        return 0;
    }

    int64_t target_port = srv->port;
    for (uint32_t i = 0; i < srv->reactor_count; i++) {
        YazaReactorLoop *lp = &srv->loops[i];
        lp->last_sweep_ms = yaza_rt_v1_monotonic_ms();
        int64_t bound = 0;
        if (!yaza_reactor_open_listener(srv->host, target_port, srv->backlog, &lp->listen_fd, &bound, out_error)) {
            yaza_reactor_v1_rollback_start(srv, i);
            return 0;
        }
        if (i == 0) {
            target_port = bound;
            srv->bound_port = bound;
        }
#if defined(YAZA_REACTOR_USE_KQUEUE)
        lp->wake_fd = kqueue();
        if (lp->wake_fd < 0) {
            *out_error = (char *)"kqueue creation failed";
            yaza_reactor_v1_rollback_start(srv, i);
            return 0;
        }
        struct kevent evs[2];
        EV_SET(&evs[0], 1, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, NULL);
        EV_SET(&evs[1], (uintptr_t)lp->listen_fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, (void *)(intptr_t)-1);
        if (kevent(lp->wake_fd, evs, 2, NULL, 0, NULL) != 0) {
            *out_error = (char *)"kqueue registration failed";
            yaza_reactor_v1_rollback_start(srv, i);
            return 0;
        }
#elif defined(YAZA_REACTOR_USE_EPOLL)
        lp->wake_fd = epoll_create1(EPOLL_CLOEXEC);
        lp->event_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (lp->wake_fd < 0 || lp->event_fd < 0) {
            *out_error = (char *)"epoll creation failed";
            yaza_reactor_v1_rollback_start(srv, i);
            return 0;
        }
        struct epoll_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.events = EPOLLIN;
        ev.data.u64 = (uint64_t)(int64_t)-1;
        (void)epoll_ctl(lp->wake_fd, EPOLL_CTL_ADD, lp->listen_fd, &ev);
        ev.data.u64 = (uint64_t)(int64_t)-2;
        (void)epoll_ctl(lp->wake_fd, EPOLL_CTL_ADD, lp->event_fd, &ev);
#endif
        if (srv->direct_mode) {
            size_t per_loop = srv->req_slots_cap / srv->reactor_count;
            size_t s_start = (size_t)i * per_loop;
            size_t s_end = (i + 1U == srv->reactor_count) ? srv->req_slots_cap : (s_start + per_loop);
            lp->direct_free_cap = s_end - s_start;
            lp->direct_free_stack = (uint32_t *)malloc(lp->direct_free_cap * sizeof(uint32_t));
            if (lp->direct_free_stack == NULL) {
                *out_error = (char *)"out of memory allocating direct reactor slots";
                yaza_reactor_v1_rollback_start(srv, i);
                return 0;
            }
            for (size_t si = 0; si < lp->direct_free_cap; si++) {
                lp->direct_free_stack[si] = (uint32_t)(s_end - 1U - si);
            }
            lp->direct_free_top = lp->direct_free_cap;
        } else {
            pthread_attr_t attr;
            int has_attr = (pthread_attr_init(&attr) == 0);
            if (has_attr) (void)pthread_attr_setstacksize(&attr, 2U * 1024U * 1024U);
            int rc = pthread_create(&lp->thread, has_attr ? &attr : NULL, yaza_reactor_loop_thread, lp);
            if (has_attr) (void)pthread_attr_destroy(&attr);
            if (rc != 0) {
                *out_error = (char *)"failed to spawn reactor I/O thread";
                yaza_reactor_v1_rollback_start(srv, i);
                return 0;
            }
            lp->thread_started = 1;
        }
    }
    return 1;
}

int32_t yaza_reactor_v1_server_port(int64_t srv_handle, int64_t *out_port, char **out_error) {
    if (out_error == NULL || out_port == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;
    *out_port = srv->bound_port;
    return 1;
}

int32_t yaza_reactor_v1_server_next_request(int64_t srv_handle, int64_t timeout_ms,
                                            int64_t *out_req_id, char **out_error) {
    if (out_error == NULL || out_req_id == NULL) return 0;
    *out_error = NULL;
    *out_req_id = 0;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;

    int64_t eff_timeout = timeout_ms < 0 ? 500 : (timeout_ms > 5000 ? 5000 : timeout_ms);
    if (srv->direct_mode) {
        if (yaza_tl_direct_srv_gen != srv->gen) {
            uint32_t idx = atomic_fetch_add_explicit(&srv->direct_claimed, 1U, memory_order_relaxed);
            if (idx >= srv->reactor_count) {
                *out_req_id = -1;
                return 1;
            }
            yaza_tl_direct_srv_gen = srv->gen;
            yaza_tl_direct_loop = &srv->loops[idx];
        }
        YazaReactorLoop *loop = yaza_tl_direct_loop;
        int64_t start_ms = yaza_rt_v1_monotonic_ms();
        for (;;) {
            if (loop->direct_q_head != NULL) {
                YazaReactorReqSlot *slot = loop->direct_q_head;
                loop->direct_q_head = slot->q_next;
                if (loop->direct_q_head == NULL) loop->direct_q_tail = NULL;
                slot->q_next = NULL;
                uint32_t req_idx = (uint32_t)(slot - srv->req_slots);
                *out_req_id = yaza_reactor_encode_req(srv->srv_index, req_idx, slot->gen);
                return 1;
            }
            if (atomic_load_explicit(&srv->stopping, memory_order_acquire) != 0 ||
                atomic_load_explicit(&yaza_rt_v1_shutdown_flag, memory_order_acquire) != 0) {
                *out_req_id = -1;
                return 1;
            }
            int64_t elapsed = yaza_rt_v1_monotonic_ms() - start_ms;
            if (elapsed >= eff_timeout) {
                *out_req_id = 0;
                return 1;
            }
            int64_t rem = eff_timeout - elapsed;
            int wait_step = (int)(rem > 50 ? 50 : rem);
            (void)yaza_reactor_step_loop(loop, wait_step);
        }
    }

    pthread_mutex_lock(&srv->req_mutex);
    while (srv->q_head == NULL &&
           atomic_load_explicit(&srv->stopping, memory_order_acquire) == 0 &&
           atomic_load_explicit(&yaza_rt_v1_shutdown_flag, memory_order_acquire) == 0) {
        if (eff_timeout == 0) break;
        struct timespec ts;
        if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
            ts.tv_sec += eff_timeout / 1000;
            ts.tv_nsec += (eff_timeout % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) {
                ts.tv_sec += 1;
                ts.tv_nsec -= 1000000000L;
            }
            int rc = pthread_cond_timedwait(&srv->req_not_empty, &srv->req_mutex, &ts);
            if (rc == ETIMEDOUT) break;
        } else {
            break;
        }
    }
    if (srv->q_head == NULL) {
        int stopping = atomic_load_explicit(&srv->stopping, memory_order_acquire) != 0 ||
                       atomic_load_explicit(&yaza_rt_v1_shutdown_flag, memory_order_acquire) != 0;
        pthread_mutex_unlock(&srv->req_mutex);
        *out_req_id = stopping ? -1 : 0;
        return 1;
    }
    YazaReactorReqSlot *slot = srv->q_head;
    srv->q_head = slot->q_next;
    if (srv->q_head == NULL) srv->q_tail = NULL;
    slot->q_next = NULL;
    srv->q_len -= 1;
    uint32_t req_idx = (uint32_t)(slot - srv->req_slots);
    uint64_t req_gen = slot->gen;
    pthread_mutex_unlock(&srv->req_mutex);

    *out_req_id = yaza_reactor_encode_req(srv->srv_index, req_idx, req_gen);
    return 1;
}

int32_t yaza_reactor_v1_req_raw(int64_t req_id, YazaBytesV1 *out_bytes, char **out_error) {
    if (out_error == NULL || out_bytes == NULL) return 0;
    *out_error = NULL;
    out_bytes->data = NULL;
    out_bytes->length = 0;

    YazaReactorServerV1 *srv = NULL;
    uint32_t req_idx = 0;
    uint64_t req_gen = 0;
    if (!yaza_reactor_decode_req(req_id, &srv, &req_idx, &req_gen)) {
        *out_error = (char *)"invalid reactor request handle";
        return 0;
    }
    int use_lock = !srv->direct_mode;
    if (use_lock) pthread_mutex_lock(&srv->req_mutex);
    if (req_idx >= srv->req_slots_cap || !srv->req_slots[req_idx].in_use || srv->req_slots[req_idx].gen != req_gen) {
        if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
        *out_error = (char *)"stale or already completed reactor request";
        return 0;
    }
    YazaReactorReqSlot *slot = &srv->req_slots[req_idx];
    size_t len = slot->raw_len;
    unsigned char *arena_copy = NULL;
    if (len > 0) {
        arena_copy = (unsigned char *)yaza_rt_v1_try_alloc((uint64_t)len);
        if (arena_copy == NULL) {
            if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
            *out_error = (char *)"reactor request exceeds active request arena quota";
            return 0;
        }
        memcpy(arena_copy, slot->raw_bytes, len);
    }
    if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
    out_bytes->data = arena_copy;
    out_bytes->length = (uint64_t)len;
    return 1;
}

int32_t yaza_reactor_v1_req_peer_ip_bytes(int64_t req_id, YazaBytesV1 *out_bytes, char **out_error) {
    if (out_error == NULL || out_bytes == NULL) return 0;
    *out_error = NULL;
    out_bytes->data = NULL;
    out_bytes->length = 0;

    YazaReactorServerV1 *srv = NULL;
    uint32_t req_idx = 0;
    uint64_t req_gen = 0;
    if (!yaza_reactor_decode_req(req_id, &srv, &req_idx, &req_gen)) {
        *out_error = (char *)"invalid reactor request handle";
        return 0;
    }
    int use_lock = !srv->direct_mode;
    if (use_lock) pthread_mutex_lock(&srv->req_mutex);
    if (req_idx >= srv->req_slots_cap || !srv->req_slots[req_idx].in_use || srv->req_slots[req_idx].gen != req_gen) {
        if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
        *out_error = (char *)"stale or already completed reactor request";
        return 0;
    }
    size_t len = strlen(srv->req_slots[req_idx].peer_ip);
    unsigned char *copy = (unsigned char *)yaza_rt_v1_try_alloc((uint64_t)len);
    if (copy != NULL && len > 0) memcpy(copy, srv->req_slots[req_idx].peer_ip, len);
    if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
    if (copy == NULL && len > 0) {
        *out_error = (char *)"peer IP allocation exceeded arena quota";
        return 0;
    }
    out_bytes->data = copy;
    out_bytes->length = (uint64_t)len;
    return 1;
}

static int32_t yaza_reactor_req_read_i64_meta(int64_t req_id, int field_kind, int64_t *out_val, char **out_error) {
    if (out_error == NULL || out_val == NULL) return 0;
    *out_error = NULL;
    *out_val = 0;
    YazaReactorServerV1 *srv = NULL;
    uint32_t req_idx = 0;
    uint64_t req_gen = 0;
    if (!yaza_reactor_decode_req(req_id, &srv, &req_idx, &req_gen)) {
        *out_error = (char *)"invalid reactor request handle";
        return 0;
    }
    int use_lock = !srv->direct_mode;
    if (use_lock) pthread_mutex_lock(&srv->req_mutex);
    if (req_idx >= srv->req_slots_cap || !srv->req_slots[req_idx].in_use || srv->req_slots[req_idx].gen != req_gen) {
        if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
        *out_error = (char *)"stale or already completed reactor request";
        return 0;
    }
    const YazaReactorReqSlot *slot = &srv->req_slots[req_idx];
    if (field_kind == 0) *out_val = slot->req_arena_budget;
    else if (field_kind == 1) *out_val = slot->render_arena_budget;
    else *out_val = slot->work_units;
    if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
    return 1;
}

int32_t yaza_reactor_v1_req_arena_budget(int64_t req_id, int64_t *out_bytes, char **out_error) {
    return yaza_reactor_req_read_i64_meta(req_id, 0, out_bytes, out_error);
}

int32_t yaza_reactor_v1_req_render_budget(int64_t req_id, int64_t *out_bytes, char **out_error) {
    return yaza_reactor_req_read_i64_meta(req_id, 1, out_bytes, out_error);
}

int32_t yaza_reactor_v1_req_work_units(int64_t req_id, int64_t *out_units, char **out_error) {
    return yaza_reactor_req_read_i64_meta(req_id, 2, out_units, out_error);
}

static int yaza_reactor_prepare_wire_close(const unsigned char *src, size_t hend, size_t send_len,
                                           unsigned char *inline_buf, size_t inline_cap,
                                           const unsigned char **out_buf, size_t *out_len, int *out_is_heap) {
    size_t conn_line_start = SIZE_MAX;
    size_t conn_line_end = SIZE_MAX;
    size_t p = 0;
    while (p < hend - 2) {
        size_t eol = p;
        while (eol + 1 < hend && !(src[eol] == '\r' && src[eol + 1] == '\n')) eol++;
        if (eol - p >= 11 && yaza_reactor_strncasecmp_ascii((const char *)(src + p), "Connection:", 11) == 0) {
            conn_line_start = p;
            conn_line_end = eol;
            break;
        }
        if (eol + 2 > hend) break;
        p = eol + 2;
    }
    const char *rep = "Connection: close";
    const char *ins = "Connection: close\r\n";
    size_t rep_len = 17;
    size_t ins_len = 19;
    size_t new_len = (conn_line_start != SIZE_MAX)
        ? (conn_line_start + rep_len + (send_len - conn_line_end))
        : (send_len + ins_len);
    unsigned char *dst = NULL;
    int is_heap = 0;
    if (new_len <= inline_cap) {
        dst = inline_buf;
    } else {
        dst = (unsigned char *)malloc(new_len);
        if (dst == NULL) return 0;
        is_heap = 1;
    }
    if (conn_line_start != SIZE_MAX) {
        memcpy(dst, src, conn_line_start);
        memcpy(dst + conn_line_start, rep, rep_len);
        memcpy(dst + conn_line_start + rep_len, src + conn_line_end, send_len - conn_line_end);
    } else {
        memcpy(dst, src, hend - 2);
        memcpy(dst + (hend - 2), ins, ins_len);
        memcpy(dst + (hend - 2) + ins_len, src + (hend - 2), send_len - (hend - 2));
    }
    *out_buf = dst;
    *out_len = new_len;
    *out_is_heap = is_heap;
    return 1;
}

int32_t yaza_reactor_v1_req_respond(int64_t req_id, const YazaBytesV1 *wire_bytes,
                                    int64_t close_conn, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = NULL;
    uint32_t req_idx = 0;
    uint64_t req_gen = 0;
    if (!yaza_reactor_decode_req(req_id, &srv, &req_idx, &req_gen)) {
        *out_error = (char *)"invalid reactor request handle";
        return 0;
    }

    int use_lock = !srv->direct_mode;
    if (use_lock) pthread_mutex_lock(&srv->req_mutex);
    if (req_idx >= srv->req_slots_cap || !srv->req_slots[req_idx].in_use || srv->req_slots[req_idx].gen != req_gen) {
        if (use_lock) pthread_mutex_unlock(&srv->req_mutex);
        *out_error = (char *)"stale or already responded reactor request";
        return 0;
    }
    YazaReactorReqSlot *sref = &srv->req_slots[req_idx];
    uint32_t s_loop_index = sref->loop_index;
    int32_t s_conn_idx = sref->conn_idx;
    uint64_t s_conn_gen = sref->conn_gen;
    int s_is_head = sref->is_head;
    int s_close_conn = sref->close_conn;
    int32_t s_profile_idx = sref->profile_idx;
    int32_t s_group_idx = sref->group_idx;
    if (sref->raw_is_heap) free(sref->raw_bytes);
    sref->raw_bytes = NULL;
    sref->raw_len = 0;
    sref->raw_is_heap = 0;
    sref->in_use = 0;
    if (use_lock) {
        srv->req_free_stack[srv->req_free_top++] = req_idx;
    } else {
        YazaReactorLoop *own_lp = &srv->loops[s_loop_index];
        own_lp->direct_free_stack[own_lp->direct_free_top++] = req_idx;
    }
    if (s_group_idx >= 0 && (uint32_t)s_group_idx < srv->group_count && srv->groups[s_group_idx].in_use) {
        atomic_fetch_sub_explicit(&srv->groups[s_group_idx].in_flight, 1, memory_order_relaxed);
    }
    if (s_profile_idx >= 0 && (uint32_t)s_profile_idx < srv->profile_count && srv->profiles[s_profile_idx].in_use) {
        atomic_fetch_sub_explicit(&srv->profiles[s_profile_idx].in_flight, 1, memory_order_relaxed);
    }
    int64_t left = atomic_fetch_sub_explicit(&srv->in_flight, 1, memory_order_relaxed) - 1;
    if (use_lock) {
        if (left <= 0) {
            (void)pthread_cond_broadcast(&srv->req_drained);
        }
        pthread_mutex_unlock(&srv->req_mutex);
    }

    int will_close = (close_conn != 0) || s_close_conn;
    size_t send_len = (wire_bytes != NULL && wire_bytes->data != NULL) ? (size_t)wire_bytes->length : 0;
    size_t hend = 0;
    if (send_len >= 4 && s_is_head && yaza_reactor_find_header_end(wire_bytes->data, send_len, &hend)) {
        send_len = hend;
    } else if (will_close && send_len >= 4) {
        (void)yaza_reactor_find_header_end(wire_bytes->data, send_len, &hend);
    }

    YazaReactorLoop *lp = &srv->loops[s_loop_index];
    if (srv->direct_mode) {
        unsigned char stack_close_buf[4096];
        const unsigned char *send_ptr = (send_len > 0) ? wire_bytes->data : NULL;
        size_t final_len = send_len;
        int close_is_heap = 0;
        if (send_len > 0 && will_close && hend >= 4 && hend <= send_len) {
            if (!yaza_reactor_prepare_wire_close(wire_bytes->data, hend, send_len,
                                                 stack_close_buf, sizeof(stack_close_buf),
                                                 &send_ptr, &final_len, &close_is_heap)) {
                *out_error = (char *)"out of memory formatting reactor response";
                return 0;
            }
        }
        yaza_reactor_write_direct_to_conn(lp, s_conn_idx, s_conn_gen, send_ptr, final_len, close_is_heap, will_close);
        atomic_fetch_add_explicit(&srv->completed_reqs, 1, memory_order_relaxed);
        return 1;
    }

    YazaReactorRespMsg *msg = NULL;
    pthread_mutex_lock(&lp->resp_mutex);
    if (lp->resp_pool != NULL) {
        msg = lp->resp_pool;
        lp->resp_pool = msg->next;
        lp->resp_pool_count -= 1U;
    }
    pthread_mutex_unlock(&lp->resp_mutex);
    if (msg == NULL) {
        msg = (YazaReactorRespMsg *)calloc(1, sizeof(YazaReactorRespMsg));
        if (msg == NULL) {
            *out_error = (char *)"out of memory queuing reactor response";
            return 0;
        }
    }

    msg->conn_idx = s_conn_idx;
    msg->conn_gen = s_conn_gen;
    msg->close_after_write = will_close;
    msg->bytes = NULL;
    msg->is_heap = 0;
    msg->len = send_len;
    msg->next = NULL;

    if (send_len > 0) {
        if (will_close && hend >= 4 && hend <= send_len) {
            const unsigned char *out_p = NULL;
            size_t out_l = 0;
            int out_heap = 0;
            if (!yaza_reactor_prepare_wire_close(wire_bytes->data, hend, send_len,
                                                 msg->inline_buf, sizeof(msg->inline_buf),
                                                 &out_p, &out_l, &out_heap)) {
                free(msg);
                *out_error = (char *)"out of memory queuing reactor response";
                return 0;
            }
            msg->len = out_l;
            msg->is_heap = out_heap;
            msg->bytes = out_heap ? (unsigned char *)out_p : NULL;
        } else if (send_len <= sizeof(msg->inline_buf)) {
            memcpy(msg->inline_buf, wire_bytes->data, send_len);
            msg->is_heap = 0;
            msg->bytes = NULL;
        } else {
            unsigned char *copy = (unsigned char *)malloc(send_len);
            if (copy == NULL) {
                free(msg);
                *out_error = (char *)"out of memory queuing reactor response";
                return 0;
            }
            memcpy(copy, wire_bytes->data, send_len);
            msg->is_heap = 1;
            msg->bytes = copy;
        }
    }

    pthread_mutex_lock(&lp->resp_mutex);
    int was_empty = (lp->resp_head == NULL);
    if (lp->resp_tail == NULL) {
        lp->resp_head = msg;
        lp->resp_tail = msg;
    } else {
        lp->resp_tail->next = msg;
        lp->resp_tail = msg;
    }
    pthread_mutex_unlock(&lp->resp_mutex);
    if (was_empty) {
        yaza_reactor_loop_wakeup(lp);
    }
    atomic_fetch_add_explicit(&srv->completed_reqs, 1, memory_order_relaxed);
    return 1;
}

int32_t yaza_reactor_v1_server_stop(int64_t srv_handle, int64_t drain_timeout_ms, char **out_error) {
    if (out_error == NULL) return 0;
    *out_error = NULL;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;

    atomic_store_explicit(&srv->stopping, 1, memory_order_release);
    if (!srv->direct_mode) {
        pthread_mutex_lock(&srv->req_mutex);
        (void)pthread_cond_broadcast(&srv->req_not_empty);
        int64_t eff_drain = drain_timeout_ms <= 0 ? 5000 : drain_timeout_ms;
        int64_t deadline = yaza_rt_v1_monotonic_ms() + eff_drain;
        while (atomic_load_explicit(&srv->in_flight, memory_order_acquire) > 0) {
            int64_t rem = deadline - yaza_rt_v1_monotonic_ms();
            if (rem <= 0) break;
            struct timespec ts;
            if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
                int64_t wait_ms = rem > 250 ? 250 : rem;
                ts.tv_sec += wait_ms / 1000;
                ts.tv_nsec += (wait_ms % 1000) * 1000000L;
                if (ts.tv_nsec >= 1000000000L) {
                    ts.tv_sec += 1;
                    ts.tv_nsec -= 1000000000L;
                }
                (void)pthread_cond_timedwait(&srv->req_drained, &srv->req_mutex, &ts);
            } else {
                break;
            }
        }
        pthread_mutex_unlock(&srv->req_mutex);
    }

    atomic_store_explicit(&srv->force_close, 1, memory_order_release);
    for (uint32_t i = 0; i < srv->reactor_count; i++) {
        if (srv->loops[i].thread_started) yaza_reactor_loop_wakeup(&srv->loops[i]);
    }
    for (uint32_t i = 0; i < srv->reactor_count; i++) {
        YazaReactorLoop *lp = &srv->loops[i];
        if (lp->thread_started) {
            (void)pthread_join(lp->thread, NULL);
            lp->thread_started = 0;
        }
        for (size_t ci = 0; ci < lp->conns_cap; ci++) {
            if (lp->conns[ci].in_use) yaza_reactor_close_conn(lp, (int32_t)ci);
        }
        yaza_reactor_drain_responses(lp);
        while (lp->resp_pool != NULL) {
            YazaReactorRespMsg *p = lp->resp_pool;
            lp->resp_pool = p->next;
            free(p);
        }
        if (lp->listen_fd != YAZA_NET_INVALID_SOCKET) (void)yaza_net_v1_close_sock(lp->listen_fd);
#if defined(YAZA_REACTOR_USE_EPOLL)
        if (lp->event_fd >= 0) close(lp->event_fd);
#endif
        if (lp->wake_fd >= 0) close(lp->wake_fd);
        for (size_t ai = 0; ai < lp->accept_q_len; ai++) {
            (void)yaza_net_v1_close_sock(lp->accept_q[ai]);
        }
        free(lp->accept_q);
        (void)pthread_mutex_destroy(&lp->resp_mutex);
        free(lp->direct_free_stack);
        free(lp->conn_free_stack);
        free(lp->conns);
    }

    pthread_mutex_lock(&yaza_reactor_srv_table_lock);
    yaza_reactor_servers[srv->srv_index] = NULL;
    pthread_mutex_unlock(&yaza_reactor_srv_table_lock);

    for (size_t i = 0; i < srv->req_slots_cap; i++) {
        if (srv->req_slots[i].in_use && srv->req_slots[i].raw_is_heap) free(srv->req_slots[i].raw_bytes);
    }
    (void)pthread_cond_destroy(&srv->req_not_empty);
    (void)pthread_cond_destroy(&srv->req_drained);
    (void)pthread_mutex_destroy(&srv->req_mutex);
    free(srv->req_free_stack);
    free(srv->req_slots);
    free(srv->loops);
    free(srv);
    return 1;
}

int32_t yaza_reactor_v1_server_metrics_prom(int64_t srv_handle, YazaBytesV1 *out_bytes, char **out_error) {
    if (out_error == NULL || out_bytes == NULL) return 0;
    *out_error = NULL;
    out_bytes->data = NULL;
    out_bytes->length = 0;
    YazaReactorServerV1 *srv = yaza_reactor_acquire_srv(srv_handle, out_error, "invalid reactor server handle");
    if (srv == NULL) return 0;

    size_t cap = 2048U + (size_t)srv->profile_count * 384U;
    char *buf = (char *)malloc(cap);
    if (buf == NULL) {
        *out_error = (char *)"out of memory formatting reactor metrics";
        return 0;
    }
    size_t pos = 0;
    int n = snprintf(buf, cap,
        "# TYPE yaza_reactor_threads gauge\n"
        "yaza_reactor_threads %u\n"
        "# TYPE yaza_reactor_active_connections gauge\n"
        "yaza_reactor_active_connections %llu\n"
        "# TYPE yaza_reactor_in_flight_requests gauge\n"
        "yaza_reactor_in_flight_requests %lld\n"
        "# TYPE yaza_reactor_max_in_flight gauge\n"
        "yaza_reactor_max_in_flight %lld\n"
        "# TYPE yaza_reactor_accepted_connections_total counter\n"
        "yaza_reactor_accepted_connections_total %llu\n"
        "# TYPE yaza_reactor_completed_requests_total counter\n"
        "yaza_reactor_completed_requests_total %llu\n"
        "# TYPE yaza_reactor_rejected_total counter\n"
        "yaza_reactor_rejected_total{code=\"400\"} %llu\n"
        "yaza_reactor_rejected_total{code=\"408\"} %llu\n"
        "yaza_reactor_rejected_total{code=\"413\"} %llu\n"
        "yaza_reactor_rejected_total{code=\"431\"} %llu\n"
        "yaza_reactor_rejected_total{code=\"503\"} %llu\n",
        srv->reactor_count,
        (unsigned long long)atomic_load_explicit(&srv->active_conns, memory_order_relaxed),
        (long long)atomic_load_explicit(&srv->in_flight, memory_order_relaxed),
        (long long)srv->max_in_flight,
        (unsigned long long)atomic_load_explicit(&srv->accepted_conns, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&srv->completed_reqs, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&srv->rejected_400, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&srv->rejected_408, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&srv->rejected_413, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&srv->rejected_431, memory_order_relaxed),
        (unsigned long long)atomic_load_explicit(&srv->rejected_503, memory_order_relaxed));
    if (n <= 0 || (size_t)n >= cap) {
        free(buf);
        *out_error = (char *)"failed to format reactor metrics";
        return 0;
    }
    pos = (size_t)n;
    if (srv->profile_count > 0) {
        int h1 = snprintf(buf + pos, cap - pos,
            "# TYPE yaza_reactor_profile_in_flight gauge\n");
        if (h1 > 0 && pos + (size_t)h1 < cap) pos += (size_t)h1;
        for (uint32_t i = 0; i < srv->profile_count; i++) {
            const YazaReactorProfile *p = &srv->profiles[i];
            if (!p->in_use) continue;
            int w = snprintf(buf + pos, cap - pos,
                "yaza_reactor_profile_in_flight{profile=\"%s\"} %lld\n"
                "yaza_reactor_profile_rejected_total{profile=\"%s\",code=\"413\"} %llu\n"
                "yaza_reactor_profile_rejected_total{profile=\"%s\",code=\"503\"} %llu\n",
                p->name,
                (long long)atomic_load_explicit(&p->in_flight, memory_order_relaxed),
                p->name,
                (unsigned long long)atomic_load_explicit(&p->rejected_413, memory_order_relaxed),
                p->name,
                (unsigned long long)atomic_load_explicit(&p->rejected_503, memory_order_relaxed));
            if (w > 0 && pos + (size_t)w < cap) pos += (size_t)w;
        }
    }
    unsigned char *mem = (unsigned char *)yaza_rt_v1_try_alloc((uint64_t)pos);
    if (mem == NULL) {
        free(buf);
        *out_error = (char *)"reactor metrics exceeded arena quota";
        return 0;
    }
    memcpy(mem, buf, pos);
    free(buf);
    out_bytes->data = mem;
    out_bytes->length = (uint64_t)pos;
    return 1;
}
