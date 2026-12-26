/*
 * YazaBase C API Implementation (v1.6.2)
 * Supports two build modes:
 *   1) -DYAZABASE_INPROC=1: links directly against the in-process YAZA engine
 *      worker thread (zero subprocess, zero pipe, zero JSON intermediate).
 *   2) Standalone shared library: compiles cleanly with libc+pthread only;
 *      lazily dlopens libyazabase_inproc if available on the library path.
 */

#include "../include/yazabase.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(YAZABASE_INPROC) || !defined(_WIN32)
#include <pthread.h>
#endif

#if !defined(_WIN32)
#include <dlfcn.h>
#endif

#define YAZABASE_VERSION_STR "1.6.2"
#define YAZABASE_VERSION_NUM 10602

#define YDB_OP_OPEN          1
#define YDB_OP_CLOSE         2
#define YDB_OP_EXEC          3
#define YDB_OP_PREPARE       4
#define YDB_OP_STMT_EXEC     5
#define YDB_OP_STMT_FINALIZE 6
#define YDB_OP_CHECKPOINT    7
#define YDB_OP_BACKUP        8
#define YDB_OP_SHUTDOWN      99

#define YDB_MAX_PARAMS 64

struct yazabase {
    char dir[1024];
    char name[256];
    char last_error[1024];
    int64_t session_id;
    int open_ok;
};

struct yazabase_result {
    int row_count;
    int col_count;
    char **col_names;
    char ***cells;
    int **null_flags;
    int64_t affected_rows;
};

struct yazabase_stmt {
    yazabase_t *db;
    int64_t stmt_id;
    int param_count;
    int64_t param_types[YDB_MAX_PARAMS];
    int64_t param_i64[YDB_MAX_PARAMS];
    double param_f64[YDB_MAX_PARAMS];
    char *param_str[YDB_MAX_PARAMS];
    uint8_t *result_buf;
    size_t result_len;
    size_t result_cap;
    int col_count;
    int row_count;
    char **col_names;
    size_t *row_offsets;
    size_t row_offsets_cap;
    size_t *col_offsets;
    size_t col_offsets_cap;
    char **col_text_buf;
    size_t *col_text_cap;
    int current_row;
    int executed;
    int64_t affected_rows;
};

#ifdef YAZABASE_INPROC

