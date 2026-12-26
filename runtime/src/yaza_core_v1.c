#if !defined(_WIN32)
#  define _POSIX_C_SOURCE 200809L
#endif
#define YAZA_CORE_BUILD 1

#include "yaza_core_v1.h"
#include "yaza_runtime_v1.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  include <bcrypt.h>
#  include <direct.h>
#  include <io.h>
#  define YAZA_CORE_MKDIR(d) _mkdir(d)
#  define YAZA_CORE_ACCESS_X(p) (_access((p), 0) == 0)
#else
#  include <arpa/inet.h>
#  include <dlfcn.h>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <pthread.h>
#  include <sched.h>
#  include <stdatomic.h>
#  include <sys/mman.h>
#  include <sys/stat.h>
#  include <unistd.h>
#  define YAZA_CORE_MKDIR(d) mkdir((d), 0755)
#  define YAZA_CORE_ACCESS_X(p) (access((p), X_OK) == 0)
#endif

#if defined(YAZA_CORE_WITH_OPENSSL)
#  include <openssl/bio.h>
#  include <openssl/bn.h>
#  include <openssl/core_names.h>
#  include <openssl/ecdsa.h>
#  include <openssl/evp.h>
#  include <openssl/param_build.h>
#  include <openssl/pem.h>
#endif

typedef struct YazaCoreBuf {
    char *data;
    size_t len;
    size_t cap;
} YazaCoreBuf;

struct YazaCoreDbV1 {
    char *bin_path;
    char *db_dir;
    char *db_name;
    char last_error[1024];
};

typedef YazaArenaScopeV1 *(*yaza_scope_enter_fn)(uint64_t);
typedef int32_t (*yaza_scope_leave_fn)(YazaArenaScopeV1 *);
typedef int32_t (*yaza_request_export_fn)(const YazaModuleInputV1 *, int64_t, YazaModuleResultV1 *);
typedef int64_t (*yaza_number_export_0)(void);
typedef int64_t (*yaza_number_export_1)(int64_t);
typedef int64_t (*yaza_number_export_2)(int64_t, int64_t);
typedef int64_t (*yaza_number_export_3)(int64_t, int64_t, int64_t);
typedef int64_t (*yaza_number_export_4)(int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_number_export_5)(int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_number_export_6)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);

struct YazaCoreModuleV1 {
    void *dl;
    yaza_scope_enter_fn scope_enter;
    yaza_scope_leave_fn scope_leave;
    char last_error[1024];
};

static void yaza_core_zeroize(void *ptr, size_t len) {
    if (!ptr || len == 0) return;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    for (size_t i = 0; i < len; i++) p[i] = 0;
}

static int yaza_core_buf_reserve(YazaCoreBuf *b, size_t extra) {
    if (!b) return 0;
    if (extra > SIZE_MAX - b->len - 1U) return 0;
    size_t needed = b->len + extra + 1U;
    if (needed <= b->cap) return 1;
    size_t next_cap = b->cap ? b->cap : 128U;
    while (next_cap < needed) {
        if (next_cap > SIZE_MAX / 2U) {
            next_cap = needed;
            break;
        }
        next_cap *= 2U;
    }
    char *grown = (char *)realloc(b->data, next_cap);
    if (!grown) return 0;
    b->data = grown;
    b->cap = next_cap;
    return 1;
}

static int yaza_core_buf_append(YazaCoreBuf *b, const void *src, size_t n) {
    if (!yaza_core_buf_reserve(b, n)) return 0;
    if (n > 0 && src) memcpy(b->data + b->len, src, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 1;
}

static int yaza_core_buf_append_ch(YazaCoreBuf *b, char c) {
    return yaza_core_buf_append(b, &c, 1U);
}

static void yaza_core_hex_encode(const uint8_t *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2U] = hex[(in[i] >> 4) & 0x0FU];
        out[i * 2U + 1U] = hex[in[i] & 0x0FU];
    }
    out[len * 2U] = '\0';
}

static int yaza_core_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int yaza_core_csprng(uint8_t *out, size_t len) {
#if defined(_WIN32)
    return BCryptGenRandom(NULL, out, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return 0;
    size_t got = 0;
    while (got < len) {
        ssize_t r = read(fd, out + got, len - got);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            close(fd);
            return 0;
        }
        got += (size_t)r;
    }
    close(fd);
    return 1;
#endif
}

/* Base64 & Base64url helpers */
static const char B64_STD[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char B64_URL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static int yaza_core_b64_encode(const uint8_t *src, size_t len, int url_safe, int pad, YazaCoreBuf *out) {
    const char *tab = url_safe ? B64_URL : B64_STD;
    size_t est = ((len + 2U) / 3U) * 4U;
    if (!yaza_core_buf_reserve(out, est)) return 0;
    for (size_t i = 0; i < len; i += 3U) {
        uint32_t b0 = src[i];
        uint32_t b1 = (i + 1U < len) ? src[i + 1U] : 0U;
        uint32_t b2 = (i + 2U < len) ? src[i + 2U] : 0U;
        uint32_t trip = (b0 << 16) | (b1 << 8) | b2;
        if (!yaza_core_buf_append_ch(out, tab[(trip >> 18) & 0x3FU])) return 0;
        if (!yaza_core_buf_append_ch(out, tab[(trip >> 12) & 0x3FU])) return 0;
        if (i + 1U < len) {
            if (!yaza_core_buf_append_ch(out, tab[(trip >> 6) & 0x3FU])) return 0;
        } else if (pad) {
            if (!yaza_core_buf_append_ch(out, '=')) return 0;
        }
        if (i + 2U < len) {
            if (!yaza_core_buf_append_ch(out, tab[trip & 0x3FU])) return 0;
        } else if (pad) {
            if (!yaza_core_buf_append_ch(out, '=')) return 0;
        }
    }
    return 1;
}

static int yaza_core_b64_val(unsigned char c, int url_safe) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return (c - 'a') + 26;
    if (c >= '0' && c <= '9') return (c - '0') + 52;
    if (url_safe) {
        if (c == '-') return 62;
        if (c == '_') return 63;
    } else {
        if (c == '+') return 62;
        if (c == '/') return 63;
    }
    return -1;
}

static int yaza_core_b64_decode(const char *src, size_t len, int url_safe, YazaCoreBuf *out) {
    if (!src && len > 0) return 0;
    if (url_safe) {
        if (len % 4U == 1U) return 0;
        for (size_t i = 0; i < len; i++) {
            if (src[i] == '=' || yaza_core_b64_val((unsigned char)src[i], 1) < 0) return 0;
        }
    } else {
        if (len % 4U != 0U) return 0;
    }
    size_t max_out = (len / 4U) * 3U + 3U;
    if (!yaza_core_buf_reserve(out, max_out)) return 0;
    size_t i = 0;
    while (i < len) {
        size_t rem = len - i;
        if (!url_safe) {
            int pad2 = (src[i + 2U] == '=');
            int pad3 = (src[i + 3U] == '=');
            int v0 = yaza_core_b64_val((unsigned char)src[i], 0);
            int v1 = yaza_core_b64_val((unsigned char)src[i + 1U], 0);
            int v2 = pad2 ? 0 : yaza_core_b64_val((unsigned char)src[i + 2U], 0);
            int v3 = pad3 ? 0 : yaza_core_b64_val((unsigned char)src[i + 3U], 0);
            if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) return 0;
            if (pad2 && !pad3) return 0;
            uint32_t t = ((uint32_t)v0 << 18) | ((uint32_t)v1 << 12) | ((uint32_t)v2 << 6) | (uint32_t)v3;
            yaza_core_buf_append_ch(out, (char)((t >> 16) & 0xFFU));
            if (!pad2) yaza_core_buf_append_ch(out, (char)((t >> 8) & 0xFFU));
            if (!pad3) yaza_core_buf_append_ch(out, (char)(t & 0xFFU));
            i += 4U;
        } else {
            size_t chunk = rem >= 4U ? 4U : rem;
            int v0 = yaza_core_b64_val((unsigned char)src[i], 1);
            int v1 = yaza_core_b64_val((unsigned char)src[i + 1U], 1);
            int v2 = (chunk >= 3U) ? yaza_core_b64_val((unsigned char)src[i + 2U], 1) : 0;
            int v3 = (chunk == 4U) ? yaza_core_b64_val((unsigned char)src[i + 3U], 1) : 0;
            if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) return 0;
            uint32_t t = ((uint32_t)v0 << 18) | ((uint32_t)v1 << 12) | ((uint32_t)v2 << 6) | (uint32_t)v3;
            yaza_core_buf_append_ch(out, (char)((t >> 16) & 0xFFU));
            if (chunk >= 3U) yaza_core_buf_append_ch(out, (char)((t >> 8) & 0xFFU));
            if (chunk == 4U) yaza_core_buf_append_ch(out, (char)(t & 0xFFU));
            i += chunk;
        }
    }
    return 1;
}

uint32_t yaza_core_v1_abi_version(void) {
    return YAZA_CORE_V1_ABI_VERSION;
}

const char *yaza_core_v1_version(void) {
    return YAZA_CORE_V1_VERSION;
}

int32_t yaza_core_v1_has_argon2(void) {
#if defined(YAZA_RT_V1_WITH_ARGON2)
    return 1;
#else
    return 0;
#endif
}

int32_t yaza_core_v1_has_asymmetric_jwt(void) {
#if defined(YAZA_CORE_WITH_OPENSSL)
    return 1;
#else
    return 0;
#endif
}

void yaza_core_v1_free(void *ptr) {
    free(ptr);
}

int32_t yaza_core_v1_constant_time_eq(const uint8_t *a, size_t a_len,
                                      const uint8_t *b, size_t b_len) {
    if ((a_len > 0 && !a) || (b_len > 0 && !b)) return 0;
    size_t max_len = a_len > b_len ? a_len : b_len;
    volatile uint8_t diff = (uint8_t)(a_len != b_len);
    for (size_t i = 0; i < max_len; i++) {
        uint8_t av = (i < a_len) ? a[i] : 0U;
        uint8_t bv = (i < b_len) ? b[i] : 0U;
        diff |= (uint8_t)(av ^ bv);
    }
    return diff == 0U ? 1 : 0;
}

#define YAZA_CORE_SHM_MAGIC UINT64_C(0x595A53484D524C31)
#define YAZA_CORE_SHM_SHARDS 64U
#define YAZA_CORE_SHM_KEY_MAX 128U
#define YAZA_CORE_SHM_MAX_HANDLES 1024U
#define YAZA_CORE_SHM_HANDLE_BASE INT64_C(0x5953000000000000)

#if !defined(_WIN32)
typedef struct YazaCoreShmEntry {
    uint32_t used;
    uint32_t hash;
    uint32_t key_len;
    int32_t prev;
    int32_t next;
    int32_t reserved;
    double tokens;
    int64_t last_ns;
    char key[YAZA_CORE_SHM_KEY_MAX];
} YazaCoreShmEntry;

typedef struct YazaCoreShmShard {
    pthread_mutex_t lock;
    int32_t count;
    int32_t lru_head;
    int32_t lru_tail;
    int32_t reserved;
} YazaCoreShmShard;

typedef struct YazaCoreShmHeader {
    uint64_t magic;
    uint32_t abi_version;
    _Atomic uint32_t ready_state;
    int64_t capacity;
    int64_t refill_per_sec;
    int32_t slots_per_shard;
    int32_t bucket_count;
    uint64_t total_bytes;
    YazaCoreShmShard shards[YAZA_CORE_SHM_SHARDS];
} YazaCoreShmHeader;

typedef struct YazaCoreShmView {
    YazaCoreShmHeader *hdr;
    size_t mapped_bytes;
    char os_name[32];
} YazaCoreShmView;

static pthread_mutex_t yaza_core_shm_reg_lock = PTHREAD_MUTEX_INITIALIZER;
static _Atomic(YazaCoreShmView *) yaza_core_shm_views[YAZA_CORE_SHM_MAX_HANDLES];

static void yaza_core_shm_format_paths(const char *shm_name, char os_name[32], char tmp_path[64]) {
    uint8_t digest[32];
    yaza_crypto_v1_sha256_raw((const unsigned char *)shm_name, (uint64_t)strlen(shm_name), digest);
    char hex[17];
    yaza_core_hex_encode(digest, 8U, hex);
    snprintf(os_name, 32U, "/yzrl_%s", hex);
    if (tmp_path) snprintf(tmp_path, 64U, "/tmp/yzrl_%s.shm", hex);
}

