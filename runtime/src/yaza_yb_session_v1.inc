#ifndef YAZA_YB_SESSION_V1_INC
#define YAZA_YB_SESSION_V1_INC

#define YAZA_YB_CRED_SLOTS_V1 16
#define YAZA_YB_CRED_KEY_LEN_V1 64
#define YAZA_YB_SESSION_SLOTS_V1 8

typedef struct {
    int used;
    char key[YAZA_YB_CRED_KEY_LEN_V1 + 1];
} YazaYbCredEntryV1;

static YazaYbCredEntryV1 yaza_yb_cred_ring_v1[YAZA_YB_CRED_SLOTS_V1];
static size_t yaza_yb_cred_cursor_v1 = 0;
#if !defined(_WIN32)
static pthread_mutex_t yaza_yb_cred_lock_v1 = PTHREAD_MUTEX_INITIALIZER;
#endif

int32_t yaza_rt_v1_yb_cred_cache_check(const YazaTextV1 *key) {
#if defined(_WIN32)
    (void)key;
    return 0;
#else
    if (key == NULL || key->data == NULL || key->length != YAZA_YB_CRED_KEY_LEN_V1) {
        return 0;
    }
    int matched = 0;
    pthread_mutex_lock(&yaza_yb_cred_lock_v1);
    for (size_t i = 0; i < YAZA_YB_CRED_SLOTS_V1; i++) {
        if (!yaza_yb_cred_ring_v1[i].used) continue;
        unsigned char diff = 0;
        for (size_t j = 0; j < YAZA_YB_CRED_KEY_LEN_V1; j++) {
            diff |= (unsigned char)(yaza_yb_cred_ring_v1[i].key[j] ^ key->data[j]);
        }
        if (diff == 0) {
            matched = 1;
            break;
        }
    }
    pthread_mutex_unlock(&yaza_yb_cred_lock_v1);
    return matched;
#endif
}

int32_t yaza_rt_v1_yb_cred_cache_put(const YazaTextV1 *key) {
#if defined(_WIN32)
    (void)key;
    return 0;
#else
    if (key == NULL || key->data == NULL || key->length != YAZA_YB_CRED_KEY_LEN_V1) {
        return 0;
    }
    pthread_mutex_lock(&yaza_yb_cred_lock_v1);
    for (size_t i = 0; i < YAZA_YB_CRED_SLOTS_V1; i++) {
        if (yaza_yb_cred_ring_v1[i].used &&
            memcmp(yaza_yb_cred_ring_v1[i].key, key->data, YAZA_YB_CRED_KEY_LEN_V1) == 0) {
            pthread_mutex_unlock(&yaza_yb_cred_lock_v1);
            return 1;
        }
    }
    YazaYbCredEntryV1 *slot = &yaza_yb_cred_ring_v1[yaza_yb_cred_cursor_v1];
    memcpy(slot->key, key->data, YAZA_YB_CRED_KEY_LEN_V1);
    slot->key[YAZA_YB_CRED_KEY_LEN_V1] = '\0';
    slot->used = 1;
    yaza_yb_cred_cursor_v1 = (yaza_yb_cred_cursor_v1 + 1U) % YAZA_YB_CRED_SLOTS_V1;
    pthread_mutex_unlock(&yaza_yb_cred_lock_v1);
    return 1;
#endif
}

static YazaTextV1 *yaza_yb_prefixed_text_v1(const char *prefix, const unsigned char *body, size_t body_len) {
    const size_t plen = strlen(prefix);
    if (body_len > (size_t)UINT64_MAX - plen) return NULL;
    const size_t total = plen + body_len;
    unsigned char *tmp = (unsigned char *)malloc(total > 0 ? total : 1);
    if (tmp == NULL) return NULL;
    memcpy(tmp, prefix, plen);
    if (body_len > 0 && body != NULL) {
        memcpy(tmp + plen, body, body_len);
    }
    YazaTextV1 *out = yaza_text_v1_copy_to_arena(yaza_arena_v1_current(), tmp, (uint64_t)total);
    free(tmp);
    return out;
}

#if !defined(_WIN32) && !defined(YAZA_RT_V1_DISABLE_PROCESS_SPAWN)

typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
} YazaYbBufV1;

static int yaza_yb_buf_ensure_v1(YazaYbBufV1 *b, size_t extra) {
    if (extra > SIZE_MAX - b->len - 1U) return 0;
    const size_t need = b->len + extra + 1U;
    if (need <= b->cap) return 1;
    size_t next_cap = b->cap == 0 ? 512U : b->cap;
    while (next_cap < need) {
        if (next_cap > SIZE_MAX / 2U) {
            next_cap = need;
            break;
        }
        next_cap *= 2U;
    }
    unsigned char *grown = (unsigned char *)realloc(b->data, next_cap);
    if (grown == NULL) return 0;
    b->data = grown;
    b->cap = next_cap;
    return 1;
}

static int yaza_yb_buf_append_v1(YazaYbBufV1 *b, const void *src, size_t n) {
    if (!yaza_yb_buf_ensure_v1(b, n)) return 0;
    if (n > 0 && src != NULL) {
        memcpy(b->data + b->len, src, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return 1;
}

static int yaza_yb_b64_append_v1(YazaYbBufV1 *dst, const unsigned char *src, size_t len) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t enc_len = ((len + 2U) / 3U) * 4U;
    if (!yaza_yb_buf_ensure_v1(dst, enc_len)) return 0;
    size_t i = 0;
    while (i + 3U <= len) {
        const uint32_t v = ((uint32_t)src[i] << 16) | ((uint32_t)src[i + 1] << 8) | (uint32_t)src[i + 2];
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 18) & 0x3F];
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 12) & 0x3F];
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 6) & 0x3F];
        dst->data[dst->len++] = (unsigned char)tbl[v & 0x3F];
        i += 3U;
    }
    const size_t rem = len - i;
    if (rem == 1U) {
        const uint32_t v = ((uint32_t)src[i] << 16);
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 18) & 0x3F];
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 12) & 0x3F];
        dst->data[dst->len++] = '=';
        dst->data[dst->len++] = '=';
    } else if (rem == 2U) {
        const uint32_t v = ((uint32_t)src[i] << 16) | ((uint32_t)src[i + 1] << 8);
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 18) & 0x3F];
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 12) & 0x3F];
        dst->data[dst->len++] = (unsigned char)tbl[(v >> 6) & 0x3F];
        dst->data[dst->len++] = '=';
    }
    dst->data[dst->len] = '\0';
    return 1;
}

static int yaza_yb_b64_val_v1(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 26;
    if (c >= '0' && c <= '9') return (int)(c - '0') + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int yaza_yb_b64_decode_append_v1(YazaYbBufV1 *dst, const char *src, size_t len) {
    if (len == 0) return 1;
    if ((len % 4U) != 0U) return 0;
    const size_t max_out = (len / 4U) * 3U;
    if (!yaza_yb_buf_ensure_v1(dst, max_out)) return 0;
    for (size_t i = 0; i < len; i += 4U) {
        const unsigned char c0 = (unsigned char)src[i];
        const unsigned char c1 = (unsigned char)src[i + 1];
        const unsigned char c2 = (unsigned char)src[i + 2];
        const unsigned char c3 = (unsigned char)src[i + 3];
        const int v0 = yaza_yb_b64_val_v1(c0);
        const int v1 = yaza_yb_b64_val_v1(c1);
        if (v0 < 0 || v1 < 0) return 0;
        const int pad2 = (c2 == '=');
        const int pad3 = (c3 == '=');
        if (pad2 && !pad3) return 0;
        if ((pad2 || pad3) && (i + 4U != len)) return 0;
        const int v2 = pad2 ? 0 : yaza_yb_b64_val_v1(c2);
        const int v3 = pad3 ? 0 : yaza_yb_b64_val_v1(c3);
        if (v2 < 0 || v3 < 0) return 0;
        const uint32_t word = ((uint32_t)v0 << 18) | ((uint32_t)v1 << 12) | ((uint32_t)v2 << 6) | (uint32_t)v3;
        dst->data[dst->len++] = (unsigned char)((word >> 16) & 0xFFU);
        if (!pad2) dst->data[dst->len++] = (unsigned char)((word >> 8) & 0xFFU);
        if (!pad3) dst->data[dst->len++] = (unsigned char)(word & 0xFFU);
    }
    dst->data[dst->len] = '\0';
    return 1;
}

typedef struct {
    int used;
    pthread_mutex_t io_lock;
    pid_t pid;
    int to_child_fd;
    int from_child_fd;
    char *binary_path;
    char *db_dir;
    char *db_name;
    unsigned char *rx_buf;
    size_t rx_len;
    size_t rx_cap;
} YazaYbSessionSlotV1;

static pthread_mutex_t yaza_yb_reg_lock_v1 = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t yaza_yb_atfork_once_v1 = PTHREAD_ONCE_INIT;
static YazaYbSessionSlotV1 yaza_yb_slots_v1[YAZA_YB_SESSION_SLOTS_V1] = {
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1},
    {.io_lock = PTHREAD_MUTEX_INITIALIZER, .pid = -1, .to_child_fd = -1, .from_child_fd = -1}
};

