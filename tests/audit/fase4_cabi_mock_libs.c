/*
 * Fase 4 C-ABI Mock Shared Library + Real POSIX PTY Helper.
 * Verifies exact YAZA std/ffi vtable & pointer/buffer marshaling with live leak accounting.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <util.h>
#elif defined(__linux__)
#include <pty.h>
#endif

static int64_t g_live_allocs = 0;

int64_t fase4_mock_live_allocs(void) {
    return g_live_allocs;
}

/* ---- POSIX PTY Pair Helper for Live Serial / Modbus RTU Verification ---- */

int64_t fase4_openpty_pair(int64_t *out_master_fd, char *out_slave_path, int64_t max_len) {
    if (!out_master_fd || !out_slave_path || max_len < 64) return -1;
    int master = -1;
    int slave = -1;
    char namebuf[256];
    memset(namebuf, 0, sizeof(namebuf));
    if (openpty(&master, &slave, namebuf, NULL, NULL) != 0) {
        return -1;
    }
    close(slave);
    int fl = fcntl(master, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(master, F_SETFL, fl | O_NONBLOCK);
    snprintf(out_slave_path, (size_t)max_len, "%s", namebuf);
    *out_master_fd = (int64_t)master;
    return 0;
}

int64_t fase4_fd_read(int64_t fd, unsigned char *buf, int64_t max_len, int64_t timeout_ms) {
    if (fd < 0 || !buf || max_len <= 0) return -1;
    struct pollfd pfd;
    pfd.fd = (int)fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int got = 0;
    while (got < max_len) {
        int pr = poll(&pfd, 1, got == 0 ? (int)timeout_ms : 50);
        if (pr <= 0) break;
        ssize_t n = read((int)fd, buf + got, (size_t)(max_len - got));
        if (n <= 0) {
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            break;
        }
        got += (int)n;
    }
    return (int64_t)got;
}

int64_t fase4_fd_write(int64_t fd, const unsigned char *buf, int64_t len) {
    if (fd < 0 || !buf || len <= 0) return -1;
    ssize_t n = write((int)fd, buf, (size_t)len);
    return (int64_t)n;
}

int64_t fase4_fd_close(int64_t fd) {
    if (fd < 0) return -1;
    return (int64_t)close((int)fd);
}

/* ---- 1. ONNX Runtime C API Vtable Mock ---- */

typedef struct MockOrtStatus { char msg[64]; } MockOrtStatus;
typedef struct MockOrtEnv { int level; } MockOrtEnv;
typedef struct MockOrtOpts { int threads; } MockOrtOpts;
typedef struct MockOrtSess { int active; } MockOrtSess;
typedef struct MockOrtMemInfo { int kind; } MockOrtMemInfo;
typedef struct MockOrtValue { float *data; size_t count; int owns_data; } MockOrtValue;

static const char *mock_ort_get_err_msg(const MockOrtStatus *s) { return s ? s->msg : ""; }
static MockOrtStatus *mock_ort_create_env(int level, const char *log_id, MockOrtEnv **out) {
    (void)log_id;
    MockOrtEnv *e = (MockOrtEnv *)calloc(1, sizeof(*e));
    e->level = level;
    g_live_allocs++;
    *out = e;
    return NULL;
}
static MockOrtStatus *mock_ort_create_opts(MockOrtOpts **out) {
    MockOrtOpts *o = (MockOrtOpts *)calloc(1, sizeof(*o));
    g_live_allocs++;
    *out = o;
    return NULL;
}
static MockOrtStatus *mock_ort_set_threads(MockOrtOpts *o, int t) {
    if (o) o->threads = t;
    return NULL;
}
static MockOrtStatus *mock_ort_create_sess(const MockOrtEnv *e, const char *path, const MockOrtOpts *o, MockOrtSess **out) {
    (void)e; (void)path; (void)o;
    MockOrtSess *s = (MockOrtSess *)calloc(1, sizeof(*s));
    s->active = 1;
    g_live_allocs++;
    *out = s;
    return NULL;
}
static MockOrtStatus *mock_ort_create_mi(int a, int b, MockOrtMemInfo **out) {
    (void)a; (void)b;
    MockOrtMemInfo *m = (MockOrtMemInfo *)calloc(1, sizeof(*m));
    g_live_allocs++;
    *out = m;
    return NULL;
}
static MockOrtStatus *mock_ort_create_tensor(const MockOrtMemInfo *mi, void *data, size_t byte_len,
                                             const int64_t *shape, size_t shape_len, int dtype, MockOrtValue **out) {
    (void)mi; (void)shape; (void)shape_len;
    if (dtype != 1 || (byte_len % sizeof(float)) != 0) {
        MockOrtStatus *st = (MockOrtStatus *)calloc(1, sizeof(*st));
        snprintf(st->msg, sizeof(st->msg), "invalid tensor dtype/len");
        g_live_allocs++;
        return st;
    }
    MockOrtValue *v = (MockOrtValue *)calloc(1, sizeof(*v));
    v->data = (float *)data;
    v->count = byte_len / sizeof(float);
    v->owns_data = 0;
    g_live_allocs++;
    *out = v;
    return NULL;
}
static MockOrtStatus *mock_ort_run(MockOrtSess *s, const void *ro, const char *const *in_names,
                                   const MockOrtValue *const *inputs, size_t in_len,
                                   const char *const *out_names, size_t out_len, MockOrtValue **outputs) {
    (void)ro;
    if (!s || !s->active || in_len != 1 || out_len != 1 || !in_names[0] || !out_names[0]) {
        MockOrtStatus *st = (MockOrtStatus *)calloc(1, sizeof(*st));
        snprintf(st->msg, sizeof(st->msg), "invalid Run args");
        g_live_allocs++;
        return st;
    }
    const MockOrtValue *in_v = inputs[0];
    float *out_buf = (float *)malloc(in_v->count * sizeof(float));
    for (size_t i = 0; i < in_v->count; ++i) {
        out_buf[i] = 2.0f * in_v->data[i] + 1.0f;
    }
    MockOrtValue *ov = (MockOrtValue *)calloc(1, sizeof(*ov));
    ov->data = out_buf;
    ov->count = in_v->count;
    ov->owns_data = 1;
    g_live_allocs++;
    outputs[0] = ov;
    return NULL;
}
static MockOrtStatus *mock_ort_get_data(MockOrtValue *v, void **out) {
    *out = v ? (void *)v->data : NULL;
    return NULL;
}
static void mock_ort_rel_env(MockOrtEnv *p) { if (p) { free(p); g_live_allocs--; } }
static void mock_ort_rel_status(MockOrtStatus *p) { if (p) { free(p); g_live_allocs--; } }
static void mock_ort_rel_mi(MockOrtMemInfo *p) { if (p) { free(p); g_live_allocs--; } }
static void mock_ort_rel_sess(MockOrtSess *p) { if (p) { free(p); g_live_allocs--; } }
static void mock_ort_rel_opts(MockOrtOpts *p) { if (p) { free(p); g_live_allocs--; } }
static void mock_ort_rel_val(MockOrtValue *p) {
    if (p) {
        if (p->owns_data) free(p->data);
        free(p);
        g_live_allocs--;
    }
}

static void *g_ort_vtable[104];
static int g_ort_inited = 0;
static const void *mock_get_api(uint32_t ver) {
    if (ver < 1) return NULL;
    if (!g_ort_inited) {
        g_ort_inited = 1;
        memset(g_ort_vtable, 0, sizeof(g_ort_vtable));
        g_ort_vtable[2]  = (void *)mock_ort_get_err_msg;
        g_ort_vtable[3]  = (void *)mock_ort_create_env;
        g_ort_vtable[7]  = (void *)mock_ort_create_sess;
        g_ort_vtable[9]  = (void *)mock_ort_run;
        g_ort_vtable[10] = (void *)mock_ort_create_opts;
        g_ort_vtable[25] = (void *)mock_ort_set_threads;
        g_ort_vtable[49] = (void *)mock_ort_create_tensor;
        g_ort_vtable[51] = (void *)mock_ort_get_data;
        g_ort_vtable[69] = (void *)mock_ort_create_mi;
        g_ort_vtable[92] = (void *)mock_ort_rel_env;
        g_ort_vtable[93] = (void *)mock_ort_rel_status;
        g_ort_vtable[94] = (void *)mock_ort_rel_mi;
        g_ort_vtable[95] = (void *)mock_ort_rel_sess;
        g_ort_vtable[96] = (void *)mock_ort_rel_val;
        g_ort_vtable[98] = (void *)mock_ort_rel_opts;
    }
    return (const void *)g_ort_vtable;
}
static const char *mock_get_ver(void) { return "1.20.0-mock"; }
typedef struct MockOrtApiBase {
    const void *(*GetApi)(uint32_t);
    const char *(*GetVersionString)(void);
} MockOrtApiBase;
static MockOrtApiBase g_ort_base = { mock_get_api, mock_get_ver };
const void *OrtGetApiBase(void) { return &g_ort_base; }

/* ---- 2. Tesseract 5 Flat C API Mock ---- */

typedef struct MockTess { int w; int h; int bpp; int conf; } MockTess;
const char *TessVersion(void) { return "5.5.0-mock"; }
void *TessBaseAPICreate(void) {
    MockTess *t = (MockTess *)calloc(1, sizeof(*t));
    t->conf = 94;
    g_live_allocs++;
    return t;
}
int TessBaseAPIInit3(void *h, const char *dp, const char *lang) {
    (void)dp;
    return (h && lang && strcmp(lang, "eng") == 0) ? 0 : -1;
}
void TessBaseAPISetPageSegMode(void *h, int psm) { (void)h; (void)psm; }
void TessBaseAPISetImage(void *h, const unsigned char *px, int w, int ht, int bpp, int bpl) {
    MockTess *t = (MockTess *)h;
    if (t && px && w > 0 && ht > 0 && bpl >= w * bpp) {
        t->w = w; t->h = ht; t->bpp = bpp;
    }
}
char *TessBaseAPIGetUTF8Text(void *h) {
    MockTess *t = (MockTess *)h;
    if (!t || t->w <= 0 || t->h <= 0) return NULL;
    char *s = (char *)malloc(16);
    snprintf(s, 16, "INV-2026-0042");
    g_live_allocs++;
    return s;
}
void TessDeleteText(const char *t) {
    if (t) { free((void *)(uintptr_t)t); g_live_allocs--; }
}
int TessBaseAPIMeanTextConf(void *h) { return h ? ((MockTess *)h)->conf : 0; }
void TessBaseAPIEnd(void *h) { (void)h; }
void TessBaseAPIDelete(void *h) { if (h) { free(h); g_live_allocs--; } }

/* ---- 3. llama.cpp Mock ---- */

static int g_llama_up = 0;
void llama_backend_init(void) { g_llama_up = 1; }
void llama_backend_free(void) { g_llama_up = 0; }
int64_t llama_max_devices(void) { return 1; }
int llama_supports_mmap(void) { return 1; }
int llama_supports_gpu_offload(void) { return 1; }
void *yaza_llama_load_model(const char *path, int64_t ngl) {
    if (!g_llama_up || !path || ngl < 0) return NULL;
    int *m = (int *)calloc(1, sizeof(int));
    *m = 42;
    g_live_allocs++;
    return m;
}
void *yaza_llama_new_context(void *model, int64_t n_ctx, int64_t n_threads) {
    if (!model || n_ctx <= 0 || n_threads <= 0) return NULL;
    int *c = (int *)calloc(1, sizeof(int));
    *c = 7;
    g_live_allocs++;
    return c;
}
int64_t yaza_llama_eval_tokens(void *ctx, const int32_t *toks, int64_t count) {
    if (!ctx || !toks || count <= 0) return -1;
    int64_t sum = 0;
    for (int64_t i = 0; i < count; ++i) sum += toks[i];
    return sum;
}
void llama_free(void *c) { if (c) { free(c); g_live_allocs--; } }
void llama_model_free(void *m) { if (m) { free(m); g_live_allocs--; } }

/* ---- 4. open62541 OPC UA Mock ---- */

typedef struct MockUa { double last_val; int connected; } MockUa;
void *UA_Client_new(void) {
    MockUa *u = (MockUa *)calloc(1, sizeof(*u));
    u->last_val = 23.5;
    g_live_allocs++;
    return u;
}
int64_t UA_Client_connect(void *c, const char *url) {
    if (!c || !url || strncmp(url, "opc.tcp://", 10) != 0) return -1;
    ((MockUa *)c)->connected = 1;
    return 0;
}
int64_t yaza_opcua_read_f64(void *c, int64_t ns, const char *nid, double *out_val) {
    (void)ns; (void)nid;
    if (!c || !((MockUa *)c)->connected || !out_val) return -1;
    *out_val = ((MockUa *)c)->last_val;
    return 0;
}
int64_t yaza_opcua_write_f64(void *c, int64_t ns, const char *nid, const double *val) {
    (void)ns; (void)nid;
    if (!c || !((MockUa *)c)->connected || !val) return -1;
    ((MockUa *)c)->last_val = *val;
    return 0;
}
void UA_Client_disconnect(void *c) { if (c) ((MockUa *)c)->connected = 0; }
void UA_Client_delete(void *c) { if (c) { free(c); g_live_allocs--; } }

/* ---- 5. zenoh-c Mock ---- */

typedef struct MockZenoh { unsigned char data[256]; int64_t len; } MockZenoh;
void *yaza_zenoh_open(const char *loc) {
    (void)loc;
    MockZenoh *z = (MockZenoh *)calloc(1, sizeof(*z));
    g_live_allocs++;
    return z;
}
int64_t yaza_zenoh_put(void *s, const char *key, const unsigned char *data, int64_t len) {
    if (!s || !key || len < 0 || len > 256) return -1;
    MockZenoh *z = (MockZenoh *)s;
    if (len > 0 && data) memcpy(z->data, data, (size_t)len);
    z->len = len;
    return 0;
}
int64_t yaza_zenoh_get_first(void *s, const char *sel, unsigned char *out_buf, int64_t max_len) {
    if (!s || !sel || !out_buf || max_len <= 0) return -1;
    MockZenoh *z = (MockZenoh *)s;
    int64_t cp = z->len < max_len ? z->len : max_len;
    if (cp > 0) memcpy(out_buf, z->data, (size_t)cp);
    return cp;
}
void yaza_zenoh_close(void *s) { if (s) { free(s); g_live_allocs--; } }