static int yaza_core_shm_open_fd(int use_file, const char *path, size_t total_bytes, int *out_created, int *out_blocked) {
    *out_created = 0;
    *out_blocked = 0;
    int fd = use_file
        ? open(path, O_RDWR | O_CREAT | O_EXCL, 0600)
        : shm_open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0) {
        *out_created = 1;
        if (ftruncate(fd, (off_t)total_bytes) != 0) {
            close(fd);
            if (use_file) (void)unlink(path); else (void)shm_unlink(path);
            return -1;
        }
        return fd;
    }
    if (errno == EEXIST) {
        fd = use_file ? open(path, O_RDWR, 0600) : shm_open(path, O_RDWR, 0600);
        if (fd < 0) return -1;
        for (int w = 0; w < 200; w++) {
            struct stat st;
            if (fstat(fd, &st) == 0 && (size_t)st.st_size >= sizeof(YazaCoreShmHeader)) break;
            struct timespec sl = {0, 1000000L};
            nanosleep(&sl, NULL);
        }
        return fd;
    }
    if (!use_file && (errno == EPERM || errno == EACCES || errno == ENOSYS || errno == ENOENT)) {
        *out_blocked = 1;
    }
    return -1;
}

static int64_t yaza_core_shm_monotonic_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return -1;
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static int32_t *yaza_core_shm_shard_buckets(YazaCoreShmHeader *hdr, uint32_t shard_idx) {
    size_t buckets_off = sizeof(YazaCoreShmHeader) +
        (size_t)shard_idx * (size_t)hdr->bucket_count * sizeof(int32_t);
    return (int32_t *)((unsigned char *)hdr + buckets_off);
}

static YazaCoreShmEntry *yaza_core_shm_shard_entries(YazaCoreShmHeader *hdr, uint32_t shard_idx) {
    size_t all_buckets = (size_t)YAZA_CORE_SHM_SHARDS * (size_t)hdr->bucket_count * sizeof(int32_t);
    size_t entries_off = sizeof(YazaCoreShmHeader) + all_buckets +
        (size_t)shard_idx * (size_t)hdr->slots_per_shard * sizeof(YazaCoreShmEntry);
    return (YazaCoreShmEntry *)((unsigned char *)hdr + entries_off);
}

static void yaza_core_shm_lru_detach(YazaCoreShmShard *sh, YazaCoreShmEntry *entries, int32_t idx) {
    int32_t p = entries[idx].prev;
    int32_t n = entries[idx].next;
    if (p >= 0) entries[p].next = n;
    else sh->lru_head = n;
    if (n >= 0) entries[n].prev = p;
    else sh->lru_tail = p;
    entries[idx].prev = -1;
    entries[idx].next = -1;
}

static void yaza_core_shm_lru_push_front(YazaCoreShmShard *sh, YazaCoreShmEntry *entries, int32_t idx) {
    entries[idx].prev = -1;
    entries[idx].next = sh->lru_head;
    if (sh->lru_head >= 0) entries[sh->lru_head].prev = idx;
    sh->lru_head = idx;
    if (sh->lru_tail < 0) sh->lru_tail = idx;
}

static void yaza_core_shm_rehash(YazaCoreShmHeader *hdr, uint32_t si) {
    YazaCoreShmShard *sh = &hdr->shards[si];
    int32_t *buckets = yaza_core_shm_shard_buckets(hdr, si);
    YazaCoreShmEntry *entries = yaza_core_shm_shard_entries(hdr, si);
    for (int32_t i = 0; i < hdr->bucket_count; i++) buckets[i] = -1;
    uint32_t mask = (uint32_t)(hdr->bucket_count - 1);
    for (int32_t idx = 0; idx < sh->count; idx++) {
        if (!entries[idx].used) continue;
        uint32_t pos = entries[idx].hash & mask;
        while (buckets[pos] >= 0) pos = (pos + 1U) & mask;
        buckets[pos] = idx;
    }
}

static YazaCoreShmView *yaza_core_shm_lookup(int64_t handle) {
    if (handle < YAZA_CORE_SHM_HANDLE_BASE ||
        handle >= YAZA_CORE_SHM_HANDLE_BASE + (int64_t)YAZA_CORE_SHM_MAX_HANDLES) {
        return NULL;
    }
    size_t idx = (size_t)(handle - YAZA_CORE_SHM_HANDLE_BASE);
    return atomic_load_explicit(&yaza_core_shm_views[idx], memory_order_acquire);
}
#endif

int64_t yaza_core_v1_limiter_create(int64_t capacity, int64_t refill_per_sec, int64_t max_keys) {
    return yaza_rt_v1_rate_limit_create(capacity, refill_per_sec, max_keys);
}