static void yaza_yb_postfork_child_v1(void) {
    (void)pthread_mutex_init(&yaza_yb_reg_lock_v1, NULL);
    (void)pthread_mutex_init(&yaza_yb_cred_lock_v1, NULL);
    for (int i = 0; i < YAZA_YB_SESSION_SLOTS_V1; i++) {
        YazaYbSessionSlotV1 *s = &yaza_yb_slots_v1[i];
        (void)pthread_mutex_init(&s->io_lock, NULL);
        if (s->to_child_fd >= 0) close(s->to_child_fd);
        if (s->from_child_fd >= 0) close(s->from_child_fd);
        s->to_child_fd = -1;
        s->from_child_fd = -1;
        s->pid = -1;
        s->used = 0;
        free(s->binary_path); s->binary_path = NULL;
        free(s->db_dir); s->db_dir = NULL;
        free(s->db_name); s->db_name = NULL;
        free(s->rx_buf); s->rx_buf = NULL;
        s->rx_len = 0;
        s->rx_cap = 0;
    }
}

static void yaza_yb_register_atfork_v1(void) {
    (void)pthread_atfork(NULL, NULL, yaza_yb_postfork_child_v1);
}

static int yaza_yb_write_all_v1(int fd, const unsigned char *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, buf + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        if (n == 0) return 0;
        sent += (size_t)n;
    }
    return 1;
}

static int yaza_yb_slot_read_line_v1(YazaYbSessionSlotV1 *slot, YazaYbBufV1 *line_out) {
    line_out->len = 0;
    if (line_out->data) line_out->data[0] = '\0';
    while (1) {
        if (slot->rx_len > 0) {
            unsigned char *nl = (unsigned char *)memchr(slot->rx_buf, '\n', slot->rx_len);
            if (nl != NULL) {
                size_t line_bytes = (size_t)(nl - slot->rx_buf);
                size_t copy_bytes = line_bytes;
                if (copy_bytes > 0 && slot->rx_buf[copy_bytes - 1U] == '\r') {
                    copy_bytes--;
                }
                if (!yaza_yb_buf_append_v1(line_out, slot->rx_buf, copy_bytes)) return -1;
                size_t consume = line_bytes + 1U;
                size_t rem = slot->rx_len - consume;
                if (rem > 0) memmove(slot->rx_buf, slot->rx_buf + consume, rem);
                slot->rx_len = rem;
                return 1;
            }
        }
        if (slot->rx_len + 4096U > slot->rx_cap) {
            size_t next_cap = slot->rx_cap == 0 ? 8192U : slot->rx_cap * 2U;
            if (next_cap > 33554432U) return -1;
            unsigned char *grown = (unsigned char *)realloc(slot->rx_buf, next_cap);
            if (grown == NULL) return -1;
            slot->rx_buf = grown;
            slot->rx_cap = next_cap;
        }
        ssize_t n = read(slot->from_child_fd, slot->rx_buf + slot->rx_len, slot->rx_cap - slot->rx_len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) {
            return 0;
        }
        slot->rx_len += (size_t)n;
    }
}