static uint32_t read_u32_le(const uint8_t *src) {
    return ((uint32_t)src[0]) |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static int64_t read_i64_le(const uint8_t *src) {
    uint64_t u = ((uint64_t)src[0]) |
                 ((uint64_t)src[1] << 8) |
                 ((uint64_t)src[2] << 16) |
                 ((uint64_t)src[3] << 24) |
                 ((uint64_t)src[4] << 32) |
                 ((uint64_t)src[5] << 40) |
                 ((uint64_t)src[6] << 48) |
                 ((uint64_t)src[7] << 56);
    int64_t v = 0;
    memcpy(&v, &u, sizeof(v));
    return v;
}

static double read_f64_le(const uint8_t *src) {
    uint64_t u = ((uint64_t)src[0]) |
                 ((uint64_t)src[1] << 8) |
                 ((uint64_t)src[2] << 16) |
                 ((uint64_t)src[3] << 24) |
                 ((uint64_t)src[4] << 32) |
                 ((uint64_t)src[5] << 40) |
                 ((uint64_t)src[6] << 48) |
                 ((uint64_t)src[7] << 56);
    double d = 0.0;
    memcpy(&d, &u, sizeof(d));
    return d;
}

#include "../include/yaza_runtime_v1.h"

extern int64_t ydb_inproc_engine_loop(int64_t mbox_ptr);

/* First 136 bytes match the fixed-offset mailbox read/written by c_abi_bridge_v1.yz */
typedef struct YdbInprocMailbox {
    int64_t wait_sym;         /* 0 */
    int64_t reply_sym;        /* 8 */
    int64_t set_result_sym;   /* 16 */
    int64_t set_err_sym;      /* 24 */
    int64_t op;               /* 32 */
    int64_t session_id;       /* 40 */
    int64_t stmt_id;          /* 48 */
    int64_t arg0_ptr;         /* 56 */
    int64_t arg1_ptr;         /* 64 */
    int64_t param_count;      /* 72 */
    int64_t param_types_ptr;  /* 80 */
    int64_t param_i64_ptr;    /* 88 */
    int64_t param_f64_ptr;    /* 96 */
    int64_t param_str_ptr;    /* 104 */
    int64_t out_status;       /* 112 */
    int64_t out_id;           /* 120 */
    int64_t out_affected;     /* 128 */

    pthread_mutex_t sync_lock;
    pthread_cond_t req_cond;
    pthread_cond_t resp_cond;
    int has_req;
    int has_resp;
    int started;
    int shutting_down;
    pthread_t worker;

    pthread_mutex_t call_lock;
    uint8_t *result_buf;
    size_t result_len;
    size_t result_cap;
    char err_buf[1024];
} YdbInprocMailbox;

static YdbInprocMailbox g_mbox;
static pthread_mutex_t g_init_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_init_done = 0;

static int64_t ydb_inproc_mbox_wait(int64_t mbox_ptr) {
    YdbInprocMailbox *m = (YdbInprocMailbox *)(uintptr_t)mbox_ptr;
    pthread_mutex_lock(&m->sync_lock);
    while (!m->has_req) {
        pthread_cond_wait(&m->req_cond, &m->sync_lock);
    }
    m->has_req = 0;
    pthread_mutex_unlock(&m->sync_lock);
    return 0;
}

static int64_t ydb_inproc_mbox_reply(int64_t mbox_ptr) {
    YdbInprocMailbox *m = (YdbInprocMailbox *)(uintptr_t)mbox_ptr;
    pthread_mutex_lock(&m->sync_lock);
    m->has_resp = 1;
    pthread_cond_signal(&m->resp_cond);
    pthread_mutex_unlock(&m->sync_lock);
    return 0;
}

static int64_t ydb_inproc_mbox_set_result(int64_t mbox_ptr, int64_t data_ptr, int64_t data_len) {
    YdbInprocMailbox *m = (YdbInprocMailbox *)(uintptr_t)mbox_ptr;
    if (data_len < 0) {
        m->result_len = 0;
        return 0;
    }
    size_t n = (size_t)data_len;
    if (n > m->result_cap) {
        size_t next_cap = m->result_cap == 0 ? 256 : m->result_cap;
        while (next_cap < n) {
            if (next_cap > SIZE_MAX / 2) {
                m->result_len = 0;
                return -1;
            }
            next_cap *= 2;
        }
        uint8_t *nb = (uint8_t *)realloc(m->result_buf, next_cap);
        if (!nb) {
            m->result_len = 0;
            return -1;
        }
        m->result_buf = nb;
        m->result_cap = next_cap;
    }
    if (n > 0 && data_ptr != 0) {
        memcpy(m->result_buf, (const void *)(uintptr_t)data_ptr, n);
    }
    m->result_len = n;
    return 0;
}

static int64_t ydb_inproc_mbox_set_err(int64_t mbox_ptr, int64_t data_ptr, int64_t data_len) {
    YdbInprocMailbox *m = (YdbInprocMailbox *)(uintptr_t)mbox_ptr;
    size_t n = data_len > 0 ? (size_t)data_len : 0;
    if (n >= sizeof(m->err_buf)) n = sizeof(m->err_buf) - 1;
    if (n > 0 && data_ptr != 0) {
        memcpy(m->err_buf, (const void *)(uintptr_t)data_ptr, n);
    }
    m->err_buf[n] = '\0';
    return 0;
}

static void *ydb_inproc_worker_entry(void *arg) {
    (void)ydb_inproc_engine_loop((int64_t)(uintptr_t)arg);
    return NULL;
}

static void ydb_inproc_shutdown_atexit(void) {
    pthread_mutex_lock(&g_init_lock);
    if (!g_init_done || !g_mbox.started || g_mbox.shutting_down) {
        pthread_mutex_unlock(&g_init_lock);
        return;
    }
    g_mbox.shutting_down = 1;
    pthread_mutex_unlock(&g_init_lock);

    pthread_mutex_lock(&g_mbox.call_lock);
    g_mbox.op = YDB_OP_SHUTDOWN;
    g_mbox.result_len = 0;
    g_mbox.err_buf[0] = '\0';
    pthread_mutex_lock(&g_mbox.sync_lock);
    g_mbox.has_resp = 0;
    g_mbox.has_req = 1;
    pthread_cond_signal(&g_mbox.req_cond);
    while (!g_mbox.has_resp) {
        pthread_cond_wait(&g_mbox.resp_cond, &g_mbox.sync_lock);
    }
    pthread_mutex_unlock(&g_mbox.sync_lock);
    pthread_join(g_mbox.worker, NULL);
    g_mbox.started = 0;
    free(g_mbox.result_buf);
    g_mbox.result_buf = NULL;
    g_mbox.result_cap = 0;
    g_mbox.result_len = 0;
    pthread_mutex_unlock(&g_mbox.call_lock);
}

static int ydb_inproc_ensure_started(void) {
    pthread_mutex_lock(&g_init_lock);
    if (g_init_done && g_mbox.started) {
        pthread_mutex_unlock(&g_init_lock);
        return 1;
    }
    if (g_mbox.shutting_down) {
        pthread_mutex_unlock(&g_init_lock);
        return 0;
    }
    memset(&g_mbox, 0, sizeof(g_mbox));
    yaza_rt_v1_init();
    pthread_mutex_init(&g_mbox.sync_lock, NULL);
    pthread_cond_init(&g_mbox.req_cond, NULL);
    pthread_cond_init(&g_mbox.resp_cond, NULL);
    pthread_mutex_init(&g_mbox.call_lock, NULL);
    g_mbox.wait_sym = yaza_ffi_v1_register_c_callback((void *)ydb_inproc_mbox_wait);
    g_mbox.reply_sym = yaza_ffi_v1_register_c_callback((void *)ydb_inproc_mbox_reply);
    g_mbox.set_result_sym = yaza_ffi_v1_register_c_callback((void *)ydb_inproc_mbox_set_result);
    g_mbox.set_err_sym = yaza_ffi_v1_register_c_callback((void *)ydb_inproc_mbox_set_err);
    if (!g_mbox.wait_sym || !g_mbox.reply_sym || !g_mbox.set_result_sym || !g_mbox.set_err_sym) {
        pthread_mutex_unlock(&g_init_lock);
        return 0;
    }
    if (pthread_create(&g_mbox.worker, NULL, ydb_inproc_worker_entry, &g_mbox) != 0) {
        pthread_mutex_unlock(&g_init_lock);
        return 0;
    }
    g_mbox.started = 1;
    g_init_done = 1;
    (void)atexit(ydb_inproc_shutdown_atexit);
    pthread_mutex_unlock(&g_init_lock);
    return 1;
}

static void ydb_copy_err(yazabase_t *db, const char *msg) {
    if (!db) return;
    snprintf(db->last_error, sizeof(db->last_error), "%s", msg ? msg : "unknown error");
}

static int ydb_inproc_call_locked(yazabase_t *db, int64_t op, int64_t sid, int64_t stid,
                                  const char *arg0, const char *arg1,
                                  int param_count, const int64_t *ptypes,
                                  const int64_t *pi64, const double *pf64,
                                  char *const *pstr,
                                  int64_t *out_id, int64_t *out_affected) {
    g_mbox.op = op;
    g_mbox.session_id = sid;
    g_mbox.stmt_id = stid;
    g_mbox.arg0_ptr = (int64_t)(uintptr_t)arg0;
    g_mbox.arg1_ptr = (int64_t)(uintptr_t)arg1;
    g_mbox.param_count = param_count;
    g_mbox.param_types_ptr = (int64_t)(uintptr_t)ptypes;
    g_mbox.param_i64_ptr = (int64_t)(uintptr_t)pi64;
    g_mbox.param_f64_ptr = (int64_t)(uintptr_t)pf64;
    g_mbox.param_str_ptr = (int64_t)(uintptr_t)pstr;
    g_mbox.out_status = 0;
    g_mbox.out_id = 0;
    g_mbox.out_affected = 0;
    g_mbox.result_len = 0;
    g_mbox.err_buf[0] = '\0';

    pthread_mutex_lock(&g_mbox.sync_lock);
    g_mbox.has_resp = 0;
    g_mbox.has_req = 1;
    pthread_cond_signal(&g_mbox.req_cond);
    while (!g_mbox.has_resp) {
        pthread_cond_wait(&g_mbox.resp_cond, &g_mbox.sync_lock);
    }
    pthread_mutex_unlock(&g_mbox.sync_lock);

    if (out_id) *out_id = g_mbox.out_id;
    if (out_affected) *out_affected = g_mbox.out_affected;
    if (g_mbox.out_status != 0) {
        ydb_copy_err(db, g_mbox.err_buf[0] ? g_mbox.err_buf : "YazaBase in-process engine error");
        return (int)g_mbox.out_status;
    }
    if (db) db->last_error[0] = '\0';
    return YAZABASE_OK;
}

static int ydb_decode_binary_to_result(const uint8_t *buf, size_t len, int64_t affected,
                                       yazabase_result_t **out_result) {
    yazabase_result_t *res = (yazabase_result_t *)calloc(1, sizeof(yazabase_result_t));
    if (!res) return YAZABASE_NOMEM;
    res->affected_rows = affected;
    if (len < 8) {
        *out_result = res;
        return YAZABASE_OK;
    }
    uint32_t col_count = read_u32_le(buf);
    uint32_t row_count = read_u32_le(buf + 4);
    size_t pos = 8;
    res->col_count = (int)col_count;
    res->row_count = (int)row_count;
    if (col_count > 0) {
        res->col_names = (char **)calloc(col_count, sizeof(char *));
        if (!res->col_names) { yazabase_free_result(res); return YAZABASE_NOMEM; }
        for (uint32_t c = 0; c < col_count; c++) {
            if (pos + 4 > len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
            uint32_t nlen = read_u32_le(buf + pos);
            pos += 4;
            if (pos + nlen > len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
            res->col_names[c] = (char *)malloc((size_t)nlen + 1);
            if (!res->col_names[c]) { yazabase_free_result(res); return YAZABASE_NOMEM; }
            if (nlen > 0) memcpy(res->col_names[c], buf + pos, nlen);
            res->col_names[c][nlen] = '\0';
            pos += nlen;
        }
    }
    if (row_count > 0 && col_count > 0) {
        res->cells = (char ***)calloc(row_count, sizeof(char **));
        res->null_flags = (int **)calloc(row_count, sizeof(int *));
        if (!res->cells || !res->null_flags) { yazabase_free_result(res); return YAZABASE_NOMEM; }
        for (uint32_t r = 0; r < row_count; r++) {
            res->cells[r] = (char **)calloc(col_count, sizeof(char *));
            res->null_flags[r] = (int *)calloc(col_count, sizeof(int));
            if (!res->cells[r] || !res->null_flags[r]) { yazabase_free_result(res); return YAZABASE_NOMEM; }
            for (uint32_t c = 0; c < col_count; c++) {
                if (pos >= len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
                uint8_t tag = buf[pos++];
                if (tag == 0) {
                    res->null_flags[r][c] = 1;
                } else if (tag == 1) {
                    if (pos + 8 > len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
                    int64_t v = read_i64_le(buf + pos);
                    pos += 8;
                    char tmp[64];
                    snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
                    res->cells[r][c] = (char *)malloc(strlen(tmp) + 1);
                    if (!res->cells[r][c]) { yazabase_free_result(res); return YAZABASE_NOMEM; }
                    strcpy(res->cells[r][c], tmp);
                } else if (tag == 2) {
                    if (pos + 8 > len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
                    double d = read_f64_le(buf + pos);
                    pos += 8;
                    char tmp[64];
                    snprintf(tmp, sizeof(tmp), "%.15g", d);
                    res->cells[r][c] = (char *)malloc(strlen(tmp) + 1);
                    if (!res->cells[r][c]) { yazabase_free_result(res); return YAZABASE_NOMEM; }
                    strcpy(res->cells[r][c], tmp);
                } else if (tag == 3) {
                    if (pos + 4 > len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
                    uint32_t vlen = read_u32_le(buf + pos);
                    pos += 4;
                    if (pos + vlen > len) { yazabase_free_result(res); return YAZABASE_CORRUPT; }
                    res->cells[r][c] = (char *)malloc((size_t)vlen + 1);
                    if (!res->cells[r][c]) { yazabase_free_result(res); return YAZABASE_NOMEM; }
                    if (vlen > 0) memcpy(res->cells[r][c], buf + pos, vlen);
                    res->cells[r][c][vlen] = '\0';
                    pos += vlen;
                } else {
                    yazabase_free_result(res);
                    return YAZABASE_CORRUPT;
                }
            }
        }
    }
    *out_result = res;
    return YAZABASE_OK;
}

static void stmt_free_col_names(yazabase_stmt_t *stmt) {
    if (stmt->col_names) {
        for (int c = 0; c < stmt->col_count; c++) {
            free(stmt->col_names[c]);
        }
        free(stmt->col_names);
        stmt->col_names = NULL;
    }
}

static int stmt_ensure_col_scratch(yazabase_stmt_t *stmt, int col_count) {
    if (col_count <= 0) return 1;
    if ((size_t)col_count > stmt->col_offsets_cap) {
        size_t *no = (size_t *)realloc(stmt->col_offsets, (size_t)col_count * sizeof(size_t));
        if (!no) return 0;
        stmt->col_offsets = no;
        char **nt = (char **)realloc(stmt->col_text_buf, (size_t)col_count * sizeof(char *));
        if (!nt) return 0;
        size_t *nc = (size_t *)realloc(stmt->col_text_cap, (size_t)col_count * sizeof(size_t));
        if (!nc) return 0;
        for (size_t i = stmt->col_offsets_cap; i < (size_t)col_count; i++) {
            nt[i] = NULL;
            nc[i] = 0;
        }
        stmt->col_text_buf = nt;
        stmt->col_text_cap = nc;
        stmt->col_offsets_cap = (size_t)col_count;
    }
    return 1;
}

static int stmt_index_result_buf(yazabase_stmt_t *stmt) {
    stmt_free_col_names(stmt);
    stmt->col_count = 0;
    stmt->row_count = 0;
    if (stmt->result_len < 8) return YAZABASE_OK;
    const uint8_t *buf = stmt->result_buf;
    size_t len = stmt->result_len;
    uint32_t col_count = read_u32_le(buf);
    uint32_t row_count = read_u32_le(buf + 4);
    size_t pos = 8;
    if (col_count > 0) {
        stmt->col_names = (char **)calloc(col_count, sizeof(char *));
        if (!stmt->col_names) return YAZABASE_NOMEM;
        stmt->col_count = (int)col_count;
        if (!stmt_ensure_col_scratch(stmt, (int)col_count)) return YAZABASE_NOMEM;
        for (uint32_t c = 0; c < col_count; c++) {
            if (pos + 4 > len) return YAZABASE_CORRUPT;
            uint32_t nlen = read_u32_le(buf + pos);
            pos += 4;
            if (pos + nlen > len) return YAZABASE_CORRUPT;
            stmt->col_names[c] = (char *)malloc((size_t)nlen + 1);
            if (!stmt->col_names[c]) return YAZABASE_NOMEM;
            if (nlen > 0) memcpy(stmt->col_names[c], buf + pos, nlen);
            stmt->col_names[c][nlen] = '\0';
            pos += nlen;
        }
    }
    if (row_count > stmt->row_offsets_cap) {
        size_t *ro = (size_t *)realloc(stmt->row_offsets, (size_t)row_count * sizeof(size_t));
        if (!ro) return YAZABASE_NOMEM;
        stmt->row_offsets = ro;
        stmt->row_offsets_cap = (size_t)row_count;
    }
    for (uint32_t r = 0; r < row_count; r++) {
        stmt->row_offsets[r] = pos;
        for (uint32_t c = 0; c < col_count; c++) {
            if (pos >= len) return YAZABASE_CORRUPT;
            uint8_t tag = buf[pos++];
            if (tag == 0) {
                /* nothing */
            } else if (tag == 1 || tag == 2) {
                if (pos + 8 > len) return YAZABASE_CORRUPT;
                pos += 8;
            } else if (tag == 3) {
                if (pos + 4 > len) return YAZABASE_CORRUPT;
                uint32_t vlen = read_u32_le(buf + pos);
                pos += 4;
                if (pos + vlen > len) return YAZABASE_CORRUPT;
                pos += vlen;
            } else {
                return YAZABASE_CORRUPT;
            }
        }
    }
    stmt->row_count = (int)row_count;
    return YAZABASE_OK;
}

static void stmt_index_current_row_cols(yazabase_stmt_t *stmt) {
    if (stmt->current_row < 0 || stmt->current_row >= stmt->row_count) return;
    const uint8_t *buf = stmt->result_buf;
    size_t pos = stmt->row_offsets[stmt->current_row];
    for (int c = 0; c < stmt->col_count; c++) {
        stmt->col_offsets[c] = pos;
        uint8_t tag = buf[pos++];
        if (tag == 1 || tag == 2) pos += 8;
        else if (tag == 3) {
            uint32_t vlen = read_u32_le(buf + pos);
            pos += 4 + vlen;
        }
    }
}

#else

/* Standalone dynamic-loader dispatch to libyazabase_inproc if available */
typedef struct YdbDlApi {
    int attempted;
    int loaded;
    int (*open)(const char *, const char *, yazabase_t **);
    int (*close)(yazabase_t *);
    const char *(*errmsg)(yazabase_t *);
    int (*exec)(yazabase_t *, const char *, yazabase_result_t **);
    int (*prepare)(yazabase_t *, const char *, yazabase_stmt_t **);
    int (*bind_int64)(yazabase_stmt_t *, int, int64_t);
    int (*bind_double)(yazabase_stmt_t *, int, double);
    int (*bind_text)(yazabase_stmt_t *, int, const char *, int);
    int (*bind_null)(yazabase_stmt_t *, int);
    int (*step)(yazabase_stmt_t *);
    int (*reset)(yazabase_stmt_t *);
    int (*clear_bindings)(yazabase_stmt_t *);
    int (*column_count)(const yazabase_stmt_t *);
    const char *(*column_name)(const yazabase_stmt_t *, int);
    int64_t (*column_int64)(const yazabase_stmt_t *, int);
    double (*column_double)(const yazabase_stmt_t *, int);
    const char *(*column_text)(const yazabase_stmt_t *, int);
    int (*column_is_null)(const yazabase_stmt_t *, int);
    int64_t (*stmt_affected_rows)(const yazabase_stmt_t *);
    int (*finalize)(yazabase_stmt_t *);
    int (*backup)(yazabase_t *, const char *);
    int (*checkpoint)(yazabase_t *);
} YdbDlApi;

static YdbDlApi g_dl;
#if !defined(_WIN32)
static pthread_mutex_t g_dl_lock = PTHREAD_MUTEX_INITIALIZER;
#endif

static int ydb_dl_ensure(void) {
#if defined(_WIN32)
    return 0;
#else
    pthread_mutex_lock(&g_dl_lock);
    if (!g_dl.attempted) {
        g_dl.attempted = 1;
#if defined(__APPLE__)
        void *h = dlopen("libyazabase_inproc.dylib", RTLD_LAZY | RTLD_LOCAL);
#else
        void *h = dlopen("libyazabase_inproc.so", RTLD_LAZY | RTLD_LOCAL);
#endif
        if (h) {
            *(void **)&g_dl.open = dlsym(h, "yazabase_open");
            *(void **)&g_dl.close = dlsym(h, "yazabase_close");
            *(void **)&g_dl.errmsg = dlsym(h, "yazabase_errmsg");
            *(void **)&g_dl.exec = dlsym(h, "yazabase_exec");
            *(void **)&g_dl.prepare = dlsym(h, "yazabase_prepare");
            *(void **)&g_dl.bind_int64 = dlsym(h, "yazabase_bind_int64");
            *(void **)&g_dl.bind_double = dlsym(h, "yazabase_bind_double");
            *(void **)&g_dl.bind_text = dlsym(h, "yazabase_bind_text");
            *(void **)&g_dl.bind_null = dlsym(h, "yazabase_bind_null");
            *(void **)&g_dl.step = dlsym(h, "yazabase_step");
            *(void **)&g_dl.reset = dlsym(h, "yazabase_reset");
            *(void **)&g_dl.clear_bindings = dlsym(h, "yazabase_clear_bindings");
            *(void **)&g_dl.column_count = dlsym(h, "yazabase_column_count");
            *(void **)&g_dl.column_name = dlsym(h, "yazabase_column_name");
            *(void **)&g_dl.column_int64 = dlsym(h, "yazabase_column_int64");
            *(void **)&g_dl.column_double = dlsym(h, "yazabase_column_double");
            *(void **)&g_dl.column_text = dlsym(h, "yazabase_column_text");
            *(void **)&g_dl.column_is_null = dlsym(h, "yazabase_column_is_null");
            *(void **)&g_dl.stmt_affected_rows = dlsym(h, "yazabase_stmt_affected_rows");
            *(void **)&g_dl.finalize = dlsym(h, "yazabase_finalize");
            *(void **)&g_dl.backup = dlsym(h, "yazabase_backup");
            *(void **)&g_dl.checkpoint = dlsym(h, "yazabase_checkpoint");
            if (g_dl.open && g_dl.close && g_dl.exec) {
                g_dl.loaded = 1;
            }
        }
    }
    int ok = g_dl.loaded;
    pthread_mutex_unlock(&g_dl_lock);
    return ok;
#endif
}

#endif

const char *yazabase_version(void) {
    return YAZABASE_VERSION_STR;
}

int yazabase_version_number(void) {
    return YAZABASE_VERSION_NUM;
}

int yazabase_open(const char *dir_path, const char *db_name, yazabase_t **out_db) {
    if (!dir_path || !db_name || !out_db) {
        return YAZABASE_MISUSE;
    }
    *out_db = NULL;
#ifdef YAZABASE_INPROC
    yazabase_t *db = (yazabase_t *)calloc(1, sizeof(yazabase_t));
    if (!db) return YAZABASE_NOMEM;
    const int dir_len = snprintf(db->dir, sizeof(db->dir), "%s", dir_path);
    const int name_len = snprintf(db->name, sizeof(db->name), "%s", db_name);
    if (dir_len < 0 || (size_t)dir_len >= sizeof(db->dir) ||
        name_len < 0 || (size_t)name_len >= sizeof(db->name)) {
        free(db);
        return YAZABASE_MISUSE;
    }
    if (!ydb_inproc_ensure_started()) {
        free(db);
        return YAZABASE_ERROR;
    }
    pthread_mutex_lock(&g_mbox.call_lock);
    int64_t sid = -1;
    int rc = ydb_inproc_call_locked(db, YDB_OP_OPEN, 0, 0, db->dir, db->name,
                                    0, NULL, NULL, NULL, NULL, &sid, NULL);
    pthread_mutex_unlock(&g_mbox.call_lock);
    if (rc != YAZABASE_OK) {
        free(db);
        return rc;
    }
    db->session_id = sid;
    db->open_ok = 1;
    *out_db = db;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure()) {
        return g_dl.open(dir_path, db_name, out_db);
    }
    yazabase_t *db = (yazabase_t *)calloc(1, sizeof(yazabase_t));
    if (!db) return YAZABASE_NOMEM;
    const int dir_len = snprintf(db->dir, sizeof(db->dir), "%s", dir_path);
    const int name_len = snprintf(db->name, sizeof(db->name), "%s", db_name);
    if (dir_len < 0 || (size_t)dir_len >= sizeof(db->dir) ||
        name_len < 0 || (size_t)name_len >= sizeof(db->name)) {
        free(db);
        return YAZABASE_MISUSE;
    }
    snprintf(db->last_error, sizeof(db->last_error), "%s",
             "in-process engine libyazabase_inproc not loaded; link libyazabase_inproc or place it on library path");
    *out_db = db;
    return YAZABASE_OK;
#endif
}

int yazabase_close(yazabase_t *db) {
    if (!db) return YAZABASE_OK;
#ifdef YAZABASE_INPROC
    int rc = YAZABASE_OK;
    if (db->open_ok && ydb_inproc_ensure_started()) {
        pthread_mutex_lock(&g_mbox.call_lock);
        rc = ydb_inproc_call_locked(db, YDB_OP_CLOSE, db->session_id, 0, NULL, NULL,
                                    0, NULL, NULL, NULL, NULL, NULL, NULL);
        pthread_mutex_unlock(&g_mbox.call_lock);
        db->open_ok = 0;
    }
    free(db);
    return rc;
#else
    if (ydb_dl_ensure()) return g_dl.close(db);
    free(db);
    return YAZABASE_OK;
#endif
}

const char *yazabase_errmsg(yazabase_t *db) {
    if (!db) return "Database handle is NULL";
#ifndef YAZABASE_INPROC
    if (ydb_dl_ensure() && g_dl.errmsg) return g_dl.errmsg(db);
#endif
    return db->last_error;
}

int yazabase_exec(yazabase_t *db, const char *sql, yazabase_result_t **out_result) {
    if (!db || !sql) return YAZABASE_MISUSE;
    if (out_result) *out_result = NULL;
#ifdef YAZABASE_INPROC
    if (!db->open_ok) return YAZABASE_MISUSE;
    pthread_mutex_lock(&g_mbox.call_lock);
    int64_t affected = 0;
    int rc = ydb_inproc_call_locked(db, YDB_OP_EXEC, db->session_id, 0, sql, NULL,
                                    0, NULL, NULL, NULL, NULL, NULL, &affected);
    int dec_rc = YAZABASE_OK;
    if (rc == YAZABASE_OK && out_result) {
        dec_rc = ydb_decode_binary_to_result(g_mbox.result_buf, g_mbox.result_len, affected, out_result);
    }
    pthread_mutex_unlock(&g_mbox.call_lock);
    return rc != YAZABASE_OK ? rc : dec_rc;
#else
    if (ydb_dl_ensure()) return g_dl.exec(db, sql, out_result);
    snprintf(db->last_error, sizeof(db->last_error), "%s",
             "in-process engine libyazabase_inproc not loaded; link libyazabase_inproc or place it on library path");
    return YAZABASE_ERROR;
#endif
}

int yazabase_prepare(yazabase_t *db, const char *sql, yazabase_stmt_t **out_stmt) {
    if (!db || !sql || !out_stmt) return YAZABASE_MISUSE;
    *out_stmt = NULL;
#ifdef YAZABASE_INPROC
    if (!db->open_ok) return YAZABASE_MISUSE;
    pthread_mutex_lock(&g_mbox.call_lock);
    int64_t stid = -1;
    int rc = ydb_inproc_call_locked(db, YDB_OP_PREPARE, db->session_id, 0, sql, NULL,
                                    0, NULL, NULL, NULL, NULL, &stid, NULL);
    pthread_mutex_unlock(&g_mbox.call_lock);
    if (rc != YAZABASE_OK) return rc;
    yazabase_stmt_t *stmt = (yazabase_stmt_t *)calloc(1, sizeof(yazabase_stmt_t));
    if (!stmt) return YAZABASE_NOMEM;
    stmt->db = db;
    stmt->stmt_id = stid;
    stmt->current_row = -1;
    *out_stmt = stmt;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.prepare) return g_dl.prepare(db, sql, out_stmt);
    snprintf(db->last_error, sizeof(db->last_error), "%s",
             "in-process engine libyazabase_inproc not loaded; link libyazabase_inproc or place it on library path");
    return YAZABASE_ERROR;
#endif
}

int yazabase_bind_int64(yazabase_stmt_t *stmt, int param_idx, int64_t value) {
#ifdef YAZABASE_INPROC
    if (!stmt || param_idx < 1 || param_idx > YDB_MAX_PARAMS) return YAZABASE_MISUSE;
    int idx = param_idx - 1;
    free(stmt->param_str[idx]);
    stmt->param_str[idx] = NULL;
    stmt->param_types[idx] = 1;
    stmt->param_i64[idx] = value;
    if (param_idx > stmt->param_count) stmt->param_count = param_idx;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.bind_int64) return g_dl.bind_int64(stmt, param_idx, value);
    return YAZABASE_ERROR;
#endif
}

int yazabase_bind_double(yazabase_stmt_t *stmt, int param_idx, double value) {
#ifdef YAZABASE_INPROC
    if (!stmt || param_idx < 1 || param_idx > YDB_MAX_PARAMS) return YAZABASE_MISUSE;
    int idx = param_idx - 1;
    free(stmt->param_str[idx]);
    stmt->param_str[idx] = NULL;
    stmt->param_types[idx] = 2;
    stmt->param_f64[idx] = value;
    if (param_idx > stmt->param_count) stmt->param_count = param_idx;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.bind_double) return g_dl.bind_double(stmt, param_idx, value);
    return YAZABASE_ERROR;
#endif
}

int yazabase_bind_text(yazabase_stmt_t *stmt, int param_idx, const char *text, int len) {
#ifdef YAZABASE_INPROC
    if (!stmt || param_idx < 1 || param_idx > YDB_MAX_PARAMS) return YAZABASE_MISUSE;
    if (!text) return yazabase_bind_null(stmt, param_idx);
    size_t n = len < 0 ? strlen(text) : (size_t)len;
    char *copy = (char *)malloc(n + 1);
    if (!copy) return YAZABASE_NOMEM;
    if (n > 0) memcpy(copy, text, n);
    copy[n] = '\0';
    int idx = param_idx - 1;
    free(stmt->param_str[idx]);
    stmt->param_str[idx] = copy;
    stmt->param_types[idx] = 3;
    if (param_idx > stmt->param_count) stmt->param_count = param_idx;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.bind_text) return g_dl.bind_text(stmt, param_idx, text, len);
    return YAZABASE_ERROR;
#endif
}

int yazabase_bind_null(yazabase_stmt_t *stmt, int param_idx) {
#ifdef YAZABASE_INPROC
    if (!stmt || param_idx < 1 || param_idx > YDB_MAX_PARAMS) return YAZABASE_MISUSE;
    int idx = param_idx - 1;
    free(stmt->param_str[idx]);
    stmt->param_str[idx] = NULL;
    stmt->param_types[idx] = 0;
    if (param_idx > stmt->param_count) stmt->param_count = param_idx;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.bind_null) return g_dl.bind_null(stmt, param_idx);
    return YAZABASE_ERROR;
#endif
}

int yazabase_step(yazabase_stmt_t *stmt) {
#ifdef YAZABASE_INPROC
    if (!stmt || !stmt->db || !stmt->db->open_ok) return YAZABASE_MISUSE;
    if (!stmt->executed) {
        pthread_mutex_lock(&g_mbox.call_lock);
        int64_t affected = 0;
        int rc = ydb_inproc_call_locked(stmt->db, YDB_OP_STMT_EXEC, stmt->db->session_id, stmt->stmt_id,
                                        NULL, NULL, stmt->param_count, stmt->param_types,
                                        stmt->param_i64, stmt->param_f64, stmt->param_str,
                                        NULL, &affected);
        if (rc == YAZABASE_OK) {
            stmt->affected_rows = affected;
            if (g_mbox.result_len > stmt->result_cap) {
                uint8_t *nb = (uint8_t *)realloc(stmt->result_buf, g_mbox.result_len);
                if (!nb) {
                    pthread_mutex_unlock(&g_mbox.call_lock);
                    return YAZABASE_NOMEM;
                }
                stmt->result_buf = nb;
                stmt->result_cap = g_mbox.result_len;
            }
            if (g_mbox.result_len > 0) {
                memcpy(stmt->result_buf, g_mbox.result_buf, g_mbox.result_len);
            }
            stmt->result_len = g_mbox.result_len;
        }
        pthread_mutex_unlock(&g_mbox.call_lock);
        if (rc != YAZABASE_OK) return rc;
        int idx_rc = stmt_index_result_buf(stmt);
        if (idx_rc != YAZABASE_OK) return idx_rc;
        stmt->executed = 1;
        stmt->current_row = -1;
    }
    if (stmt->current_row + 1 < stmt->row_count) {
        stmt->current_row++;
        stmt_index_current_row_cols(stmt);
        return YAZABASE_ROW;
    }
    return YAZABASE_DONE;
#else
    if (ydb_dl_ensure() && g_dl.step) return g_dl.step(stmt);
    return YAZABASE_ERROR;
#endif
}

int yazabase_reset(yazabase_stmt_t *stmt) {
#ifdef YAZABASE_INPROC
    if (!stmt) return YAZABASE_MISUSE;
    stmt->executed = 0;
    stmt->current_row = -1;
    stmt->row_count = 0;
    stmt->result_len = 0;
    stmt->affected_rows = 0;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.reset) return g_dl.reset(stmt);
    return YAZABASE_ERROR;
#endif
}