int64_t yaza_core_v1_limiter_create_shared(const char *shm_name,
                                            int64_t capacity,
                                            int64_t refill_per_sec,
                                            int64_t max_keys) {
    if (!shm_name || shm_name[0] == '\0' || capacity < 1 || capacity > 1000000000LL ||
        refill_per_sec < 1 || refill_per_sec > 1000000000LL ||
        max_keys < 64 || max_keys > 1048576LL) {
        return 0;
    }
#if defined(_WIN32)
    (void)shm_name;
    return yaza_rt_v1_rate_limit_create(capacity, refill_per_sec, max_keys);
#else
    int32_t per_shard = (int32_t)((max_keys + (int64_t)YAZA_CORE_SHM_SHARDS - 1LL) / (int64_t)YAZA_CORE_SHM_SHARDS);
    if (per_shard < 4) per_shard = 4;
    int32_t bcount = 16;
    while (bcount < per_shard * 2) bcount *= 2;

    size_t total_bytes = sizeof(YazaCoreShmHeader) +
        (size_t)YAZA_CORE_SHM_SHARDS * (size_t)bcount * sizeof(int32_t) +
        (size_t)YAZA_CORE_SHM_SHARDS * (size_t)per_shard * sizeof(YazaCoreShmEntry);

    char os_name[32];
    char tmp_path[64];
    yaza_core_shm_format_paths(shm_name, os_name, tmp_path);

    int created = 0;
    int blocked = 0;
    int used_file = 0;
    int fd = yaza_core_shm_open_fd(0, os_name, total_bytes, &created, &blocked);
    if (fd < 0 && blocked) {
        used_file = 1;
        fd = yaza_core_shm_open_fd(1, tmp_path, total_bytes, &created, &blocked);
    }
    if (fd < 0) return 0;

    struct stat st;
    if (fstat(fd, &st) != 0 || (size_t)st.st_size < total_bytes) {
        close(fd);
        if (created) {
            if (used_file) (void)unlink(tmp_path); else (void)shm_unlink(os_name);
        }
        return 0;
    }

    void *mapped = mmap(NULL, total_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (mapped == MAP_FAILED) {
        if (created) {
            if (used_file) (void)unlink(tmp_path); else (void)shm_unlink(os_name);
        }
        return 0;
    }

    YazaCoreShmHeader *hdr = (YazaCoreShmHeader *)mapped;
    if (created) {
        memset(hdr, 0, sizeof(YazaCoreShmHeader));
        hdr->magic = YAZA_CORE_SHM_MAGIC;
        hdr->abi_version = 1U;
        hdr->capacity = capacity;
        hdr->refill_per_sec = refill_per_sec;
        hdr->slots_per_shard = per_shard;
        hdr->bucket_count = bcount;
        hdr->total_bytes = (uint64_t)total_bytes;

        pthread_mutexattr_t mattr;
        if (pthread_mutexattr_init(&mattr) != 0 ||
            pthread_mutexattr_setpshared(&mattr, PTHREAD_PROCESS_SHARED) != 0) {
            munmap(mapped, total_bytes);
            if (used_file) (void)unlink(tmp_path); else (void)shm_unlink(os_name);
            return 0;
        }
        for (uint32_t s = 0; s < YAZA_CORE_SHM_SHARDS; s++) {
            YazaCoreShmShard *sh = &hdr->shards[s];
            sh->count = 0;
            sh->lru_head = -1;
            sh->lru_tail = -1;
            if (pthread_mutex_init(&sh->lock, &mattr) != 0) {
                pthread_mutexattr_destroy(&mattr);
                munmap(mapped, total_bytes);
                if (used_file) (void)unlink(tmp_path); else (void)shm_unlink(os_name);
                return 0;
            }
            int32_t *buckets = yaza_core_shm_shard_buckets(hdr, s);
            for (int32_t b = 0; b < bcount; b++) buckets[b] = -1;
            YazaCoreShmEntry *entries = yaza_core_shm_shard_entries(hdr, s);
            memset(entries, 0, (size_t)per_shard * sizeof(YazaCoreShmEntry));
        }
        pthread_mutexattr_destroy(&mattr);
        atomic_store_explicit(&hdr->ready_state, 2U, memory_order_release);
    } else {
        int ready = 0;
        for (int w = 0; w < 2000; w++) {
            if (atomic_load_explicit(&hdr->ready_state, memory_order_acquire) == 2U) {
                ready = 1;
                break;
            }
            struct timespec sl = {0, 100000L};
            nanosleep(&sl, NULL);
        }
        if (!ready || hdr->magic != YAZA_CORE_SHM_MAGIC || hdr->abi_version != 1U ||
            hdr->capacity != capacity || hdr->refill_per_sec != refill_per_sec ||
            hdr->slots_per_shard != per_shard || hdr->bucket_count != bcount) {
            munmap(mapped, total_bytes);
            return 0;
        }
    }

    YazaCoreShmView *view = (YazaCoreShmView *)calloc(1, sizeof(YazaCoreShmView));
    if (!view) {
        munmap(mapped, total_bytes);
        return 0;
    }
    view->hdr = hdr;
    view->mapped_bytes = total_bytes;
    memcpy(view->os_name, os_name, sizeof(view->os_name));

    int64_t handle = 0;
    pthread_mutex_lock(&yaza_core_shm_reg_lock);
    for (size_t i = 0; i < YAZA_CORE_SHM_MAX_HANDLES; i++) {
        if (atomic_load_explicit(&yaza_core_shm_views[i], memory_order_relaxed) == NULL) {
            atomic_store_explicit(&yaza_core_shm_views[i], view, memory_order_release);
            handle = YAZA_CORE_SHM_HANDLE_BASE + (int64_t)i;
            break;
        }
    }
    pthread_mutex_unlock(&yaza_core_shm_reg_lock);
    if (handle == 0) {
        munmap(mapped, total_bytes);
        free(view);
        return 0;
    }
    return handle;
#endif
}

int32_t yaza_core_v1_limiter_unlink_shared(const char *shm_name) {
    if (!shm_name || shm_name[0] == '\0') return YAZA_CORE_ERR_INVALID_ARG;
#if defined(_WIN32)
    return YAZA_CORE_OK;
#else
    char os_name[32];
    char tmp_path[64];
    yaza_core_shm_format_paths(shm_name, os_name, tmp_path);
    (void)shm_unlink(os_name);
    (void)unlink(tmp_path);
    return YAZA_CORE_OK;
#endif
}

int32_t yaza_core_v1_limiter_allow(int64_t handle, const char *key, size_t key_len,
                                    int64_t cost, YazaCoreRateLimitDecisionV1 *out_decision) {
    if (!out_decision) return YAZA_CORE_ERR_INVALID_ARG;
    out_decision->allowed = 0;
    out_decision->status = YAZA_CORE_ERR_INVALID_ARG;
    out_decision->remaining = 0;
    out_decision->retry_after_ms = 0;
    if (handle <= 0 || !key || key_len == 0 || cost < 1) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
#if !defined(_WIN32)
    YazaCoreShmView *view = yaza_core_shm_lookup(handle);
    if (view != NULL) {
        YazaCoreShmHeader *hdr = view->hdr;
        if (key_len > YAZA_CORE_SHM_KEY_MAX) return YAZA_CORE_ERR_INVALID_ARG;
        if (cost > hdr->capacity) {
            out_decision->status = YAZA_CORE_ERR_RATE_LIMITED;
            out_decision->retry_after_ms = 60000;
            return YAZA_CORE_ERR_RATE_LIMITED;
        }
        uint32_t h = 2166136261U;
        for (size_t i = 0; i < key_len; i++) {
            h ^= (unsigned char)key[i];
            h *= 16777619U;
        }
        uint32_t si = (h ^ (h >> 16)) & (YAZA_CORE_SHM_SHARDS - 1U);
        int64_t now_ns = yaza_core_shm_monotonic_ns();
        if (now_ns <= 0) return YAZA_CORE_ERR_INVALID_ARG;

        YazaCoreShmShard *sh = &hdr->shards[si];
        int32_t *buckets = yaza_core_shm_shard_buckets(hdr, si);
        YazaCoreShmEntry *entries = yaza_core_shm_shard_entries(hdr, si);

        pthread_mutex_lock(&sh->lock);
        uint32_t mask = (uint32_t)(hdr->bucket_count - 1);
        uint32_t pos = h & mask;
        int32_t idx = -1;
        while (buckets[pos] >= 0) {
            int32_t cand = buckets[pos];
            YazaCoreShmEntry *ce = &entries[cand];
            if (ce->used && ce->hash == h && ce->key_len == (uint32_t)key_len &&
                memcmp(ce->key, key, key_len) == 0) {
                idx = cand;
                break;
            }
            pos = (pos + 1U) & mask;
        }
        if (idx < 0) {
            if (sh->count < hdr->slots_per_shard) {
                idx = sh->count++;
            } else {
                idx = sh->lru_tail;
                yaza_core_shm_lru_detach(sh, entries, idx);
                entries[idx].used = 0;
            }
            YazaCoreShmEntry *ne = &entries[idx];
            ne->used = 1U;
            ne->hash = h;
            ne->key_len = (uint32_t)key_len;
            memcpy(ne->key, key, key_len);
            ne->tokens = (double)hdr->capacity;
            ne->last_ns = now_ns;
            ne->prev = -1;
            ne->next = -1;
            yaza_core_shm_rehash(hdr, si);
        } else {
            yaza_core_shm_lru_detach(sh, entries, idx);
            YazaCoreShmEntry *e = &entries[idx];
            if (now_ns > e->last_ns) {
                double elapsed_s = (double)(now_ns - e->last_ns) / 1000000000.0;
                e->tokens += elapsed_s * (double)hdr->refill_per_sec;
                if (e->tokens > (double)hdr->capacity) e->tokens = (double)hdr->capacity;
                e->last_ns = now_ns;
            }
        }
        yaza_core_shm_lru_push_front(sh, entries, idx);
        YazaCoreShmEntry *target = &entries[idx];
        int32_t ret = YAZA_CORE_OK;
        if (target->tokens >= (double)cost) {
            target->tokens -= (double)cost;
            out_decision->allowed = 1;
            out_decision->status = YAZA_CORE_OK;
            out_decision->remaining = (int64_t)target->tokens;
            out_decision->retry_after_ms = 0;
        } else {
            double deficit = (double)cost - target->tokens;
            double wait_ms_d = (deficit * 1000.0) / (double)hdr->refill_per_sec;
            int64_t wait_ms = (wait_ms_d >= 86400000.0) ? 86400000LL : (int64_t)wait_ms_d;
            if ((double)wait_ms < wait_ms_d && wait_ms < 86400000LL) wait_ms++;
            if (wait_ms < 1) wait_ms = 1;
            out_decision->allowed = 0;
            out_decision->status = YAZA_CORE_ERR_RATE_LIMITED;
            out_decision->remaining = 0;
            out_decision->retry_after_ms = wait_ms;
            ret = YAZA_CORE_ERR_RATE_LIMITED;
        }
        pthread_mutex_unlock(&sh->lock);
        return ret;
    }
#endif
    YazaTextV1 t = {(const unsigned char *)key, (uint64_t)key_len};
    int64_t raw = yaza_rt_v1_rate_limit_allow(handle, &t, cost);
    if (raw >= 0) {
        out_decision->allowed = 1;
        out_decision->status = YAZA_CORE_OK;
        out_decision->remaining = raw;
        out_decision->retry_after_ms = 0;
        return YAZA_CORE_OK;
    }
    if (raw == -1) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    out_decision->allowed = 0;
    out_decision->status = YAZA_CORE_ERR_RATE_LIMITED;
    out_decision->remaining = 0;
    out_decision->retry_after_ms = -raw;
    return YAZA_CORE_ERR_RATE_LIMITED;
}

int32_t yaza_core_v1_limiter_destroy(int64_t handle) {
#if !defined(_WIN32)
    if (handle >= YAZA_CORE_SHM_HANDLE_BASE &&
        handle < YAZA_CORE_SHM_HANDLE_BASE + (int64_t)YAZA_CORE_SHM_MAX_HANDLES) {
        size_t idx = (size_t)(handle - YAZA_CORE_SHM_HANDLE_BASE);
        pthread_mutex_lock(&yaza_core_shm_reg_lock);
        YazaCoreShmView *view = atomic_exchange_explicit(&yaza_core_shm_views[idx], NULL, memory_order_acq_rel);
        pthread_mutex_unlock(&yaza_core_shm_reg_lock);
        if (!view) return YAZA_CORE_ERR_INVALID_ARG;
        munmap(view->hdr, view->mapped_bytes);
        free(view);
        return YAZA_CORE_OK;
    }
#endif
    return yaza_rt_v1_rate_limit_destroy(handle) ? YAZA_CORE_OK : YAZA_CORE_ERR_INVALID_ARG;
}

int32_t yaza_core_v1_sha256_hex(const uint8_t *data, size_t len, char out_hex[65]) {
    if (!out_hex || (len > 0 && !data)) return YAZA_CORE_ERR_INVALID_ARG;
    uint8_t digest[32];
    yaza_crypto_v1_sha256_raw(data, (uint64_t)len, digest);
    yaza_core_hex_encode(digest, 32U, out_hex);
    yaza_core_zeroize(digest, sizeof(digest));
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_hmac_sha256_hex(const uint8_t *key, size_t key_len,
                                     const uint8_t *msg, size_t msg_len, char out_hex[65]) {
    if (!out_hex || (key_len > 0 && !key) || (msg_len > 0 && !msg)) return YAZA_CORE_ERR_INVALID_ARG;
    uint8_t digest[32];
    yaza_crypto_v1_hmac_sha256_raw(key, (uint64_t)key_len, msg, (uint64_t)msg_len, digest);
    yaza_core_hex_encode(digest, 32U, out_hex);
    yaza_core_zeroize(digest, sizeof(digest));
    return YAZA_CORE_OK;
}

/* Lightweight flat-object JSON parser for JWT header ("alg", "crit") and claims ("exp", "nbf") */
static const char *yaza_core_json_skip_ws(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *yaza_core_json_scan_string(const char *p, const char *end) {
    if (p >= end || *p != '"') return NULL;
    p++;
    while (p < end) {
        if (*p == '\\') {
            p += 2;
            if (p > end) return NULL;
            continue;
        }
        if (*p == '"') return p + 1;
        if ((unsigned char)*p < 0x20U) return NULL;
        p++;
    }
    return NULL;
}

static const char *yaza_core_json_skip_value(const char *p, const char *end, int depth) {
    if (depth > 32) return NULL;
    p = yaza_core_json_skip_ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return yaza_core_json_scan_string(p, end);
    if (*p == '{' || *p == '[') {
        char open_ch = *p;
        char close_ch = (open_ch == '{') ? '}' : ']';
        p++;
        p = yaza_core_json_skip_ws(p, end);
        if (p < end && *p == close_ch) return p + 1;
        while (p < end) {
            if (open_ch == '{') {
                p = yaza_core_json_skip_ws(p, end);
                p = yaza_core_json_scan_string(p, end);
                if (!p) return NULL;
                p = yaza_core_json_skip_ws(p, end);
                if (p >= end || *p != ':') return NULL;
                p++;
            }
            p = yaza_core_json_skip_value(p, end, depth + 1);
            if (!p) return NULL;
            p = yaza_core_json_skip_ws(p, end);
            if (p >= end) return NULL;
            if (*p == ',') {
                p++;
                continue;
            }
            if (*p == close_ch) return p + 1;
            return NULL;
        }
        return NULL;
    }
    if (end - p >= 4 && memcmp(p, "true", 4) == 0) return p + 4;
    if (end - p >= 5 && memcmp(p, "false", 5) == 0) return p + 5;
    if (end - p >= 4 && memcmp(p, "null", 4) == 0) return p + 4;
    if (*p == '-' || (*p >= '0' && *p <= '9')) {
        if (*p == '-') p++;
        if (p >= end || !isdigit((unsigned char)*p)) return NULL;
        while (p < end && isdigit((unsigned char)*p)) p++;
        if (p < end && *p == '.') {
            p++;
            if (p >= end || !isdigit((unsigned char)*p)) return NULL;
            while (p < end && isdigit((unsigned char)*p)) p++;
        }
        if (p < end && (*p == 'e' || *p == 'E')) {
            p++;
            if (p < end && (*p == '+' || *p == '-')) p++;
            if (p >= end || !isdigit((unsigned char)*p)) return NULL;
            while (p < end && isdigit((unsigned char)*p)) p++;
        }
        return p;
    }
    return NULL;
}

typedef struct YazaCoreJwtInspection {
    int valid_object;
    int alg_is_hs256;
    int has_crit;
    int has_exp;
    double exp_val;
    int has_nbf;
    double nbf_val;
    int has_iat;
    double iat_val;
    int invalid_time_type;
} YazaCoreJwtInspection;

static void yaza_core_inspect_json_object(const char *json, size_t len, YazaCoreJwtInspection *out) {
    memset(out, 0, sizeof(*out));
    const char *p = json;
    const char *end = json + len;
    p = yaza_core_json_skip_ws(p, end);
    if (p >= end || *p != '{') return;
    p++;
    p = yaza_core_json_skip_ws(p, end);
    if (p < end && *p == '}') {
        p = yaza_core_json_skip_ws(p + 1, end);
        if (p == end) out->valid_object = 1;
        return;
    }
    while (p < end) {
        p = yaza_core_json_skip_ws(p, end);
        const char *k_start = p;
        const char *k_end = yaza_core_json_scan_string(p, end);
        if (!k_end) return;
        size_t klen = (size_t)(k_end - k_start - 2);
        const char *kdata = k_start + 1;
        p = yaza_core_json_skip_ws(k_end, end);
        if (p >= end || *p != ':') return;
        p = yaza_core_json_skip_ws(p + 1, end);
        const char *v_start = p;
        const char *v_end = yaza_core_json_skip_value(p, end, 1);
        if (!v_end) return;
        size_t vlen = (size_t)(v_end - v_start);

        if (klen == 3 && memcmp(kdata, "alg", 3) == 0) {
            out->alg_is_hs256 = (vlen == 7 && memcmp(v_start, "\"HS256\"", 7) == 0);
        } else if (klen == 4 && memcmp(kdata, "crit", 4) == 0) {
            out->has_crit = 1;
        } else if ((klen == 3 && memcmp(kdata, "exp", 3) == 0) ||
                   (klen == 3 && memcmp(kdata, "nbf", 3) == 0) ||
                   (klen == 3 && memcmp(kdata, "iat", 3) == 0)) {
            if (vlen == 0 || vlen > 32U) {
                out->invalid_time_type = 1;
                return;
            }
            char num_buf[40];
            memcpy(num_buf, v_start, vlen);
            num_buf[vlen] = '\0';
            char *parse_end = NULL;
            errno = 0;
            double dval = strtod(num_buf, &parse_end);
            if (errno != 0 || parse_end != num_buf + vlen || !isfinite(dval) ||
                dval < -9.0e15 || dval > 9.0e15) {
                out->invalid_time_type = 1;
                return;
            }
            if (memcmp(kdata, "exp", 3) == 0) {
                out->has_exp = 1;
                out->exp_val = dval;
            } else if (memcmp(kdata, "nbf", 3) == 0) {
                out->has_nbf = 1;
                out->nbf_val = dval;
            } else {
                out->has_iat = 1;
                out->iat_val = dval;
            }
        }
        p = yaza_core_json_skip_ws(v_end, end);
        if (p >= end) return;
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '}') {
            p = yaza_core_json_skip_ws(p + 1, end);
            if (p == end) out->valid_object = 1;
            return;
        }
        return;
    }
}

int32_t yaza_core_v1_jwt_sign_hs256(const char *claims_json, size_t claims_len,
                                    const uint8_t *secret, size_t secret_len,
                                    char **out_token, size_t *out_token_len) {
    if (!claims_json || claims_len == 0 || !secret || secret_len == 0 || !out_token || !out_token_len) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_token = NULL;
    *out_token_len = 0;
    YazaCoreJwtInspection chk;
    yaza_core_inspect_json_object(claims_json, claims_len, &chk);
    if (!chk.valid_object || chk.invalid_time_type) return YAZA_CORE_ERR_INVALID_ARG;

    static const char hdr[] = "{\"alg\":\"HS256\",\"typ\":\"JWT\"}";
    YazaCoreBuf tok = {0};
    if (!yaza_core_b64_encode((const uint8_t *)hdr, sizeof(hdr) - 1U, 1, 0, &tok) ||
        !yaza_core_buf_append_ch(&tok, '.') ||
        !yaza_core_b64_encode((const uint8_t *)claims_json, claims_len, 1, 0, &tok)) {
        free(tok.data);
        return YAZA_CORE_ERR_OOM;
    }

    uint8_t sig[32];
    yaza_crypto_v1_hmac_sha256_raw(secret, (uint64_t)secret_len,
                                   (const uint8_t *)tok.data, (uint64_t)tok.len, sig);
    if (!yaza_core_buf_append_ch(&tok, '.') ||
        !yaza_core_b64_encode(sig, 32U, 1, 0, &tok)) {
        yaza_core_zeroize(sig, sizeof(sig));
        free(tok.data);
        return YAZA_CORE_ERR_OOM;
    }
    yaza_core_zeroize(sig, sizeof(sig));
    *out_token = tok.data;
    *out_token_len = tok.len;
    return YAZA_CORE_OK;
}

static int32_t yaza_core_decode_and_check_jwt_payload(const char *pay_b64, size_t pay_len,
                                                      int64_t now_epoch_sec, int64_t clock_skew_sec,
                                                      char **out_claims_json, size_t *out_claims_len) {
    YazaCoreBuf pay_dec = {0};
    if (!yaza_core_b64_decode(pay_b64, pay_len, 1, &pay_dec)) {
        free(pay_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }

    YazaCoreJwtInspection pay_info;
    yaza_core_inspect_json_object(pay_dec.data, pay_dec.len, &pay_info);
    if (!pay_info.valid_object || pay_info.invalid_time_type) {
        free(pay_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }
    double now_d = (double)now_epoch_sec;
    double skew_d = (double)clock_skew_sec;
    if (pay_info.has_exp && now_d > pay_info.exp_val + skew_d) {
        free(pay_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }
    if (pay_info.has_nbf && now_d + skew_d < pay_info.nbf_val) {
        free(pay_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }
    if (pay_info.has_iat && pay_info.iat_val > now_d + skew_d) {
        free(pay_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }
    *out_claims_json = pay_dec.data;
    *out_claims_len = pay_dec.len;
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_jwt_verify_hs256(const char *token, size_t token_len,
                                      const uint8_t *secret, size_t secret_len,
                                      int64_t now_epoch_sec, int64_t clock_skew_sec,
                                      char **out_claims_json, size_t *out_claims_len) {
    if (!token || token_len == 0 || !secret || secret_len == 0 || !out_claims_json || !out_claims_len) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_claims_json = NULL;
    *out_claims_len = 0;
    if (clock_skew_sec < 0) clock_skew_sec = 0;
    if (now_epoch_sec <= 0) now_epoch_sec = (int64_t)time(NULL);

    const char *dot1 = (const char *)memchr(token, '.', token_len);
    if (!dot1) return YAZA_CORE_ERR_SECURITY;
    size_t hdr_len = (size_t)(dot1 - token);
    const char *rest = dot1 + 1;
    size_t rest_len = token_len - hdr_len - 1U;
    const char *dot2 = (const char *)memchr(rest, '.', rest_len);
    if (!dot2) return YAZA_CORE_ERR_SECURITY;
    size_t pay_len = (size_t)(dot2 - rest);
    const char *sig_b64 = dot2 + 1;
    size_t sig_b64_len = rest_len - pay_len - 1U;
    if (hdr_len == 0 || pay_len == 0 || sig_b64_len == 0 ||
        memchr(sig_b64, '.', sig_b64_len) != NULL) {
        return YAZA_CORE_ERR_SECURITY;
    }

    YazaCoreBuf hdr_dec = {0};
    YazaCoreBuf sig_dec = {0};
    if (!yaza_core_b64_decode(token, hdr_len, 1, &hdr_dec) ||
        !yaza_core_b64_decode(sig_b64, sig_b64_len, 1, &sig_dec) ||
        sig_dec.len != 32U) {
        free(hdr_dec.data); free(sig_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }

    YazaCoreJwtInspection hdr_info;
    yaza_core_inspect_json_object(hdr_dec.data, hdr_dec.len, &hdr_info);
    free(hdr_dec.data);
    if (!hdr_info.valid_object || !hdr_info.alg_is_hs256 || hdr_info.has_crit) {
        free(sig_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }

    size_t signing_input_len = (size_t)(dot2 - token);
    uint8_t expected[32];
    yaza_crypto_v1_hmac_sha256_raw(secret, (uint64_t)secret_len,
                                   (const uint8_t *)token, (uint64_t)signing_input_len, expected);
    int sig_ok = yaza_core_v1_constant_time_eq((const uint8_t *)sig_dec.data, sig_dec.len, expected, 32U);
    yaza_core_zeroize(expected, sizeof(expected));
    free(sig_dec.data);
    if (!sig_ok) return YAZA_CORE_ERR_SECURITY;

    return yaza_core_decode_and_check_jwt_payload(
        rest, pay_len, now_epoch_sec, clock_skew_sec, out_claims_json, out_claims_len);
}

#if defined(YAZA_CORE_WITH_OPENSSL)
static int yaza_core_header_alg_equals(const char *hdr_json, size_t len, const char *expected_alg) {
    const char *p = hdr_json;
    const char *end = hdr_json + len;
    p = yaza_core_json_skip_ws(p, end);
    if (p >= end || *p != '{') return 0;
    p++;
    p = yaza_core_json_skip_ws(p, end);
    if (p >= end || *p == '}') return 0;
    int matched = 0;
    size_t exp_len = strlen(expected_alg);
    while (p < end) {
        p = yaza_core_json_skip_ws(p, end);
        const char *ks = p;
        const char *ke = yaza_core_json_scan_string(p, end);
        if (!ke) return 0;
        size_t klen = (size_t)(ke - ks - 2);
        const char *kdata = ks + 1;
        p = yaza_core_json_skip_ws(ke, end);
        if (p >= end || *p != ':') return 0;
        p = yaza_core_json_skip_ws(p + 1, end);
        const char *vs = p;
        const char *ve = yaza_core_json_skip_value(p, end, 1);
        if (!ve) return 0;
        size_t vlen = (size_t)(ve - vs);
        if (klen == 4 && memcmp(kdata, "crit", 4) == 0) return 0;
        if (klen == 3 && memcmp(kdata, "alg", 3) == 0) {
            matched = (vlen == exp_len + 2U && vs[0] == '"' && vs[vlen - 1U] == '"' &&
                       memcmp(vs + 1, expected_alg, exp_len) == 0);
        }
        p = yaza_core_json_skip_ws(ve, end);
        if (p >= end) return 0;
        if (*p == ',') { p++; continue; }
        if (*p == '}') return yaza_core_json_skip_ws(p + 1, end) == end && matched;
        return 0;
    }
    return 0;
}

static int yaza_core_jwk_extract_fields(const char *jwk, size_t len,
                                        char *kty, size_t kty_cap,
                                        char *crv, size_t crv_cap,
                                        YazaCoreBuf *n_dec, YazaCoreBuf *e_dec,
                                        YazaCoreBuf *x_dec, YazaCoreBuf *y_dec) {
    const char *p = jwk;
    const char *end = jwk + len;
    p = yaza_core_json_skip_ws(p, end);
    if (p >= end || *p != '{') return 0;
    p++;
    while (p < end) {
        p = yaza_core_json_skip_ws(p, end);
        const char *ks = p;
        const char *ke = yaza_core_json_scan_string(p, end);
        if (!ke) return 0;
        size_t klen = (size_t)(ke - ks - 2);
        const char *kdata = ks + 1;
        p = yaza_core_json_skip_ws(ke, end);
        if (p >= end || *p != ':') return 0;
        p = yaza_core_json_skip_ws(p + 1, end);
        const char *vs = p;
        const char *ve = yaza_core_json_skip_value(p, end, 1);
        if (!ve) return 0;
        if (*vs == '"' && ve >= vs + 2) {
            const char *sv = vs + 1;
            size_t sl = (size_t)(ve - vs - 2);
            if (klen == 3 && memcmp(kdata, "kty", 3) == 0 && sl < kty_cap) {
                memcpy(kty, sv, sl); kty[sl] = '\0';
            } else if (klen == 3 && memcmp(kdata, "crv", 3) == 0 && sl < crv_cap) {
                memcpy(crv, sv, sl); crv[sl] = '\0';
            } else if (klen == 1 && kdata[0] == 'n') {
                n_dec->len = 0; if (!yaza_core_b64_decode(sv, sl, 1, n_dec)) return 0;
            } else if (klen == 1 && kdata[0] == 'e') {
                e_dec->len = 0; if (!yaza_core_b64_decode(sv, sl, 1, e_dec)) return 0;
            } else if (klen == 1 && kdata[0] == 'x') {
                x_dec->len = 0; if (!yaza_core_b64_decode(sv, sl, 1, x_dec)) return 0;
            } else if (klen == 1 && kdata[0] == 'y') {
                y_dec->len = 0; if (!yaza_core_b64_decode(sv, sl, 1, y_dec)) return 0;
            }
        }
        p = yaza_core_json_skip_ws(ve, end);
        if (p >= end) return 0;
        if (*p == ',') { p++; continue; }
        if (*p == '}') return yaza_core_json_skip_ws(p + 1, end) == end;
        return 0;
    }
    return 0;
}

static EVP_PKEY *yaza_core_load_pubkey_pem_or_jwk(const char *key, size_t key_len) {
    const char *p = yaza_core_json_skip_ws(key, key + key_len);
    if (p < key + key_len && *p == '{') {
        char kty[16] = {0}, crv[16] = {0};
        YazaCoreBuf n_dec = {0}, e_dec = {0}, x_dec = {0}, y_dec = {0};
        EVP_PKEY *pkey = NULL;
        if (!yaza_core_jwk_extract_fields(key, key_len, kty, sizeof(kty), crv, sizeof(crv),
                                          &n_dec, &e_dec, &x_dec, &y_dec)) {
            free(n_dec.data); free(e_dec.data); free(x_dec.data); free(y_dec.data);
            return NULL;
        }
        if (strcmp(kty, "RSA") == 0 && n_dec.len > 0 && e_dec.len > 0) {
            BIGNUM *bn_n = BN_bin2bn((const unsigned char *)n_dec.data, (int)n_dec.len, NULL);
            BIGNUM *bn_e = BN_bin2bn((const unsigned char *)e_dec.data, (int)e_dec.len, NULL);
            OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
            OSSL_PARAM *params = NULL;
            EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, "RSA", NULL);
            if (bn_n && bn_e && bld && ctx &&
                OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, bn_n) &&
                OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, bn_e) &&
                (params = OSSL_PARAM_BLD_to_param(bld)) != NULL &&
                EVP_PKEY_fromdata_init(ctx) > 0) {
                (void)EVP_PKEY_fromdata(ctx, &pkey, EVP_PKEY_PUBLIC_KEY, params);
            }
            OSSL_PARAM_free(params); OSSL_PARAM_BLD_free(bld);
            EVP_PKEY_CTX_free(ctx); BN_free(bn_n); BN_free(bn_e);
        } else if (strcmp(kty, "EC") == 0 && strcmp(crv, "P-256") == 0 &&
                   x_dec.len == 32U && y_dec.len == 32U) {
            uint8_t pt[65];
            pt[0] = 0x04U;
            memcpy(pt + 1U, x_dec.data, 32U);
            memcpy(pt + 33U, y_dec.data, 32U);
            OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
            OSSL_PARAM *params = NULL;
            EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL);
            if (bld && ctx &&
                OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0) &&
                OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, pt, sizeof(pt)) &&
                (params = OSSL_PARAM_BLD_to_param(bld)) != NULL &&
                EVP_PKEY_fromdata_init(ctx) > 0) {
                (void)EVP_PKEY_fromdata(ctx, &pkey, EVP_PKEY_PUBLIC_KEY, params);
            }
            OSSL_PARAM_free(params); OSSL_PARAM_BLD_free(bld); EVP_PKEY_CTX_free(ctx);
        } else if (strcmp(kty, "OKP") == 0 && strcmp(crv, "Ed25519") == 0 && x_dec.len == 32U) {
            pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, (const unsigned char *)x_dec.data, 32U);
        }
        free(n_dec.data); free(e_dec.data); free(x_dec.data); free(y_dec.data);
        return pkey;
    }

    if (key_len > (size_t)INT32_MAX) return NULL;
    BIO *bio = BIO_new_mem_buf(key, (int)key_len);
    if (!bio) return NULL;
    EVP_PKEY *pkey = PEM_read_bio_PUBKEY(bio, NULL, NULL, NULL);
    BIO_free(bio);
    return pkey;
}
#endif

int32_t yaza_core_v1_jwt_verify_asymmetric(const char *token, size_t token_len,
                                           const char *key_pem_or_jwk, size_t key_len,
                                           const char *expected_alg,
                                           int64_t now_epoch_sec, int64_t clock_skew_sec,
                                           char **out_claims_json, size_t *out_claims_len) {
    if (!token || token_len == 0 || !key_pem_or_jwk || key_len == 0 ||
        !expected_alg || !out_claims_json || !out_claims_len) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_claims_json = NULL;
    *out_claims_len = 0;
#if !defined(YAZA_CORE_WITH_OPENSSL)
    (void)now_epoch_sec; (void)clock_skew_sec;
    return YAZA_CORE_ERR_SECURITY;
#else
    if (strcmp(expected_alg, "RS256") != 0 &&
        strcmp(expected_alg, "ES256") != 0 &&
        strcmp(expected_alg, "EdDSA") != 0) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    if (clock_skew_sec < 0) clock_skew_sec = 0;
    if (now_epoch_sec <= 0) now_epoch_sec = (int64_t)time(NULL);

    const char *dot1 = (const char *)memchr(token, '.', token_len);
    if (!dot1) return YAZA_CORE_ERR_SECURITY;
    size_t hdr_len = (size_t)(dot1 - token);
    const char *rest = dot1 + 1;
    size_t rest_len = token_len - hdr_len - 1U;
    const char *dot2 = (const char *)memchr(rest, '.', rest_len);
    if (!dot2) return YAZA_CORE_ERR_SECURITY;
    size_t pay_len = (size_t)(dot2 - rest);
    const char *sig_b64 = dot2 + 1;
    size_t sig_b64_len = rest_len - pay_len - 1U;
    if (hdr_len == 0 || pay_len == 0 || sig_b64_len == 0 ||
        memchr(sig_b64, '.', sig_b64_len) != NULL) {
        return YAZA_CORE_ERR_SECURITY;
    }

    YazaCoreBuf hdr_dec = {0};
    YazaCoreBuf sig_dec = {0};
    if (!yaza_core_b64_decode(token, hdr_len, 1, &hdr_dec) ||
        !yaza_core_b64_decode(sig_b64, sig_b64_len, 1, &sig_dec)) {
        free(hdr_dec.data); free(sig_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }
    int hdr_ok = yaza_core_header_alg_equals(hdr_dec.data, hdr_dec.len, expected_alg);
    free(hdr_dec.data);
    if (!hdr_ok) {
        free(sig_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }

    EVP_PKEY *pkey = yaza_core_load_pubkey_pem_or_jwk(key_pem_or_jwk, key_len);
    if (!pkey) {
        free(sig_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }

    int sig_ok = 0;
    size_t signing_input_len = (size_t)(dot2 - token);
    EVP_MD_CTX *mctx = EVP_MD_CTX_new();
    if (mctx) {
        if (strcmp(expected_alg, "RS256") == 0 && EVP_PKEY_is_a(pkey, "RSA")) {
            if (EVP_DigestVerifyInit(mctx, NULL, EVP_sha256(), NULL, pkey) == 1) {
                sig_ok = (EVP_DigestVerify(mctx, (const unsigned char *)sig_dec.data, sig_dec.len,
                                           (const unsigned char *)token, signing_input_len) == 1);
            }
        } else if (strcmp(expected_alg, "ES256") == 0 && EVP_PKEY_is_a(pkey, "EC") && sig_dec.len == 64U) {
            ECDSA_SIG *ecsig = ECDSA_SIG_new();
            BIGNUM *r = BN_bin2bn((const unsigned char *)sig_dec.data, 32, NULL);
            BIGNUM *s = BN_bin2bn((const unsigned char *)sig_dec.data + 32, 32, NULL);
            unsigned char *der = NULL;
            if (ecsig && r && s && ECDSA_SIG_set0(ecsig, r, s) == 1) {
                int der_len = i2d_ECDSA_SIG(ecsig, &der);
                if (der_len > 0 && der != NULL &&
                    EVP_DigestVerifyInit(mctx, NULL, EVP_sha256(), NULL, pkey) == 1) {
                    sig_ok = (EVP_DigestVerify(mctx, der, (size_t)der_len,
                                               (const unsigned char *)token, signing_input_len) == 1);
                }
                OPENSSL_free(der);
                ECDSA_SIG_free(ecsig);
            } else {
                BN_free(r); BN_free(s); ECDSA_SIG_free(ecsig);
            }
        } else if (strcmp(expected_alg, "EdDSA") == 0 && EVP_PKEY_is_a(pkey, "ED25519") && sig_dec.len == 64U) {
            if (EVP_DigestVerifyInit(mctx, NULL, NULL, NULL, pkey) == 1) {
                sig_ok = (EVP_DigestVerify(mctx, (const unsigned char *)sig_dec.data, sig_dec.len,
                                           (const unsigned char *)token, signing_input_len) == 1);
            }
        }
        EVP_MD_CTX_free(mctx);
    }
    EVP_PKEY_free(pkey);
    free(sig_dec.data);
    if (!sig_ok) return YAZA_CORE_ERR_SECURITY;

    return yaza_core_decode_and_check_jwt_payload(
        rest, pay_len, now_epoch_sec, clock_skew_sec, out_claims_json, out_claims_len);
#endif
}

int32_t yaza_core_v1_webhook_sign_v1(int64_t timestamp_sec, const uint8_t *payload,
                                     size_t payload_len, const uint8_t *secret,
                                     size_t secret_len, char **out_header,
                                     size_t *out_header_len) {
    if (!secret || secret_len == 0 || !out_header || !out_header_len || (payload_len > 0 && !payload)) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_header = NULL;
    *out_header_len = 0;
    if (timestamp_sec <= 0) timestamp_sec = (int64_t)time(NULL);

    char ts_buf[32];
    int ts_len = snprintf(ts_buf, sizeof(ts_buf), "%lld.", (long long)timestamp_sec);
    if (ts_len <= 0) return YAZA_CORE_ERR_INVALID_ARG;

    YazaCoreBuf signed_msg = {0};
    if (!yaza_core_buf_append(&signed_msg, ts_buf, (size_t)ts_len) ||
        !yaza_core_buf_append(&signed_msg, payload, payload_len)) {
        free(signed_msg.data);
        return YAZA_CORE_ERR_OOM;
    }

    uint8_t digest[32];
    char hex[65];
    yaza_crypto_v1_hmac_sha256_raw(secret, (uint64_t)secret_len,
                                   (const uint8_t *)signed_msg.data, (uint64_t)signed_msg.len, digest);
    yaza_core_zeroize(signed_msg.data, signed_msg.len);
    free(signed_msg.data);
    yaza_core_hex_encode(digest, 32U, hex);
    yaza_core_zeroize(digest, sizeof(digest));

    char *hdr = (char *)malloc(128U);
    if (!hdr) return YAZA_CORE_ERR_OOM;
    int n = snprintf(hdr, 128U, "t=%lld,v1=%s", (long long)timestamp_sec, hex);
    if (n <= 0 || n >= 128) {
        free(hdr);
        return YAZA_CORE_ERR_OOM;
    }
    *out_header = hdr;
    *out_header_len = (size_t)n;
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_webhook_verify_v1(const char *header, size_t header_len,
                                       const uint8_t *payload, size_t payload_len,
                                       const uint8_t *secret, size_t secret_len,
                                       int64_t now_epoch_sec, int64_t tolerance_sec) {
    if (!header || header_len == 0 || !secret || secret_len == 0 || (payload_len > 0 && !payload)) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    if (now_epoch_sec <= 0) now_epoch_sec = (int64_t)time(NULL);
    if (tolerance_sec < 0) tolerance_sec = 0;

    int have_ts = 0;
    int64_t ts_val = 0;
    const char *v1_list[8];
    int v1_count = 0;

    size_t pos = 0;
    while (pos < header_len) {
        while (pos < header_len && (header[pos] == ' ' || header[pos] == ',')) pos++;
        if (pos >= header_len) break;
        const char *comma = (const char *)memchr(header + pos, ',', header_len - pos);
        size_t part_len = comma ? (size_t)(comma - (header + pos)) : (header_len - pos);
        const char *part = header + pos;
        pos += part_len + (comma ? 1U : 0U);
        while (part_len > 0 && part[part_len - 1U] == ' ') part_len--;

        if (part_len > 2U && memcmp(part, "t=", 2) == 0) {
            char tmp[32];
            if (part_len - 2U >= sizeof(tmp)) return YAZA_CORE_ERR_SECURITY;
            memcpy(tmp, part + 2U, part_len - 2U);
            tmp[part_len - 2U] = '\0';
            char *ep = NULL;
            errno = 0;
            long long tv = strtoll(tmp, &ep, 10);
            if (errno != 0 || ep != tmp + (part_len - 2U) || tv <= 0) return YAZA_CORE_ERR_SECURITY;
            have_ts = 1;
            ts_val = (int64_t)tv;
        } else if (part_len == 67U && memcmp(part, "v1=", 3) == 0) {
            if (v1_count < 8) v1_list[v1_count++] = part + 3U;
        }
    }

    if (!have_ts || v1_count == 0) return YAZA_CORE_ERR_SECURITY;
    int64_t diff = now_epoch_sec >= ts_val ? (now_epoch_sec - ts_val) : (ts_val - now_epoch_sec);
    if (diff > tolerance_sec) return YAZA_CORE_ERR_SECURITY;

    char ts_buf[32];
    int ts_len = snprintf(ts_buf, sizeof(ts_buf), "%lld.", (long long)ts_val);
    if (ts_len <= 0) return YAZA_CORE_ERR_SECURITY;

    YazaCoreBuf signed_msg = {0};
    if (!yaza_core_buf_append(&signed_msg, ts_buf, (size_t)ts_len) ||
        !yaza_core_buf_append(&signed_msg, payload, payload_len)) {
        free(signed_msg.data);
        return YAZA_CORE_ERR_OOM;
    }

    uint8_t digest[32];
    char expected_hex[65];
    yaza_crypto_v1_hmac_sha256_raw(secret, (uint64_t)secret_len,
                                   (const uint8_t *)signed_msg.data, (uint64_t)signed_msg.len, digest);
    yaza_core_zeroize(signed_msg.data, signed_msg.len);
    free(signed_msg.data);
    yaza_core_hex_encode(digest, 32U, expected_hex);
    yaza_core_zeroize(digest, sizeof(digest));

    int matched = 0;
    for (int i = 0; i < v1_count; i++) {
        char norm[64];
        for (size_t k = 0; k < 64U; k++) norm[k] = (char)tolower((unsigned char)v1_list[i][k]);
        if (yaza_core_v1_constant_time_eq((const uint8_t *)norm, 64U,
                                          (const uint8_t *)expected_hex, 64U)) {
            matched = 1;
        }
    }
    yaza_core_zeroize(expected_hex, sizeof(expected_hex));
    return matched ? YAZA_CORE_OK : YAZA_CORE_ERR_SECURITY;
}

int32_t yaza_core_v1_password_hash(const char *password, size_t password_len,
                                   char **out_encoded, size_t *out_encoded_len) {
    if (!out_encoded || !out_encoded_len || (password_len > 0 && !password) || password_len > 1024U) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_encoded = NULL;
    *out_encoded_len = 0;
    uint8_t salt[16];
    if (!yaza_core_csprng(salt, sizeof(salt))) return YAZA_CORE_ERR_SECURITY;

#if defined(YAZA_RT_V1_WITH_ARGON2)
    YazaArenaScopeV1 *scope = yaza_rt_v1_scope_enter(1048576ULL);
    if (scope != NULL) {
        YazaTextV1 *encoded_txt = NULL;
        char *err_msg = NULL;
        int ok = yaza_crypto_v1_argon2id_hash((const unsigned char *)password, (uint64_t)password_len,
                                              salt, sizeof(salt), &encoded_txt, &err_msg);
        yaza_core_zeroize(salt, sizeof(salt));
        if (ok && encoded_txt && encoded_txt->data && encoded_txt->length > 0) {
            size_t len = (size_t)encoded_txt->length;
            char *copy = (char *)malloc(len + 1U);
            if (copy) {
                memcpy(copy, encoded_txt->data, len);
                copy[len] = '\0';
                *out_encoded = copy;
                *out_encoded_len = len;
                (void)yaza_rt_v1_scope_leave(scope);
                return YAZA_CORE_OK;
            }
            (void)yaza_rt_v1_scope_leave(scope);
            return YAZA_CORE_ERR_OOM;
        }
        (void)yaza_rt_v1_scope_leave(scope);
        return YAZA_CORE_ERR_SECURITY;
    }
#endif

    uint8_t derived[32];
    char *err_msg = NULL;
    int32_t pb_ok = yaza_crypto_v1_pbkdf2_sha256_raw(
        (const unsigned char *)password, (uint64_t)password_len,
        salt, sizeof(salt), 210000LL, 32LL, derived, &err_msg);
    if (!pb_ok) {
        yaza_core_zeroize(salt, sizeof(salt));
        yaza_core_zeroize(derived, sizeof(derived));
        return YAZA_CORE_ERR_SECURITY;
    }
    YazaCoreBuf out = {0};
    int ok = yaza_core_buf_append(&out, "$pbkdf2-sha256$i=210000$", 24U) &&
             yaza_core_b64_encode(salt, sizeof(salt), 0, 0, &out) &&
             yaza_core_buf_append_ch(&out, '$') &&
             yaza_core_b64_encode(derived, sizeof(derived), 0, 0, &out);
    yaza_core_zeroize(salt, sizeof(salt));
    yaza_core_zeroize(derived, sizeof(derived));
    if (!ok) {
        free(out.data);
        return YAZA_CORE_ERR_OOM;
    }
    *out_encoded = out.data;
    *out_encoded_len = out.len;
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_password_verify(const char *password, size_t password_len,
                                     const char *encoded, size_t encoded_len) {
    if ((password_len > 0 && !password) || password_len > 1024U || !encoded || encoded_len == 0) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    if (encoded_len >= 10U && memcmp(encoded, "$argon2id$", 10U) == 0) {
        YazaTextV1 t = {(const unsigned char *)encoded, (uint64_t)encoded_len};
        return yaza_crypto_v1_argon2id_verify((const unsigned char *)password, (uint64_t)password_len, &t)
            ? YAZA_CORE_OK : YAZA_CORE_ERR_SECURITY;
    }
    static const char prefix[] = "$pbkdf2-sha256$i=210000$";
    size_t plen = sizeof(prefix) - 1U;
    if (encoded_len <= plen || memcmp(encoded, prefix, plen) != 0) {
        return YAZA_CORE_ERR_SECURITY;
    }
    const char *rest = encoded + plen;
    size_t rest_len = encoded_len - plen;
    const char *sep = (const char *)memchr(rest, '$', rest_len);
    if (!sep) return YAZA_CORE_ERR_SECURITY;
    size_t salt_b64_len = (size_t)(sep - rest);
    const char *hash_b64 = sep + 1;
    size_t hash_b64_len = rest_len - salt_b64_len - 1U;

    YazaCoreBuf salt_dec = {0};
    YazaCoreBuf hash_dec = {0};
    /* Pad length on stack to multiple of 4 for strict standard b64 decode */
    char sbuf[128], hbuf[128];
    if (salt_b64_len == 0 || salt_b64_len > 64 || hash_b64_len == 0 || hash_b64_len > 96) {
        return YAZA_CORE_ERR_SECURITY;
    }
    memcpy(sbuf, rest, salt_b64_len);
    size_t slen = salt_b64_len;
    while (slen % 4U != 0U) sbuf[slen++] = '=';
    memcpy(hbuf, hash_b64, hash_b64_len);
    size_t hlen = hash_b64_len;
    while (hlen % 4U != 0U) hbuf[hlen++] = '=';

    if (!yaza_core_b64_decode(sbuf, slen, 0, &salt_dec) ||
        !yaza_core_b64_decode(hbuf, hlen, 0, &hash_dec) ||
        hash_dec.len != 32U) {
        free(salt_dec.data); free(hash_dec.data);
        return YAZA_CORE_ERR_SECURITY;
    }
    uint8_t derived[32];
    char *err_msg = NULL;
    int32_t ok = yaza_crypto_v1_pbkdf2_sha256_raw(
        (const unsigned char *)password, (uint64_t)password_len,
        (const uint8_t *)salt_dec.data, (uint64_t)salt_dec.len, 210000LL, 32LL, derived, &err_msg);
    int match = ok ? yaza_core_v1_constant_time_eq(derived, 32U, (const uint8_t *)hash_dec.data, 32U) : 0;
    yaza_core_zeroize(derived, sizeof(derived));
    free(salt_dec.data); free(hash_dec.data);
    return match ? YAZA_CORE_OK : YAZA_CORE_ERR_SECURITY;
}

int32_t yaza_core_v1_html_escape(const char *input, size_t input_len,
                                 char **out_html, size_t *out_html_len) {
    if (!out_html || !out_html_len || (input_len > 0 && !input)) return YAZA_CORE_ERR_INVALID_ARG;
    *out_html = NULL;
    *out_html_len = 0;
    YazaCoreBuf b = {0};
    if (!yaza_core_buf_reserve(&b, input_len)) return YAZA_CORE_ERR_OOM;
    for (size_t i = 0; i < input_len; i++) {
        char c = input[i];
        int ok = 1;
        switch (c) {
            case '&': ok = yaza_core_buf_append(&b, "&amp;", 5U); break;
            case '<': ok = yaza_core_buf_append(&b, "&lt;", 4U); break;
            case '>': ok = yaza_core_buf_append(&b, "&gt;", 4U); break;
            case '"': ok = yaza_core_buf_append(&b, "&quot;", 6U); break;
            case '\'': ok = yaza_core_buf_append(&b, "&#x27;", 6U); break;
            case '/': ok = yaza_core_buf_append(&b, "&#x2F;", 6U); break;
            default: ok = yaza_core_buf_append_ch(&b, c); break;
        }
        if (!ok) {
            free(b.data);
            return YAZA_CORE_ERR_OOM;
        }
    }
    *out_html = b.data;
    *out_html_len = b.len;
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_canonicalize_path(const char *raw_path, size_t raw_len,
                                       char **out_path, size_t *out_path_len) {
    if (!raw_path || raw_len == 0 || !out_path || !out_path_len) return YAZA_CORE_ERR_INVALID_ARG;
    *out_path = NULL;
    *out_path_len = 0;

    YazaCoreBuf decoded = {0};
    if (!yaza_core_buf_reserve(&decoded, raw_len)) return YAZA_CORE_ERR_OOM;
    for (size_t i = 0; i < raw_len; i++) {
        unsigned char c = (unsigned char)raw_path[i];
        if (c == '\0' || c == '\\') {
            free(decoded.data);
            return YAZA_CORE_ERR_SECURITY;
        }
        if (c == '%') {
            if (i + 2U >= raw_len) {
                free(decoded.data);
                return YAZA_CORE_ERR_SECURITY;
            }
            int hi = yaza_core_hex_nibble(raw_path[i + 1U]);
            int lo = yaza_core_hex_nibble(raw_path[i + 2U]);
            if (hi < 0 || lo < 0) {
                free(decoded.data);
                return YAZA_CORE_ERR_SECURITY;
            }
            unsigned char dc = (unsigned char)((hi << 4) | lo);
            if (dc == '\0' || dc == '\\' || dc == '/') {
                free(decoded.data);
                return YAZA_CORE_ERR_SECURITY;
            }
            if (!yaza_core_buf_append_ch(&decoded, (char)dc)) {
                free(decoded.data);
                return YAZA_CORE_ERR_OOM;
            }
            i += 2U;
        } else {
            if (!yaza_core_buf_append_ch(&decoded, (char)c)) {
                free(decoded.data);
                return YAZA_CORE_ERR_OOM;
            }
        }
    }

    size_t seg_starts[256];
    size_t seg_lens[256];
    size_t depth = 0;
    size_t pos = 0;
    while (pos < decoded.len) {
        while (pos < decoded.len && decoded.data[pos] == '/') pos++;
        if (pos >= decoded.len) break;
        size_t start = pos;
        while (pos < decoded.len && decoded.data[pos] != '/') pos++;
        size_t slen = pos - start;
        if (slen == 1U && decoded.data[start] == '.') {
            continue;
        }
        if (slen == 2U && decoded.data[start] == '.' && decoded.data[start + 1U] == '.') {
            if (depth == 0) {
                free(decoded.data);
                return YAZA_CORE_ERR_SECURITY;
            }
            depth--;
            continue;
        }
        if (depth >= 256U) {
            free(decoded.data);
            return YAZA_CORE_ERR_SECURITY;
        }
        seg_starts[depth] = start;
        seg_lens[depth] = slen;
        depth++;
    }

    YazaCoreBuf norm = {0};
    if (depth == 0) {
        if (!yaza_core_buf_append_ch(&norm, '/')) {
            free(decoded.data);
            return YAZA_CORE_ERR_OOM;
        }
    } else {
        for (size_t i = 0; i < depth; i++) {
            if (!yaza_core_buf_append_ch(&norm, '/') ||
                !yaza_core_buf_append(&norm, decoded.data + seg_starts[i], seg_lens[i])) {
                free(norm.data);
                free(decoded.data);
                return YAZA_CORE_ERR_OOM;
            }
        }
    }
    free(decoded.data);
    *out_path = norm.data;
    *out_path_len = norm.len;
    return YAZA_CORE_OK;
}

static int32_t yaza_core_ipv4_is_reserved(const uint8_t ip4[4]) {
    uint32_t v = ((uint32_t)ip4[0] << 24) | ((uint32_t)ip4[1] << 16) |
                 ((uint32_t)ip4[2] << 8) | (uint32_t)ip4[3];
    if ((v & 0xFF000000U) == 0x00000000U) return 1; /* 0.0.0.0/8 */
    if ((v & 0xFF000000U) == 0x0A000000U) return 1; /* 10.0.0.0/8 RFC 1918 */
    if ((v & 0xFFC00000U) == 0x64400000U) return 1; /* 100.64.0.0/10 CGNAT */
    if ((v & 0xFF000000U) == 0x7F000000U) return 1; /* 127.0.0.0/8 loopback */
    if ((v & 0xFFFF0000U) == 0xA9FE0000U) return 1; /* 169.254.0.0/16 metadata/link-local */
    if ((v & 0xFFF00000U) == 0xAC100000U) return 1; /* 172.16.0.0/12 RFC 1918 */
    if ((v & 0xFFFFFF00U) == 0xC0000000U) return 1; /* 192.0.0.0/24 IETF */
    if ((v & 0xFFFFFF00U) == 0xC0000200U) return 1; /* 192.0.2.0/24 TEST-NET-1 */
    if ((v & 0xFFFF0000U) == 0xC0A80000U) return 1; /* 192.168.0.0/16 RFC 1918 */
    if ((v & 0xFFFE0000U) == 0xC6120000U) return 1; /* 198.18.0.0/15 benchmark */
    if ((v & 0xFFFFFF00U) == 0xC6336400U) return 1; /* 198.51.100.0/24 TEST-NET-2 */
    if ((v & 0xFFFFFF00U) == 0xCB007100U) return 1; /* 203.0.113.0/24 TEST-NET-3 */
    if ((v & 0xE0000000U) == 0xE0000000U) return 1; /* 224.0.0.0/3 multicast/reserved/255.255.255.255 */
    return 0;
}

int32_t yaza_core_v1_ssrf_is_reserved_ip(const char *ip_str, size_t ip_len) {
    if (!ip_str || ip_len == 0 || ip_len > 128U) return YAZA_CORE_ERR_INVALID_ARG;
    char buf[129];
    /* Strip optional surrounding '[' ']' for IPv6 URI literals */
    const char *src = ip_str;
    size_t len = ip_len;
    if (len >= 2U && src[0] == '[' && src[len - 1U] == ']') {
        src++;
        len -= 2U;
    }
    /* Reject zone IDs like fe80::1%eth0 cleanly as reserved or unparseable */
    if (memchr(src, '%', len) != NULL) return 1;
    memcpy(buf, src, len);
    buf[len] = '\0';

    struct in_addr a4;
    if (inet_pton(AF_INET, buf, &a4) == 1) {
        uint8_t bytes[4];
        memcpy(bytes, &a4.s_addr, 4U);
        return yaza_core_ipv4_is_reserved(bytes);
    }

    struct in6_addr a6;
    if (inet_pton(AF_INET6, buf, &a6) == 1) {
        const uint8_t *b = a6.s6_addr;
        int all_zero = 1;
        for (size_t i = 0; i < 15U; i++) {
            if (b[i] != 0) { all_zero = 0; break; }
        }
        if (all_zero && (b[15] == 0U || b[15] == 1U)) return 1; /* :: and ::1 */
        if ((b[0] & 0xFEU) == 0xFCU) return 1;                  /* fc00::/7 ULA */
        if (b[0] == 0xFEU && (b[1] & 0xC0U) == 0x80U) return 1; /* fe80::/10 link-local */
        if (b[0] == 0xFFU) return 1;                            /* ff00::/8 multicast */
        /* IPv4-mapped ::ffff:0:0/96 or IPv4-compatible ::/96 */
        int mapped = 1;
        for (size_t i = 0; i < 10U; i++) {
            if (b[i] != 0) { mapped = 0; break; }
        }
        if (mapped && ((b[10] == 0xFFU && b[11] == 0xFFU) || (b[10] == 0U && b[11] == 0U))) {
            return yaza_core_ipv4_is_reserved(b + 12);
        }
        /* 64:ff9b::/96 NAT64 well-known prefix -> check embedded IPv4 */
        if (b[0] == 0x00U && b[1] == 0x64U && b[2] == 0xFFU && b[3] == 0x9BU) {
            int zeros = 1;
            for (size_t i = 4; i < 12U; i++) {
                if (b[i] != 0) { zeros = 0; break; }
            }
            if (zeros) return yaza_core_ipv4_is_reserved(b + 12);
        }
        return 0;
    }
    return YAZA_CORE_ERR_INVALID_ARG;
}

/* YazaBase persistent session wrapper + RFC4180 CSV -> JSON serializer */
static char *yaza_core_resolve_yazabase_bin(const char *hint) {
    const char *env_bin = getenv("YAZA_YAZABASE_BIN");
    const char *candidates[7];
    size_t n = 0;
    if (hint && hint[0] != '\0') candidates[n++] = hint;
    if (env_bin && env_bin[0] != '\0') candidates[n++] = env_bin;
    candidates[n++] = "./build/yazabase-cli";
    candidates[n++] = "./build/yazabase";
    candidates[n++] = "yazabase-cli";
    candidates[n++] = "yazabase";
    candidates[n++] = "/usr/local/bin/yazabase";

    for (size_t i = 0; i < n; i++) {
        const char *c = candidates[i];
        if (strchr(c, '/') != NULL || strchr(c, '\\') != NULL) {
            if (YAZA_CORE_ACCESS_X(c)) return strdup(c);
        } else {
            return strdup(c);
        }
    }
    return strdup("yazabase-cli");
}

static int yaza_core_json_append_escaped(YazaCoreBuf *out, const char *s, size_t len) {
    if (!yaza_core_buf_append_ch(out, '"')) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"') { if (!yaza_core_buf_append(out, "\\\"", 2U)) return 0; }
        else if (c == '\\') { if (!yaza_core_buf_append(out, "\\\\", 2U)) return 0; }
        else if (c == '\b') { if (!yaza_core_buf_append(out, "\\b", 2U)) return 0; }
        else if (c == '\f') { if (!yaza_core_buf_append(out, "\\f", 2U)) return 0; }
        else if (c == '\n') { if (!yaza_core_buf_append(out, "\\n", 2U)) return 0; }
        else if (c == '\r') { if (!yaza_core_buf_append(out, "\\r", 2U)) return 0; }
        else if (c == '\t') { if (!yaza_core_buf_append(out, "\\t", 2U)) return 0; }
        else if (c < 0x20U) {
            char esc[7];
            snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c);
            if (!yaza_core_buf_append(out, esc, 6U)) return 0;
        } else {
            if (!yaza_core_buf_append_ch(out, (char)c)) return 0;
        }
    }
    return yaza_core_buf_append_ch(out, '"');
}

typedef struct YazaCoreCsvCols {
    size_t *offsets;
    size_t *lengths;
    int *quoted;
    size_t count;
    size_t cap;
} YazaCoreCsvCols;

static void yaza_core_csv_cols_free(YazaCoreCsvCols *cols) {
    if (!cols) return;
    free(cols->offsets);
    free(cols->lengths);
    free(cols->quoted);
    memset(cols, 0, sizeof(*cols));
}

static int yaza_core_csv_cols_push(YazaCoreCsvCols *cols, size_t off, size_t len, int q) {
    if (cols->count == cols->cap) {
        size_t next_cap = cols->cap ? cols->cap * 2U : 32U;
        if (next_cap > 65536U) return 0;
        size_t *no = (size_t *)realloc(cols->offsets, next_cap * sizeof(size_t));
        if (!no) return 0;
        cols->offsets = no;
        size_t *nl = (size_t *)realloc(cols->lengths, next_cap * sizeof(size_t));
        if (!nl) return 0;
        cols->lengths = nl;
        int *nq = (int *)realloc(cols->quoted, next_cap * sizeof(int));
        if (!nq) return 0;
        cols->quoted = nq;
        cols->cap = next_cap;
    }
    cols->offsets[cols->count] = off;
    cols->lengths[cols->count] = len;
    cols->quoted[cols->count] = q;
    cols->count++;
    return 1;
}

static int yaza_core_parse_csv_line(const char *line, size_t len,
                                    YazaCoreBuf *fields_flat, YazaCoreCsvCols *cols) {
    cols->count = 0;
    size_t i = 0;
    while (i <= len) {
        size_t off = fields_flat->len;
        int quoted = 0;
        if (i < len && line[i] == '"') {
            quoted = 1;
            i++;
            while (i < len) {
                if (line[i] == '"') {
                    if (i + 1U < len && line[i + 1U] == '"') {
                        if (!yaza_core_buf_append_ch(fields_flat, '"')) return 0;
                        i += 2U;
                    } else {
                        i++;
                        break;
                    }
                } else {
                    if (!yaza_core_buf_append_ch(fields_flat, line[i])) return 0;
                    i++;
                }
            }
            if (i < len && line[i] == ',') {
                if (!yaza_core_csv_cols_push(cols, off, fields_flat->len - off, quoted)) return 0;
                i++;
                if (i == len) {
                    if (!yaza_core_csv_cols_push(cols, fields_flat->len, 0, 0)) return 0;
                    break;
                }
                continue;
            }
            if (!yaza_core_csv_cols_push(cols, off, fields_flat->len - off, quoted)) return 0;
            break;
        } else {
            while (i < len && line[i] != ',') {
                if (!yaza_core_buf_append_ch(fields_flat, line[i])) return 0;
                i++;
            }
            if (i < len && line[i] == ',') {
                if (!yaza_core_csv_cols_push(cols, off, fields_flat->len - off, quoted)) return 0;
                i++;
                if (i == len) {
                    if (!yaza_core_csv_cols_push(cols, fields_flat->len, 0, 0)) return 0;
                    break;
                }
                continue;
            }
            if (!yaza_core_csv_cols_push(cols, off, fields_flat->len - off, quoted)) return 0;
            break;
        }
    }
    return 1;
}

static int yaza_core_is_valid_json_int(const char *s, size_t len) {
    if (len == 0) return 0;
    size_t i = 0;
    if (s[i] == '-') {
        i++;
        if (i == len) return 0;
    }
    if (s[i] == '0' && i + 1U < len) return 0;
    for (; i < len; i++) {
        if (!isdigit((unsigned char)s[i])) return 0;
    }
    return 1;
}

static int yaza_core_is_valid_json_number(const char *s, size_t len) {
    if (len == 0) return 0;
    size_t i = 0;
    if (s[i] == '-') {
        i++;
        if (i == len) return 0;
    }
    if (s[i] == '0') {
        i++;
        if (i < len && isdigit((unsigned char)s[i])) return 0;
    } else if (isdigit((unsigned char)s[i])) {
        while (i < len && isdigit((unsigned char)s[i])) i++;
    } else {
        return 0;
    }
    if (i < len && s[i] == '.') {
        i++;
        if (i == len || !isdigit((unsigned char)s[i])) return 0;
        while (i < len && isdigit((unsigned char)s[i])) i++;
    }
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < len && (s[i] == '+' || s[i] == '-')) i++;
        if (i == len || !isdigit((unsigned char)s[i])) return 0;
        while (i < len && isdigit((unsigned char)s[i])) i++;
    }
    return i == len;
}

static int yaza_core_json_append_typed_cell(YazaCoreBuf *out, int type_id, const char *val, size_t vlen) {
    if (type_id == 1) {
        if ((vlen == 4U && (memcmp(val, "TRUE", 4U) == 0 || memcmp(val, "true", 4U) == 0)) ||
            (vlen == 1U && val[0] == '1')) {
            return yaza_core_buf_append(out, "true", 4U);
        }
        if ((vlen == 5U && (memcmp(val, "FALSE", 5U) == 0 || memcmp(val, "false", 5U) == 0)) ||
            (vlen == 1U && val[0] == '0')) {
            return yaza_core_buf_append(out, "false", 5U);
        }
    } else if (type_id == 2 || type_id == 3 || type_id == 4) {
        if (yaza_core_is_valid_json_int(val, vlen)) {
            return yaza_core_buf_append(out, val, vlen);
        }
    } else if (type_id == 6) {
        if (yaza_core_is_valid_json_number(val, vlen)) {
            return yaza_core_buf_append(out, val, vlen);
        }
    }
    return yaza_core_json_append_escaped(out, val, vlen);
}

/* Clean line-by-line RFC4180 CSV -> Typed JSON serializer using YazaBase column type_ids */
static int yaza_core_serialize_csv_rows_to_json(const char *csv, size_t csv_len,
                                                const int *col_types, size_t col_type_count,
                                                YazaCoreBuf *json_out) {
    if (!yaza_core_buf_append(json_out, "{\"ok\":true,\"rows\":[", 19U)) return 0;
    const char *p = csv;
    const char *end = csv + csv_len;

    const char *eol = (const char *)memchr(p, '\n', (size_t)(end - p));
    size_t hdr_line_len = eol ? (size_t)(eol - p) : (size_t)(end - p);
    if (hdr_line_len > 0 && p[hdr_line_len - 1U] == '\r') hdr_line_len--;

    YazaCoreBuf hdr_flat = {0};
    YazaCoreCsvCols hdr_cols = {0};
    if (hdr_line_len == 0 || !yaza_core_parse_csv_line(p, hdr_line_len, &hdr_flat, &hdr_cols)) {
        yaza_core_csv_cols_free(&hdr_cols);
        free(hdr_flat.data);
        return yaza_core_buf_append(json_out, "]}", 2U);
    }
    p = eol ? (eol + 1) : end;

    YazaCoreBuf row_flat = {0};
    YazaCoreCsvCols row_cols = {0};
    size_t row_idx = 0;
    while (p < end) {
        const char *line_start = p;
        const char *neol = (const char *)memchr(p, '\n', (size_t)(end - p));
        size_t raw_len = neol ? (size_t)(neol - p) : (size_t)(end - p);
        p = neol ? (neol + 1) : end;
        size_t rlen = raw_len;
        if (rlen > 0 && line_start[rlen - 1U] == '\r') rlen--;
        if (rlen == 0) continue;

        row_flat.len = 0;
        if (row_flat.data) row_flat.data[0] = '\0';
        if (!yaza_core_parse_csv_line(line_start, rlen, &row_flat, &row_cols)) {
            yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
            yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
            return 0;
        }

        if (row_idx > 0 && !yaza_core_buf_append_ch(json_out, ',')) {
            yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
            yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
            return 0;
        }
        if (!yaza_core_buf_append_ch(json_out, '{')) {
            yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
            yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
            return 0;
        }
        for (size_t c = 0; c < hdr_cols.count; c++) {
            if (c > 0 && !yaza_core_buf_append_ch(json_out, ',')) {
                yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
                yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
                return 0;
            }
            if (!yaza_core_json_append_escaped(json_out, hdr_flat.data + hdr_cols.offsets[c], hdr_cols.lengths[c]) ||
                !yaza_core_buf_append_ch(json_out, ':')) {
                yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
                yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
                return 0;
            }
            if (c >= row_cols.count) {
                if (!yaza_core_buf_append(json_out, "null", 4U)) {
                    yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
                    yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
                    return 0;
                }
            } else {
                const char *val = row_flat.data + row_cols.offsets[c];
                size_t vlen = row_cols.lengths[c];
                if (!row_cols.quoted[c] && vlen == 2U && val[0] == '\\' && val[1] == 'N') {
                    if (!yaza_core_buf_append(json_out, "null", 4U)) {
                        yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
                        yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
                        return 0;
                    }
                } else {
                    int tid = (col_types && c < col_type_count) ? col_types[c] : 9;
                    if (!yaza_core_json_append_typed_cell(json_out, tid, val, vlen)) {
                        yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
                        yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
                        return 0;
                    }
                }
            }
        }
        if (!yaza_core_buf_append_ch(json_out, '}')) {
            yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
            yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
            return 0;
        }
        row_idx++;
    }
    yaza_core_csv_cols_free(&row_cols); free(row_flat.data);
    yaza_core_csv_cols_free(&hdr_cols); free(hdr_flat.data);
    return yaza_core_buf_append(json_out, "]}", 2U);
}

YazaCoreDbV1 *yaza_core_v1_db_open(const char *yazabase_bin,
                                    const char *db_dir,
                                    const char *db_name) {
    if (!db_dir || db_dir[0] == '\0' || !db_name || db_name[0] == '\0') return NULL;
    YazaCoreDbV1 *db = (YazaCoreDbV1 *)calloc(1, sizeof(YazaCoreDbV1));
    if (!db) return NULL;
    db->bin_path = yaza_core_resolve_yazabase_bin(yazabase_bin);
    db->db_dir = strdup(db_dir);
    db->db_name = strdup(db_name);
    if (!db->bin_path || !db->db_dir || !db->db_name) {
        free(db->bin_path); free(db->db_dir); free(db->db_name); free(db);
        return NULL;
    }
    (void)YAZA_CORE_MKDIR(db->db_dir);
    return db;
}

const char *yaza_core_v1_db_last_error(const YazaCoreDbV1 *db) {
    return db ? db->last_error : "NULL database handle";
}

int32_t yaza_core_v1_db_query_json(YazaCoreDbV1 *db,
                                    const char *sql, size_t sql_len,
                                    const char *const *typed_params, size_t param_count,
                                    char **out_json, size_t *out_json_len) {
    if (!db || !sql || sql_len == 0 || !out_json || !out_json_len ||
        (param_count > 0 && !typed_params)) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_json = NULL;
    *out_json_len = 0;
    db->last_error[0] = '\0';

    YazaArenaScopeV1 *scope = yaza_rt_v1_scope_enter(8ULL * 1024ULL * 1024ULL);
    if (!scope) return YAZA_CORE_ERR_OOM;

    YazaTextV1 t_bin = {(const unsigned char *)db->bin_path, (uint64_t)strlen(db->bin_path)};
    YazaTextV1 t_dir = {(const unsigned char *)db->db_dir, (uint64_t)strlen(db->db_dir)};
    YazaTextV1 t_name = {(const unsigned char *)db->db_name, (uint64_t)strlen(db->db_name)};
    YazaTextV1 t_sql = {(const unsigned char *)sql, (uint64_t)sql_len};

    void *param_list = yaza_list_v1_create_typed("TextList", sizeof(YazaTextV1 *));
    if (!param_list) {
        (void)yaza_rt_v1_scope_leave(scope);
        return YAZA_CORE_ERR_OOM;
    }
    for (size_t i = 0; i < param_count; i++) {
        const char *ps = typed_params[i] ? typed_params[i] : "";
        YazaTextV1 *pt = yaza_rt_v1_text_from_cstr(ps);
        if (!pt || !yaza_list_v1_try_push_typed(param_list, &pt, "TextList", sizeof(YazaTextV1 *))) {
            (void)yaza_rt_v1_scope_leave(scope);
            return YAZA_CORE_ERR_OOM;
        }
    }

    YazaTextV1 *raw = yaza_rt_v1_yb_session_query_typed(&t_bin, &t_dir, &t_name, &t_sql, param_list);
    if (!raw || !raw->data) {
        snprintf(db->last_error, sizeof(db->last_error), "YazaBase session returned empty response");
        (void)yaza_rt_v1_scope_leave(scope);
        return YAZA_CORE_ERR_DB;
    }

    const char *s = (const char *)raw->data;
    size_t slen = (size_t)raw->length;
    if (slen >= 4U && memcmp(s, "ERR:", 4U) == 0) {
        size_t elen = slen - 4U;
        if (elen >= sizeof(db->last_error)) elen = sizeof(db->last_error) - 1U;
        memcpy(db->last_error, s + 4U, elen);
        db->last_error[elen] = '\0';
        (void)yaza_rt_v1_scope_leave(scope);
        return YAZA_CORE_ERR_DB;
    }
    if (slen >= 8U && memcmp(s, "UNAVAIL:", 8U) == 0) {
        size_t elen = slen - 8U;
        if (elen >= sizeof(db->last_error)) elen = sizeof(db->last_error) - 1U;
        memcpy(db->last_error, s + 8U, elen);
        db->last_error[elen] = '\0';
        (void)yaza_rt_v1_scope_leave(scope);
        return YAZA_CORE_ERR_DB;
    }

    const char *body = NULL;
    size_t body_len = 0;
    int *col_types = NULL;
    size_t col_type_count = 0;

    if (slen >= 4U && memcmp(s, "OKT:", 4U) == 0) {
        const char *meta_start = s + 4U;
        const char *nl = (const char *)memchr(meta_start, '\n', slen - 4U);
        if (nl) {
            size_t meta_len = (size_t)(nl - meta_start);
            size_t cap_types = 16U;
            col_types = (int *)malloc(cap_types * sizeof(int));
            if (col_types) {
                size_t mp = 0;
                while (mp < meta_len) {
                    const char *comma = (const char *)memchr(meta_start + mp, ',', meta_len - mp);
                    size_t tok_len = comma ? (size_t)(comma - (meta_start + mp)) : (meta_len - mp);
                    if (col_type_count == cap_types) {
                        cap_types *= 2U;
                        int *grown = (int *)realloc(col_types, cap_types * sizeof(int));
                        if (!grown) break;
                        col_types = grown;
                    }
                    int tid = 9;
                    if (tok_len > 0 && tok_len < 8U) {
                        char tbuf[8];
                        memcpy(tbuf, meta_start + mp, tok_len);
                        tbuf[tok_len] = '\0';
                        char *endp = NULL;
                        long parsed = strtol(tbuf, &endp, 10);
                        if (endp != tbuf && *endp == '\0' && parsed >= 0 && parsed <= 1000) {
                            tid = (int)parsed;
                        }
                    }
                    col_types[col_type_count++] = tid;
                    mp += tok_len + (comma ? 1U : 0U);
                }
            }
            body = nl + 1;
            body_len = (size_t)((s + slen) - body);
        }
    } else if (slen >= 3U && memcmp(s, "OK:", 3U) == 0) {
        body = s + 3U;
        body_len = slen - 3U;
    }

    if (!body) {
        free(col_types);
        snprintf(db->last_error, sizeof(db->last_error), "Unexpected session response prefix");
        (void)yaza_rt_v1_scope_leave(scope);
        return YAZA_CORE_ERR_DB;
    }

    YazaCoreBuf jbuf = {0};
    int ok = 1;
    if (body_len == 22U && memcmp(body, "Committed transaction\n", 22U) == 0) {
        ok = yaza_core_buf_append(&jbuf, "{\"ok\":true,\"committed\":true,\"rows\":[]}", 38U);
    } else {
        ok = yaza_core_serialize_csv_rows_to_json(body, body_len, col_types, col_type_count, &jbuf);
    }
    free(col_types);
    (void)yaza_rt_v1_scope_leave(scope);

    if (!ok) {
        free(jbuf.data);
        return YAZA_CORE_ERR_OOM;
    }
    *out_json = jbuf.data;
    *out_json_len = jbuf.len;
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_db_close(YazaCoreDbV1 *db) {
    if (!db) return YAZA_CORE_OK;
    YazaTextV1 t_dir = {(const unsigned char *)db->db_dir, (uint64_t)strlen(db->db_dir)};
    YazaTextV1 t_name = {(const unsigned char *)db->db_name, (uint64_t)strlen(db->db_name)};
    (void)yaza_rt_v1_yb_session_close(&t_dir, &t_name);
    free(db->bin_path);
    free(db->db_dir);
    free(db->db_name);
    free(db);
    return YAZA_CORE_OK;
}

/* Dynamic .yz --shared module bridge (POSIX dlopen + Windows LoadLibrary) */
#if defined(_WIN32)
#  define YAZA_DL_OPEN(p) ((void *)LoadLibraryA(p))
#  define YAZA_DL_SYM(h, s) ((void *)GetProcAddress((HMODULE)(h), (s)))
#  define YAZA_DL_CLOSE(h) FreeLibrary((HMODULE)(h))
#else
#  define YAZA_DL_OPEN(p) dlopen((p), RTLD_LAZY | RTLD_LOCAL)
#  define YAZA_DL_SYM(h, s) dlsym((h), (s))
#  define YAZA_DL_CLOSE(h) dlclose(h)
#endif

YazaCoreModuleV1 *yaza_core_v1_module_open(const char *shared_lib_path) {
    if (!shared_lib_path || shared_lib_path[0] == '\0') return NULL;
    void *dl = YAZA_DL_OPEN(shared_lib_path);
    if (!dl) return NULL;
    YazaCoreModuleV1 *mod = (YazaCoreModuleV1 *)calloc(1, sizeof(YazaCoreModuleV1));
    if (!mod) {
        YAZA_DL_CLOSE(dl);
        return NULL;
    }
    mod->dl = dl;
    mod->scope_enter = (yaza_scope_enter_fn)YAZA_DL_SYM(dl, "yaza_rt_v1_scope_enter");
    mod->scope_leave = (yaza_scope_leave_fn)YAZA_DL_SYM(dl, "yaza_rt_v1_scope_leave");
    if (!mod->scope_enter) mod->scope_enter = yaza_rt_v1_scope_enter;
    if (!mod->scope_leave) mod->scope_leave = yaza_rt_v1_scope_leave;
    return mod;
}

const char *yaza_core_v1_module_last_error(const YazaCoreModuleV1 *mod) {
    return mod ? mod->last_error : "NULL module handle";
}

int32_t yaza_core_v1_module_call_request(YazaCoreModuleV1 *mod,
                                         const char *fn_name,
                                         const char *const *inputs,
                                         const size_t *input_lens,
                                         size_t input_count,
                                         char **out_data,
                                         size_t *out_len,
                                         int32_t *out_app_status) {
    if (!mod || !mod->dl || !fn_name || !out_data || !out_len ||
        (input_count > 0 && !inputs) || input_count > 32U) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_data = NULL;
    *out_len = 0;
    if (out_app_status) *out_app_status = 0;
    mod->last_error[0] = '\0';

    char sym[256];
    int n = snprintf(sym, sizeof(sym), "yaza_export_%s_v1", fn_name);
    if (n <= 0 || (size_t)n >= sizeof(sym)) return YAZA_CORE_ERR_INVALID_ARG;

    yaza_request_export_fn fn = (yaza_request_export_fn)YAZA_DL_SYM(mod->dl, sym);
    if (!fn) {
        snprintf(mod->last_error, sizeof(mod->last_error), "Symbol not found: %s", sym);
        return YAZA_CORE_ERR_MODULE;
    }

    YazaModuleInputV1 argv[32];
    for (size_t i = 0; i < input_count; i++) {
        const char *s = inputs[i] ? inputs[i] : "";
        size_t sl = input_lens ? input_lens[i] : strlen(s);
        argv[i].abi_version = 1U;
        argv[i].struct_size = (uint32_t)sizeof(YazaModuleInputV1);
        argv[i].kind = YAZA_MODULE_INPUT_V1_TEXT;
        argv[i].reserved = 0U;
        argv[i].data = (const unsigned char *)s;
        argv[i].length = (uint64_t)sl;
    }
    YazaModuleResultV1 res = {1U, (uint32_t)sizeof(YazaModuleResultV1), 0, 0, NULL, 0};

    YazaArenaScopeV1 *scope = mod->scope_enter(8ULL * 1024ULL * 1024ULL);
    if (!scope) {
        snprintf(mod->last_error, sizeof(mod->last_error), "Could not enter module request arena scope");
        return YAZA_CORE_ERR_OOM;
    }

    int32_t status = fn(input_count > 0 ? argv : (const YazaModuleInputV1 *)&res, (int64_t)input_count, &res);
    if (out_app_status) *out_app_status = res.status;

    if (res.data != NULL && res.length > 0) {
        char *copy = (char *)malloc((size_t)res.length + 1U);
        if (!copy) {
            (void)mod->scope_leave(scope);
            return YAZA_CORE_ERR_OOM;
        }
        memcpy(copy, res.data, (size_t)res.length);
        copy[res.length] = '\0';
        *out_data = copy;
        *out_len = (size_t)res.length;
    } else {
        char *empty = (char *)malloc(1U);
        if (empty) empty[0] = '\0';
        *out_data = empty;
        *out_len = 0;
    }
    (void)mod->scope_leave(scope);

    if (status != 0 || res.status != YAZA_MODULE_RESULT_V1_OK) {
        return YAZA_CORE_ERR_MODULE;
    }
    return YAZA_CORE_OK;
}

int32_t yaza_core_v1_module_call_number(YazaCoreModuleV1 *mod,
                                        const char *fn_name,
                                        const int64_t *args,
                                        size_t arg_count,
                                        int64_t *out_value) {
    if (!mod || !mod->dl || !fn_name || !out_value || (arg_count > 0 && !args) || arg_count > 6U) {
        return YAZA_CORE_ERR_INVALID_ARG;
    }
    *out_value = 0;
    mod->last_error[0] = '\0';
    char sym[256];
    int n = snprintf(sym, sizeof(sym), "yaza_export_%s", fn_name);
    if (n <= 0 || (size_t)n >= sizeof(sym)) return YAZA_CORE_ERR_INVALID_ARG;

    void *raw = YAZA_DL_SYM(mod->dl, sym);
    if (!raw) {
        snprintf(mod->last_error, sizeof(mod->last_error), "Symbol not found: %s", sym);
        return YAZA_CORE_ERR_MODULE;
    }
    switch (arg_count) {
        case 0: *out_value = ((yaza_number_export_0)raw)(); break;
        case 1: *out_value = ((yaza_number_export_1)raw)(args[0]); break;
        case 2: *out_value = ((yaza_number_export_2)raw)(args[0], args[1]); break;
        case 3: *out_value = ((yaza_number_export_3)raw)(args[0], args[1], args[2]); break;
        case 4: *out_value = ((yaza_number_export_4)raw)(args[0], args[1], args[2], args[3]); break;
        case 5: *out_value = ((yaza_number_export_5)raw)(args[0], args[1], args[2], args[3], args[4]); break;
        case 6: *out_value = ((yaza_number_export_6)raw)(args[0], args[1], args[2], args[3], args[4], args[5]); break;
        default: return YAZA_CORE_ERR_INVALID_ARG;
    }
    return YAZA_CORE_OK;
}

void yaza_core_v1_module_close(YazaCoreModuleV1 *mod) {
    if (!mod) return;
    if (mod->dl) YAZA_DL_CLOSE(mod->dl);
    free(mod);
}