static void yaza_yb_slot_close_child_v1(YazaYbSessionSlotV1 *slot, int send_quit) {
    if (slot->to_child_fd >= 0) {
        if (send_quit && slot->pid > 0) {
            const unsigned char q[] = "QUIT\n";
            (void)yaza_yb_write_all_v1(slot->to_child_fd, q, sizeof(q) - 1U);
        }
        close(slot->to_child_fd);
        slot->to_child_fd = -1;
    }
    if (slot->from_child_fd >= 0) {
        close(slot->from_child_fd);
        slot->from_child_fd = -1;
    }
    if (slot->pid > 0) {
        int status = 0;
        while (waitpid(slot->pid, &status, 0) < 0 && errno == EINTR) {
        }
        slot->pid = -1;
    }
    slot->rx_len = 0;
}

static int yaza_yb_slot_spawn_once_v1(YazaYbSessionSlotV1 *slot, int use_auto_init, int *saw_protocol_err_out, YazaYbBufV1 *err_out) {
    if (saw_protocol_err_out) *saw_protocol_err_out = 0;
    int in_fds[2] = {-1, -1};
    int out_fds[2] = {-1, -1};
    if (pipe(in_fds) != 0) {
        (void)yaza_yb_buf_append_v1(err_out, "pipe failed creating stdin", 24);
        return 0;
    }
    if (pipe(out_fds) != 0) {
        close(in_fds[0]); close(in_fds[1]);
        (void)yaza_yb_buf_append_v1(err_out, "pipe failed creating stdout", 25);
        return 0;
    }
    (void)fcntl(in_fds[1], F_SETFD, FD_CLOEXEC);
    (void)fcntl(out_fds[0], F_SETFD, FD_CLOEXEC);

    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        close(in_fds[0]); close(in_fds[1]);
        close(out_fds[0]); close(out_fds[1]);
        (void)yaza_yb_buf_append_v1(err_out, "posix_spawn_file_actions_init failed", 36);
        return 0;
    }
    (void)posix_spawn_file_actions_adddup2(&actions, in_fds[0], STDIN_FILENO);
    (void)posix_spawn_file_actions_adddup2(&actions, out_fds[1], STDOUT_FILENO);
    (void)posix_spawn_file_actions_addclose(&actions, in_fds[0]);
    (void)posix_spawn_file_actions_addclose(&actions, in_fds[1]);
    (void)posix_spawn_file_actions_addclose(&actions, out_fds[0]);
    (void)posix_spawn_file_actions_addclose(&actions, out_fds[1]);

    char *argv[] = {
        slot->binary_path,
        (char *)"session",
        slot->db_dir,
        slot->db_name,
        use_auto_init ? (char *)"--auto-init" : NULL,
        NULL
    };
    pid_t child = -1;
    const int sp = posix_spawnp(&child, slot->binary_path, &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(in_fds[0]);
    close(out_fds[1]);
    if (sp != 0 || child <= 0) {
        close(in_fds[1]);
        close(out_fds[0]);
        (void)yaza_yb_buf_append_v1(err_out, "could not start yazabase session process", 40);
        return 0;
    }

    slot->to_child_fd = in_fds[1];
    slot->from_child_fd = out_fds[0];
    slot->pid = child;
    slot->rx_len = 0;

    YazaYbBufV1 line = {0};
    int r = yaza_yb_slot_read_line_v1(slot, &line);
    if (r == 1 && line.len == 9 && memcmp(line.data, "YB1|READY", 9) == 0) {
        free(line.data);
        return 1;
    }
    if (r == 1 && line.len >= 4 && memcmp(line.data, "ERR|", 4) == 0) {
        if (saw_protocol_err_out) *saw_protocol_err_out = 1;
        if (!yaza_yb_b64_decode_append_v1(err_out, (const char *)(line.data + 4), line.len - 4U)) {
            (void)yaza_yb_buf_append_v1(err_out, "yazabase session initialization failed", 38);
        }
    }
    free(line.data);
    yaza_yb_slot_close_child_v1(slot, 0);
    return 0;
}