int yazabase_clear_bindings(yazabase_stmt_t *stmt) {
#ifdef YAZABASE_INPROC
    if (!stmt) return YAZABASE_MISUSE;
    for (int i = 0; i < YDB_MAX_PARAMS; i++) {
        free(stmt->param_str[i]);
        stmt->param_str[i] = NULL;
        stmt->param_types[i] = 0;
        stmt->param_i64[i] = 0;
        stmt->param_f64[i] = 0.0;
    }
    stmt->param_count = 0;
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.clear_bindings) return g_dl.clear_bindings(stmt);
    return YAZABASE_ERROR;
#endif
}

int yazabase_column_count(const yazabase_stmt_t *stmt) {
#ifdef YAZABASE_INPROC
    return stmt ? stmt->col_count : 0;
#else
    if (ydb_dl_ensure() && g_dl.column_count) return g_dl.column_count(stmt);
    return 0;
#endif
}

const char *yazabase_column_name(const yazabase_stmt_t *stmt, int col_idx) {
#ifdef YAZABASE_INPROC
    if (!stmt || !stmt->col_names || col_idx < 0 || col_idx >= stmt->col_count) return "";
    return stmt->col_names[col_idx] ? stmt->col_names[col_idx] : "";
#else
    if (ydb_dl_ensure() && g_dl.column_name) return g_dl.column_name(stmt, col_idx);
    return "";
#endif
}