static int yaza_yb_slot_spawn_v1(YazaYbSessionSlotV1 *slot, YazaYbBufV1 *err_out) {
    int saw_protocol_err = 0;
    if (yaza_yb_slot_spawn_once_v1(slot, 1, &saw_protocol_err, err_out)) {
        return 1;
    }
    if (!saw_protocol_err && err_out->len == 0) {
        /* Fallback without --auto-init for older standalone yazabase binaries. */
        if (yaza_yb_slot_spawn_once_v1(slot, 0, &saw_protocol_err, err_out)) {
            return 1;
        }
        if (err_out->len == 0) {
            (void)yaza_yb_buf_append_v1(err_out, "yazabase session did not send ready banner (", 44);
            (void)yaza_yb_buf_append_v1(err_out, slot->binary_path, strlen(slot->binary_path));
            (void)yaza_yb_buf_append_v1(err_out, ")", 1);
        }
    }
    return 0;
}

static YazaYbSessionSlotV1 *yaza_yb_find_or_alloc_slot_v1(const char *binary_path, const char *db_dir, const char *db_name) {
    (void)pthread_once(&yaza_yb_atfork_once_v1, yaza_yb_register_atfork_v1);
    pthread_mutex_lock(&yaza_yb_reg_lock_v1);
    int free_idx = -1;
    for (int i = 0; i < YAZA_YB_SESSION_SLOTS_V1; i++) {
        YazaYbSessionSlotV1 *s = &yaza_yb_slots_v1[i];
        if (s->used) {
            if (strcmp(s->db_dir, db_dir) == 0 && strcmp(s->db_name, db_name) == 0) {
                if (strcmp(s->binary_path, binary_path) == 0) {
                    pthread_mutex_unlock(&yaza_yb_reg_lock_v1);
                    return s;
                }
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx < 0) {
        pthread_mutex_unlock(&yaza_yb_reg_lock_v1);
        return NULL;
    }
    YazaYbSessionSlotV1 *chosen = &yaza_yb_slots_v1[free_idx];
    chosen->binary_path = strdup(binary_path);
    chosen->db_dir = strdup(db_dir);
    chosen->db_name = strdup(db_name);
    if (!chosen->binary_path || !chosen->db_dir || !chosen->db_name) {
        free(chosen->binary_path); chosen->binary_path = NULL;
        free(chosen->db_dir); chosen->db_dir = NULL;
        free(chosen->db_name); chosen->db_name = NULL;
        pthread_mutex_unlock(&yaza_yb_reg_lock_v1);
        return NULL;
    }
    chosen->used = 1;
    pthread_mutex_unlock(&yaza_yb_reg_lock_v1);
    return chosen;
}

static int yaza_yb_text_is_cstr_safe_v1(const YazaTextV1 *t, size_t max_len) {
    if (t == NULL || (t->length > 0 && t->data == NULL) || t->length > max_len) return 0;
    if (t->length > 0 && memchr(t->data, '\0', (size_t)t->length) != NULL) return 0;
    return 1;
}

static YazaTextV1 *yaza_yb_session_query_impl_v1(
    const YazaTextV1 *binary_path,
    const YazaTextV1 *db_dir,
    const YazaTextV1 *db_name,
    const YazaTextV1 *sql,
    void *typed_params,
    int include_types
) {
    if (!yaza_yb_text_is_cstr_safe_v1(binary_path, 4096) || binary_path->length == 0 ||
        !yaza_yb_text_is_cstr_safe_v1(db_dir, 4096) || db_dir->length == 0 ||
        !yaza_yb_text_is_cstr_safe_v1(db_name, 255) || db_name->length == 0 ||
        sql == NULL || (sql->length > 0 && sql->data == NULL) || sql->length == 0 ||
        sql->length > 65536 || typed_params == NULL) {
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"invalid arguments", 17);
    }

    const uint64_t param_count = yaza_list_v1_count_typed(typed_params, "TextList", sizeof(YazaTextV1 *));
    if (param_count > 4096) {
        return yaza_yb_prefixed_text_v1("ERR:", (const unsigned char *)"parameter count exceeds 4096", 28);
    }

    YazaYbBufV1 req = {0};
    if (!yaza_yb_buf_append_v1(&req, "Q1|", 3) ||
        !yaza_yb_b64_append_v1(&req, sql->data, (size_t)sql->length)) {
        free(req.data);
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"oom encoding sql", 16);
    }
    char cnt_buf[32];
    int cnt_len = snprintf(cnt_buf, sizeof(cnt_buf), "|%llu", (unsigned long long)param_count);
    if (cnt_len <= 0 || !yaza_yb_buf_append_v1(&req, cnt_buf, (size_t)cnt_len)) {
        free(req.data);
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"oom encoding count", 18);
    }
    for (uint64_t i = 0; i < param_count; i++) {
        YazaTextV1 *p = NULL;
        if (!yaza_list_v1_try_get_typed(typed_params, (int64_t)i, "TextList", sizeof(p), &p) ||
            p == NULL || (p->length > 0 && p->data == NULL) || p->length > 65544) {
            free(req.data);
            return yaza_yb_prefixed_text_v1("ERR:", (const unsigned char *)"invalid SQL bind parameter", 26);
        }
        if (!yaza_yb_buf_append_v1(&req, "|", 1) ||
            !yaza_yb_b64_append_v1(&req, p->data ? p->data : (const unsigned char *)"", (size_t)p->length)) {
            free(req.data);
            return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"oom encoding param", 18);
        }
    }
    if (!yaza_yb_buf_append_v1(&req, "\n", 1)) {
        free(req.data);
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"oom finalizing request", 22);
    }

    char *c_bin = (char *)malloc((size_t)binary_path->length + 1U);
    char *c_dir = (char *)malloc((size_t)db_dir->length + 1U);
    char *c_name = (char *)malloc((size_t)db_name->length + 1U);
    if (!c_bin || !c_dir || !c_name) {
        free(c_bin); free(c_dir); free(c_name); free(req.data);
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"oom", 3);
    }
    memcpy(c_bin, binary_path->data, (size_t)binary_path->length); c_bin[binary_path->length] = '\0';
    memcpy(c_dir, db_dir->data, (size_t)db_dir->length); c_dir[db_dir->length] = '\0';
    memcpy(c_name, db_name->data, (size_t)db_name->length); c_name[db_name->length] = '\0';

    YazaYbSessionSlotV1 *slot = yaza_yb_find_or_alloc_slot_v1(c_bin, c_dir, c_name);
    free(c_bin); free(c_dir); free(c_name);
    if (slot == NULL) {
        free(req.data);
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"session pool exhausted", 22);
    }

    pthread_mutex_lock(&slot->io_lock);
    YazaTextV1 *final_text = NULL;
    for (int attempt = 0; attempt < 2; attempt++) {
        YazaYbBufV1 err_buf = {0};
        YazaYbBufV1 out_buf = {0};
        YazaYbBufV1 meta_buf = {0};
        if (slot->pid <= 0) {
            if (!yaza_yb_slot_spawn_v1(slot, &err_buf)) {
                final_text = yaza_yb_prefixed_text_v1("ERR:", err_buf.data, err_buf.len);
                free(err_buf.data); free(out_buf.data); free(meta_buf.data);
                break;
            }
        }
        if (!yaza_yb_write_all_v1(slot->to_child_fd, req.data, req.len)) {
            yaza_yb_slot_close_child_v1(slot, 0);
            free(err_buf.data); free(out_buf.data); free(meta_buf.data);
            continue;
        }
        YazaYbBufV1 line = {0};
        int saw_end = 0;
        int need_rotate = 0;
        int got_ok = 0;
        int got_err = 0;
        int is_query = 0;
        int is_write = 0;
        int is_explain = 0;
        int io_fail = 0;
        while (1) {
            int rl = yaza_yb_slot_read_line_v1(slot, &line);
            if (rl <= 0) {
                io_fail = 1;
                break;
            }
            if (line.len == 8 && memcmp(line.data, "END|KEEP", 8) == 0) {
                saw_end = 1;
                break;
            }
            if (line.len == 10 && memcmp(line.data, "END|ROTATE", 10) == 0) {
                saw_end = 1;
                need_rotate = 1;
                break;
            }
            if (line.len >= 5 && memcmp(line.data, "OK|Q|", 5) == 0) {
                got_ok = 1;
                is_query = 1;
            } else if (line.len >= 5 && memcmp(line.data, "OK|W|", 5) == 0) {
                got_ok = 1;
                is_write = 1;
                (void)yaza_yb_buf_append_v1(&out_buf, "Committed transaction\n", 22);
            } else if (line.len >= 5 && memcmp(line.data, "OK|X|", 5) == 0) {
                got_ok = 1;
                is_explain = 1;
            } else if (line.len >= 4 && memcmp(line.data, "ERR|", 4) == 0) {
                got_err = 1;
                (void)yaza_yb_b64_decode_append_v1(&err_buf, (const char *)(line.data + 4), line.len - 4U);
            } else if (include_types && is_query && line.len >= 2 && memcmp(line.data, "M|", 2) == 0) {
                meta_buf.len = 0;
                (void)yaza_yb_b64_decode_append_v1(&meta_buf, (const char *)(line.data + 2), line.len - 2U);
            } else if (is_query && line.len >= 2 && (memcmp(line.data, "H|", 2) == 0 || memcmp(line.data, "R|", 2) == 0)) {
                (void)yaza_yb_b64_decode_append_v1(&out_buf, (const char *)(line.data + 2), line.len - 2U);
                (void)yaza_yb_buf_append_v1(&out_buf, "\r\n", 2);
            } else if (is_explain && line.len >= 2 && memcmp(line.data, "T|", 2) == 0) {
                (void)yaza_yb_b64_decode_append_v1(&out_buf, (const char *)(line.data + 2), line.len - 2U);
            }
        }
        (void)is_write;
        free(line.data);
        if (io_fail || !saw_end) {
            yaza_yb_slot_close_child_v1(slot, 0);
            free(err_buf.data); free(out_buf.data); free(meta_buf.data);
            if (attempt == 0) continue;
            final_text = yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"session pipe closed", 19);
            break;
        }
        if (need_rotate) {
            yaza_yb_slot_close_child_v1(slot, 0);
        }
        if (got_err) {
            final_text = yaza_yb_prefixed_text_v1("ERR:", err_buf.data, err_buf.len);
        } else if (got_ok && include_types && is_query && meta_buf.len > 0) {
            YazaYbBufV1 combined = {0};
            if (yaza_yb_buf_append_v1(&combined, meta_buf.data, meta_buf.len) &&
                yaza_yb_buf_append_v1(&combined, "\n", 1) &&
                yaza_yb_buf_append_v1(&combined, out_buf.data ? (const void *)out_buf.data : "", out_buf.len)) {
                final_text = yaza_yb_prefixed_text_v1("OKT:", combined.data, combined.len);
            }
            free(combined.data);
        } else if (got_ok) {
            final_text = yaza_yb_prefixed_text_v1("OK:", out_buf.data, out_buf.len);
        } else {
            final_text = yaza_yb_prefixed_text_v1("ERR:", (const unsigned char *)"unexpected empty session response", 33);
        }
        free(err_buf.data);
        free(out_buf.data);
        free(meta_buf.data);
        break;
    }
    pthread_mutex_unlock(&slot->io_lock);
    free(req.data);
    if (final_text == NULL) {
        return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"allocation failed", 17);
    }
    return final_text;
}