int yazabase_column_is_null(const yazabase_stmt_t *stmt, int col_idx) {
#ifdef YAZABASE_INPROC
    if (!stmt || stmt->current_row < 0 || stmt->current_row >= stmt->row_count ||
        col_idx < 0 || col_idx >= stmt->col_count) return 1;
    return stmt->result_buf[stmt->col_offsets[col_idx]] == 0 ? 1 : 0;
#else
    if (ydb_dl_ensure() && g_dl.column_is_null) return g_dl.column_is_null(stmt, col_idx);
    return 1;
#endif
}

int64_t yazabase_column_int64(const yazabase_stmt_t *stmt, int col_idx) {
#ifdef YAZABASE_INPROC
    if (!stmt || stmt->current_row < 0 || stmt->current_row >= stmt->row_count ||
        col_idx < 0 || col_idx >= stmt->col_count) return 0;
    const uint8_t *p = stmt->result_buf + stmt->col_offsets[col_idx];
    uint8_t tag = p[0];
    if (tag == 1) return read_i64_le(p + 1);
    if (tag == 2) return (int64_t)read_f64_le(p + 1);
    if (tag == 3) {
        uint32_t vlen = read_u32_le(p + 1);
        char tmp[64];
        size_t n = vlen < sizeof(tmp) - 1 ? vlen : sizeof(tmp) - 1;
        memcpy(tmp, p + 5, n);
        tmp[n] = '\0';
        return strtoll(tmp, NULL, 10);
    }
    return 0;
#else
    if (ydb_dl_ensure() && g_dl.column_int64) return g_dl.column_int64(stmt, col_idx);
    return 0;
#endif
}