YazaTextV1 *yaza_rt_v1_yb_session_query(
    const YazaTextV1 *binary_path,
    const YazaTextV1 *db_dir,
    const YazaTextV1 *db_name,
    const YazaTextV1 *sql,
    void *typed_params
) {
    return yaza_yb_session_query_impl_v1(binary_path, db_dir, db_name, sql, typed_params, 0);
}

YazaTextV1 *yaza_rt_v1_yb_session_query_typed(
    const YazaTextV1 *binary_path,
    const YazaTextV1 *db_dir,
    const YazaTextV1 *db_name,
    const YazaTextV1 *sql,
    void *typed_params
) {
    return yaza_yb_session_query_impl_v1(binary_path, db_dir, db_name, sql, typed_params, 1);
}

int32_t yaza_rt_v1_yb_session_close(const YazaTextV1 *db_dir, const YazaTextV1 *db_name) {
    if (!yaza_yb_text_is_cstr_safe_v1(db_dir, 4096) || !yaza_yb_text_is_cstr_safe_v1(db_name, 255)) {
        return 0;
    }
    char *c_dir = (char *)malloc((size_t)db_dir->length + 1U);
    char *c_name = (char *)malloc((size_t)db_name->length + 1U);
    if (!c_dir || !c_name) {
        free(c_dir); free(c_name);
        return 0;
    }
    memcpy(c_dir, db_dir->data, (size_t)db_dir->length); c_dir[db_dir->length] = '\0';
    memcpy(c_name, db_name->data, (size_t)db_name->length); c_name[db_name->length] = '\0';

    YazaYbSessionSlotV1 *match = NULL;
    pthread_mutex_lock(&yaza_yb_reg_lock_v1);
    for (int i = 0; i < YAZA_YB_SESSION_SLOTS_V1; i++) {
        YazaYbSessionSlotV1 *s = &yaza_yb_slots_v1[i];
        if (s->used && strcmp(s->db_dir, c_dir) == 0 && strcmp(s->db_name, c_name) == 0) {
            match = s;
            break;
        }
    }
    pthread_mutex_unlock(&yaza_yb_reg_lock_v1);
    free(c_dir); free(c_name);
    if (match == NULL) return 1;
    pthread_mutex_lock(&match->io_lock);
    yaza_yb_slot_close_child_v1(match, 1);
    pthread_mutex_unlock(&match->io_lock);
    return 1;
}

void yaza_rt_v1_yb_sessions_shutdown(void) {
    pthread_mutex_lock(&yaza_yb_cred_lock_v1);
    memset(yaza_yb_cred_ring_v1, 0, sizeof(yaza_yb_cred_ring_v1));
    yaza_yb_cred_cursor_v1 = 0;
    pthread_mutex_unlock(&yaza_yb_cred_lock_v1);

    pthread_mutex_lock(&yaza_yb_reg_lock_v1);
    for (int i = 0; i < YAZA_YB_SESSION_SLOTS_V1; i++) {
        YazaYbSessionSlotV1 *s = &yaza_yb_slots_v1[i];
        if (!s->used) continue;
        pthread_mutex_lock(&s->io_lock);
        yaza_yb_slot_close_child_v1(s, 1);
        free(s->rx_buf); s->rx_buf = NULL; s->rx_cap = 0; s->rx_len = 0;
        free(s->binary_path); s->binary_path = NULL;
        free(s->db_dir); s->db_dir = NULL;
        free(s->db_name); s->db_name = NULL;
        s->used = 0;
        pthread_mutex_unlock(&s->io_lock);
    }
    pthread_mutex_unlock(&yaza_yb_reg_lock_v1);
}

#else

static YazaTextV1 *yaza_yb_session_query_impl_v1(
    const YazaTextV1 *binary_path,
    const YazaTextV1 *db_dir,
    const YazaTextV1 *db_name,
    const YazaTextV1 *sql,
    void *typed_params,
    int include_types
) {
    (void)binary_path; (void)db_dir; (void)db_name; (void)sql; (void)typed_params; (void)include_types;
    return yaza_yb_prefixed_text_v1("UNAVAIL:", (const unsigned char *)"unavailable", 11);
}

YazaTextV1 *yaza_rt_v1_yb_session_query(
    const YazaTextV1 *binary_path,
    const YazaTextV1 *db_dir,
    const YazaTextV1 *db_name,
    const YazaTextV1 *sql,
    void *typed_params
) {
    return yaza_yb_session_query_impl_v1(binary_path, db_dir, db_name, sql, typed_params, 0);
}

YazaTextV1 *yaza_rt_v1_yb_session_query_typed(
    const YazaTextV1 *binary_path,
    const YazaTextV1 *db_dir,
    const YazaTextV1 *db_name,
    const YazaTextV1 *sql,
    void *typed_params
) {
    return yaza_yb_session_query_impl_v1(binary_path, db_dir, db_name, sql, typed_params, 1);
}

int32_t yaza_rt_v1_yb_session_close(const YazaTextV1 *db_dir, const YazaTextV1 *db_name) {
    (void)db_dir; (void)db_name;
    return 1;
}

void yaza_rt_v1_yb_sessions_shutdown(void) {
    memset(yaza_yb_cred_ring_v1, 0, sizeof(yaza_yb_cred_ring_v1));
    yaza_yb_cred_cursor_v1 = 0;
}

#endif

#endif