double yazabase_column_double(const yazabase_stmt_t *stmt, int col_idx) {
#ifdef YAZABASE_INPROC
    if (!stmt || stmt->current_row < 0 || stmt->current_row >= stmt->row_count ||
        col_idx < 0 || col_idx >= stmt->col_count) return 0.0;
    const uint8_t *p = stmt->result_buf + stmt->col_offsets[col_idx];
    uint8_t tag = p[0];
    if (tag == 2) return read_f64_le(p + 1);
    if (tag == 1) return (double)read_i64_le(p + 1);
    if (tag == 3) {
        uint32_t vlen = read_u32_le(p + 1);
        char tmp[64];
        size_t n = vlen < sizeof(tmp) - 1 ? vlen : sizeof(tmp) - 1;
        memcpy(tmp, p + 5, n);
        tmp[n] = '\0';
        return strtod(tmp, NULL);
    }
    return 0.0;
#else
    if (ydb_dl_ensure() && g_dl.column_double) return g_dl.column_double(stmt, col_idx);
    return 0.0;
#endif
}

const char *yazabase_column_text(const yazabase_stmt_t *stmt, int col_idx) {
#ifdef YAZABASE_INPROC
    if (!stmt || stmt->current_row < 0 || stmt->current_row >= stmt->row_count ||
        col_idx < 0 || col_idx >= stmt->col_count) return NULL;
    const uint8_t *p = stmt->result_buf + stmt->col_offsets[col_idx];
    uint8_t tag = p[0];
    if (tag == 0) return NULL;
    size_t need = 64;
    const uint8_t *copy_src = NULL;
    size_t copy_len = 0;
    char tmp[64];
    if (tag == 1) {
        snprintf(tmp, sizeof(tmp), "%lld", (long long)read_i64_le(p + 1));
        copy_src = (const uint8_t *)tmp;
        copy_len = strlen(tmp);
        need = copy_len + 1;
    } else if (tag == 2) {
        snprintf(tmp, sizeof(tmp), "%.15g", read_f64_le(p + 1));
        copy_src = (const uint8_t *)tmp;
        copy_len = strlen(tmp);
        need = copy_len + 1;
    } else if (tag == 3) {
        copy_len = read_u32_le(p + 1);
        copy_src = p + 5;
        need = copy_len + 1;
    }
    if (need > stmt->col_text_cap[col_idx]) {
        char *nb = (char *)realloc(stmt->col_text_buf[col_idx], need);
        if (!nb) return NULL;
        stmt->col_text_buf[col_idx] = nb;
        stmt->col_text_cap[col_idx] = need;
    }
    if (copy_len > 0 && copy_src) {
        memcpy(stmt->col_text_buf[col_idx], copy_src, copy_len);
    }
    stmt->col_text_buf[col_idx][copy_len] = '\0';
    return stmt->col_text_buf[col_idx];
#else
    if (ydb_dl_ensure() && g_dl.column_text) return g_dl.column_text(stmt, col_idx);
    return NULL;
#endif
}

int64_t yazabase_stmt_affected_rows(const yazabase_stmt_t *stmt) {
#ifdef YAZABASE_INPROC
    return stmt ? stmt->affected_rows : 0;
#else
    if (ydb_dl_ensure() && g_dl.stmt_affected_rows) return g_dl.stmt_affected_rows(stmt);
    return 0;
#endif
}

int yazabase_finalize(yazabase_stmt_t *stmt) {
    if (!stmt) return YAZABASE_OK;
#ifdef YAZABASE_INPROC
    if (stmt->db && stmt->db->open_ok && ydb_inproc_ensure_started()) {
        pthread_mutex_lock(&g_mbox.call_lock);
        (void)ydb_inproc_call_locked(stmt->db, YDB_OP_STMT_FINALIZE, stmt->db->session_id, stmt->stmt_id,
                                     NULL, NULL, 0, NULL, NULL, NULL, NULL, NULL, NULL);
        pthread_mutex_unlock(&g_mbox.call_lock);
    }
    stmt_free_col_names(stmt);
    for (int i = 0; i < YDB_MAX_PARAMS; i++) free(stmt->param_str[i]);
    if (stmt->col_text_buf) {
        for (size_t i = 0; i < stmt->col_offsets_cap; i++) free(stmt->col_text_buf[i]);
        free(stmt->col_text_buf);
    }
    free(stmt->col_text_cap);
    free(stmt->col_offsets);
    free(stmt->row_offsets);
    free(stmt->result_buf);
    free(stmt);
    return YAZABASE_OK;
#else
    if (ydb_dl_ensure() && g_dl.finalize) return g_dl.finalize(stmt);
    free(stmt);
    return YAZABASE_OK;
#endif
}

int yazabase_backup(yazabase_t *db, const char *dest_dir) {
    if (!db || !dest_dir) return YAZABASE_MISUSE;
#ifdef YAZABASE_INPROC
    if (!db->open_ok) return YAZABASE_MISUSE;
    pthread_mutex_lock(&g_mbox.call_lock);
    int rc = ydb_inproc_call_locked(db, YDB_OP_BACKUP, db->session_id, 0, dest_dir, db->name,
                                    0, NULL, NULL, NULL, NULL, NULL, NULL);
    pthread_mutex_unlock(&g_mbox.call_lock);
    return rc;
#else
    if (ydb_dl_ensure() && g_dl.backup) return g_dl.backup(db, dest_dir);
    return YAZABASE_ERROR;
#endif
}

int yazabase_checkpoint(yazabase_t *db) {
    if (!db) return YAZABASE_MISUSE;
#ifdef YAZABASE_INPROC
    if (!db->open_ok) return YAZABASE_MISUSE;
    pthread_mutex_lock(&g_mbox.call_lock);
    int rc = ydb_inproc_call_locked(db, YDB_OP_CHECKPOINT, db->session_id, 0, NULL, NULL,
                                    0, NULL, NULL, NULL, NULL, NULL, NULL);
    pthread_mutex_unlock(&g_mbox.call_lock);
    return rc;
#else
    if (ydb_dl_ensure() && g_dl.checkpoint) return g_dl.checkpoint(db);
    return YAZABASE_ERROR;
#endif
}

int yazabase_result_row_count(const yazabase_result_t *res) {
    return res ? res->row_count : 0;
}

int yazabase_result_column_count(const yazabase_result_t *res) {
    return res ? res->col_count : 0;
}

const char *yazabase_result_column_name(const yazabase_result_t *res, int col_idx) {
    if (!res || !res->col_names || col_idx < 0 || col_idx >= res->col_count) return "";
    return res->col_names[col_idx] ? res->col_names[col_idx] : "";
}

const char *yazabase_result_value(const yazabase_result_t *res, int row_idx, int col_idx) {
    if (!res || !res->cells || !res->null_flags ||
        row_idx < 0 || row_idx >= res->row_count || col_idx < 0 || col_idx >= res->col_count) {
        return "";
    }
    if (res->null_flags[row_idx] && res->null_flags[row_idx][col_idx]) return NULL;
    if (!res->cells[row_idx]) return "";
    return res->cells[row_idx][col_idx] ? res->cells[row_idx][col_idx] : "";
}

int yazabase_result_is_null(const yazabase_result_t *res, int row_idx, int col_idx) {
    if (!res || !res->null_flags ||
        row_idx < 0 || row_idx >= res->row_count || col_idx < 0 || col_idx >= res->col_count) {
        return 1;
    }
    if (!res->null_flags[row_idx]) return 1;
    return res->null_flags[row_idx][col_idx];
}

int64_t yazabase_result_affected_rows(const yazabase_result_t *res) {
    return res ? res->affected_rows : 0;
}

void yazabase_free_result(yazabase_result_t *res) {
    if (!res) return;
    if (res->col_names) {
        for (int c = 0; c < res->col_count; c++) {
            free(res->col_names[c]);
        }
        free(res->col_names);
    }
    if (res->cells) {
        for (int r = 0; r < res->row_count; r++) {
            if (res->cells[r]) {
                for (int c = 0; c < res->col_count; c++) {
                    free(res->cells[r][c]);
                }
                free(res->cells[r]);
            }
        }
        free(res->cells);
    }
    if (res->null_flags) {
        for (int r = 0; r < res->row_count; r++) {
            free(res->null_flags[r]);
        }
        free(res->null_flags);
    }
    free(res);
}

static int ybif_buf_ensure(uint8_t **buf, size_t *cap, size_t needed) {
    if (needed <= *cap) {
        return 1;
    }
    size_t new_cap = (*cap == 0) ? 256 : *cap;
    while (new_cap < needed) {
        if (new_cap > (SIZE_MAX / 2)) {
            return 0;
        }
        new_cap *= 2;
    }
    uint8_t *grown = (uint8_t *)realloc(*buf, new_cap);
    if (!grown) {
        return 0;
    }
    *buf = grown;
    *cap = new_cap;
    return 1;
}

static void ybif_write_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

int yazabase_result_encode_ybif(const yazabase_result_t *res,
                                uint8_t **out_buf,
                                size_t *out_len) {
    if (!res || !out_buf || !out_len || res->col_count < 0 || res->row_count < 0) {
        return YAZABASE_MISUSE;
    }
    *out_buf = NULL;
    *out_len = 0;

    size_t total = 6 + 1 + 4 + 4;
    for (int c = 0; c < res->col_count; c++) {
        const char *name = (res->col_names && res->col_names[c]) ? res->col_names[c] : "";
        size_t nlen = strlen(name);
        if (nlen > UINT32_MAX || total > SIZE_MAX - 4 - nlen) {
            return YAZABASE_NOMEM;
        }
        total += 4 + nlen;
    }
    for (int r = 0; r < res->row_count; r++) {
        for (int c = 0; c < res->col_count; c++) {
            int is_null = (res->null_flags && res->null_flags[r] && res->null_flags[r][c]) ||
                          !res->cells || !res->cells[r] || !res->cells[r][c];
            if (is_null) {
                if (total > SIZE_MAX - 1) return YAZABASE_NOMEM;
                total += 1;
            } else {
                size_t vlen = strlen(res->cells[r][c]);
                if (vlen > UINT32_MAX || total > SIZE_MAX - 5 - vlen) {
                    return YAZABASE_NOMEM;
                }
                total += 5 + vlen;
            }
        }
    }

    uint8_t *buf = NULL;
    size_t cap = 0;
    if (!ybif_buf_ensure(&buf, &cap, total)) {
        return YAZABASE_NOMEM;
    }

    size_t pos = 0;
    memcpy(buf + pos, "YBIF\x01\x00", 6);
    pos += 6;
    buf[pos++] = 9;
    ybif_write_u32_le(buf + pos, (uint32_t)res->col_count);
    pos += 4;

    for (int c = 0; c < res->col_count; c++) {
        const char *name = (res->col_names && res->col_names[c]) ? res->col_names[c] : "";
        size_t nlen = strlen(name);
        ybif_write_u32_le(buf + pos, (uint32_t)nlen);
        pos += 4;
        if (nlen > 0) {
            memcpy(buf + pos, name, nlen);
            pos += nlen;
        }
    }

    ybif_write_u32_le(buf + pos, (uint32_t)res->row_count);
    pos += 4;

    for (int r = 0; r < res->row_count; r++) {
        for (int c = 0; c < res->col_count; c++) {
            int is_null = (res->null_flags && res->null_flags[r] && res->null_flags[r][c]) ||
                          !res->cells || !res->cells[r] || !res->cells[r][c];
            if (is_null) {
                buf[pos++] = 0;
            } else {
                const char *val = res->cells[r][c];
                size_t vlen = strlen(val);
                buf[pos++] = 3;
                ybif_write_u32_le(buf + pos, (uint32_t)vlen);
                pos += 4;
                if (vlen > 0) {
                    memcpy(buf + pos, val, vlen);
                    pos += vlen;
                }
            }
        }
    }

    *out_buf = buf;
    *out_len = pos;
    return YAZABASE_OK;
}

void yazabase_free_buffer(void *buf) {
    free(buf);
}
