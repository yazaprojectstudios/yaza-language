/*
 * YAZA Dynamic C-FFI Runtime v1 (zero-libffi, zero extra linker flags).
 * Uses dlopen/dlsym (POSIX) or LoadLibraryA/GetProcAddress (Windows) with
 * bounded handle tables, mutex synchronization, and generation checks.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif

#define YAZA_FFI_V1_MAX_LIBS 256
#define YAZA_FFI_V1_MAX_SYMS 1024

typedef struct YazaFfiLibSlotV1 {
    void *handle;
    uint32_t generation;
    int32_t active;
    int32_t is_self;
} YazaFfiLibSlotV1;

typedef struct YazaFfiSymSlotV1 {
    void *addr;
    uint32_t generation;
    int32_t active;
} YazaFfiSymSlotV1;

static pthread_mutex_t yaza_ffi_v1_mutex = PTHREAD_MUTEX_INITIALIZER;
static YazaFfiLibSlotV1 yaza_ffi_v1_libs[YAZA_FFI_V1_MAX_LIBS];
static YazaFfiSymSlotV1 yaza_ffi_v1_syms[YAZA_FFI_V1_MAX_SYMS];

static int64_t yaza_ffi_v1_pack_handle(uint32_t index, uint32_t generation) {
    return ((int64_t)(generation & 0x7fffffffU) << 16) | (int64_t)(index + 1U);
}

static int yaza_ffi_v1_unpack_handle(int64_t packed, uint32_t max_slots, uint32_t *out_index, uint32_t *out_gen) {
    if (packed <= 0) return 0;
    const uint64_t raw = (uint64_t)packed;
    const uint32_t idx_plus_one = (uint32_t)(raw & 0xffffU);
    const uint32_t gen = (uint32_t)(raw >> 16);
    if (idx_plus_one == 0 || idx_plus_one > max_slots || gen == 0) return 0;
    *out_index = idx_plus_one - 1U;
    *out_gen = gen;
    return 1;
}

static char *yaza_ffi_v1_dup_cstr(const YazaTextV1 *text) {
    if (text == NULL || (text->length > 0 && text->data == NULL)) return NULL;
    if (text->length > 65536) return NULL;
    if (text->length > 0 && memchr(text->data, '\0', (size_t)text->length) != NULL) return NULL;
    char *buf = (char *)malloc((size_t)text->length + 1U);
    if (buf == NULL) return NULL;
    if (text->length > 0) memcpy(buf, text->data, (size_t)text->length);
    buf[text->length] = '\0';
    return buf;
}

#if !defined(_WIN32)
static _Thread_local char yaza_ffi_v1_err_buf[512];

static char *yaza_ffi_v1_set_err(const char *msg) {
    snprintf(yaza_ffi_v1_err_buf, sizeof(yaza_ffi_v1_err_buf), "%s", msg != NULL ? msg : "ffi error");
    return yaza_ffi_v1_err_buf;
}
#endif

int32_t yaza_ffi_v1_open(const YazaTextV1 *path, int64_t *out_handle, char **out_error) {
    if (out_handle == NULL || out_error == NULL) return 0;
    *out_handle = 0;
    *out_error = NULL;
    char *cpath = yaza_ffi_v1_dup_cstr(path);
    if (cpath == NULL) {
        *out_error = (char *)"ffi_open: invalid library path (null byte or >64 KiB)";
        return 0;
    }
    void *lib = NULL;
    int32_t is_self = 0;
    if (cpath[0] == '\0') {
        is_self = 1;
#if defined(_WIN32)
        lib = (void *)GetModuleHandleA(NULL);
#else
        lib = dlopen(NULL, RTLD_LAZY | RTLD_LOCAL);
#endif
    } else {
#if defined(_WIN32)
        lib = (void *)LoadLibraryA(cpath);
#else
        lib = dlopen(cpath, RTLD_LAZY | RTLD_LOCAL);
#endif
    }
    if (lib == NULL) {
#if defined(_WIN32)
        *out_error = (char *)"ffi_open: LoadLibraryA failed";
#else
        const char *msg = dlerror();
        *out_error = yaza_ffi_v1_set_err(msg != NULL ? msg : "ffi_open: dlopen failed");
#endif
        free(cpath);
        return 0;
    }
    free(cpath);
    pthread_mutex_lock(&yaza_ffi_v1_mutex);
    int64_t handle = 0;
    for (uint32_t i = 0; i < YAZA_FFI_V1_MAX_LIBS; ++i) {
        if (!yaza_ffi_v1_libs[i].active) {
            uint32_t gen = yaza_ffi_v1_libs[i].generation + 1U;
            if (gen == 0 || gen > 0x7fffffffU) gen = 1U;
            yaza_ffi_v1_libs[i].handle = lib;
            yaza_ffi_v1_libs[i].generation = gen;
            yaza_ffi_v1_libs[i].active = 1;
            yaza_ffi_v1_libs[i].is_self = is_self;
            handle = yaza_ffi_v1_pack_handle(i, gen);
            break;
        }
    }
    pthread_mutex_unlock(&yaza_ffi_v1_mutex);
    if (handle == 0) {
        if (!is_self) {
#if defined(_WIN32)
            (void)FreeLibrary((HMODULE)lib);
#else
            (void)dlclose(lib);
#endif
        }
        *out_error = (char *)"ffi_open: library handle table full (max 256)";
        return 0;
    }
    *out_handle = handle;
    return 1;
}

int32_t yaza_ffi_v1_close(int64_t handle) {
    uint32_t idx = 0, gen = 0;
    if (!yaza_ffi_v1_unpack_handle(handle, YAZA_FFI_V1_MAX_LIBS, &idx, &gen)) return 0;
    void *lib = NULL;
    int32_t is_self = 0;
    pthread_mutex_lock(&yaza_ffi_v1_mutex);
    if (yaza_ffi_v1_libs[idx].active && yaza_ffi_v1_libs[idx].generation == gen) {
        lib = yaza_ffi_v1_libs[idx].handle;
        is_self = yaza_ffi_v1_libs[idx].is_self;
        yaza_ffi_v1_libs[idx].handle = NULL;
        yaza_ffi_v1_libs[idx].active = 0;
        yaza_ffi_v1_libs[idx].is_self = 0;
    }
    pthread_mutex_unlock(&yaza_ffi_v1_mutex);
    if (lib == NULL) return 0;
    if (is_self) return 1;
#if defined(_WIN32)
    return FreeLibrary((HMODULE)lib) ? 1 : 0;
#else
    return dlclose(lib) == 0 ? 1 : 0;
#endif
}

int64_t yaza_ffi_v1_register_c_callback(void *fn_ptr) {
    if (fn_ptr == NULL) return 0;
    int64_t sh = 0;
    pthread_mutex_lock(&yaza_ffi_v1_mutex);
    for (uint32_t i = 0; i < YAZA_FFI_V1_MAX_SYMS; ++i) {
        if (!yaza_ffi_v1_syms[i].active) {
            uint32_t sgen = yaza_ffi_v1_syms[i].generation + 1U;
            if (sgen == 0 || sgen > 0x7fffffffU) sgen = 1U;
            yaza_ffi_v1_syms[i].addr = fn_ptr;
            yaza_ffi_v1_syms[i].generation = sgen;
            yaza_ffi_v1_syms[i].active = 1;
            sh = yaza_ffi_v1_pack_handle(i, sgen);
            break;
        }
    }
    pthread_mutex_unlock(&yaza_ffi_v1_mutex);
    return sh;
}

int32_t yaza_ffi_v1_sym(int64_t lib_handle, const YazaTextV1 *symbol, int64_t *out_sym, char **out_error) {
    if (out_sym == NULL || out_error == NULL) return 0;
    *out_sym = 0;
    *out_error = NULL;
    uint32_t idx = 0, gen = 0;
    if (!yaza_ffi_v1_unpack_handle(lib_handle, YAZA_FFI_V1_MAX_LIBS, &idx, &gen)) {
        *out_error = (char *)"ffi_sym: invalid or closed library handle";
        return 0;
    }
    char *csym = yaza_ffi_v1_dup_cstr(symbol);
    if (csym == NULL) {
        *out_error = (char *)"ffi_sym: invalid symbol name";
        return 0;
    }
    void *lib = NULL;
    pthread_mutex_lock(&yaza_ffi_v1_mutex);
    if (yaza_ffi_v1_libs[idx].active && yaza_ffi_v1_libs[idx].generation == gen) {
        lib = yaza_ffi_v1_libs[idx].handle;
    }
    pthread_mutex_unlock(&yaza_ffi_v1_mutex);
    if (lib == NULL) {
        free(csym);
        *out_error = (char *)"ffi_sym: library handle is closed";
        return 0;
    }
    void *addr = NULL;
#if defined(_WIN32)
    addr = (void *)GetProcAddress((HMODULE)lib, csym);
#else
    dlerror();
    addr = dlsym(lib, csym);
#endif
    free(csym);
    if (addr == NULL) {
#if defined(_WIN32)
        *out_error = (char *)"ffi_sym: symbol not found";
#else
        const char *msg = dlerror();
        *out_error = yaza_ffi_v1_set_err(msg != NULL ? msg : "ffi_sym: symbol not found");
#endif
        return 0;
    }
    pthread_mutex_lock(&yaza_ffi_v1_mutex);
    int64_t sh = 0;
    for (uint32_t i = 0; i < YAZA_FFI_V1_MAX_SYMS; ++i) {
        if (!yaza_ffi_v1_syms[i].active) {
            uint32_t sgen = yaza_ffi_v1_syms[i].generation + 1U;
            if (sgen == 0 || sgen > 0x7fffffffU) sgen = 1U;
            yaza_ffi_v1_syms[i].addr = addr;
            yaza_ffi_v1_syms[i].generation = sgen;
            yaza_ffi_v1_syms[i].active = 1;
            sh = yaza_ffi_v1_pack_handle(i, sgen);
            break;
        }
    }
    pthread_mutex_unlock(&yaza_ffi_v1_mutex);
    if (sh == 0) {
        *out_error = (char *)"ffi_sym: symbol handle table full (max 1024)";
        return 0;
    }
    *out_sym = sh;
    return 1;
}

static void *yaza_ffi_v1_lookup_sym(int64_t sym_handle) {
    uint32_t idx = 0, gen = 0;
    if (!yaza_ffi_v1_unpack_handle(sym_handle, YAZA_FFI_V1_MAX_SYMS, &idx, &gen)) return NULL;
    void *addr = NULL;
    pthread_mutex_lock(&yaza_ffi_v1_mutex);
    if (yaza_ffi_v1_syms[idx].active && yaza_ffi_v1_syms[idx].generation == gen) {
        addr = yaza_ffi_v1_syms[idx].addr;
    }
    pthread_mutex_unlock(&yaza_ffi_v1_mutex);
    return addr;
}

typedef int64_t (*yaza_ffi_fn0_t)(void);
typedef int64_t (*yaza_ffi_fn1_t)(int64_t);
typedef int64_t (*yaza_ffi_fn2_t)(int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn3_t)(int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn4_t)(int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn5_t)(int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn6_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
typedef double (*yaza_ffi_f64_1_t)(double);
typedef double (*yaza_ffi_f64_2_t)(double, double);

int64_t yaza_ffi_v1_call_i64(int64_t sym, int64_t argc,
                             int64_t a0, int64_t a1, int64_t a2,
                             int64_t a3, int64_t a4, int64_t a5) {
    void *addr = yaza_ffi_v1_lookup_sym(sym);
    if (addr == NULL) yaza_rt_v1_fail("ffi_call_i64: invalid symbol handle");
    switch (argc) {
        case 0: { yaza_ffi_fn0_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(); }
        case 1: { yaza_ffi_fn1_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a0); }
        case 2: { yaza_ffi_fn2_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a0, a1); }
        case 3: { yaza_ffi_fn3_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a0, a1, a2); }
        case 4: { yaza_ffi_fn4_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a0, a1, a2, a3); }
        case 5: { yaza_ffi_fn5_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a0, a1, a2, a3, a4); }
        case 6: { yaza_ffi_fn6_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a0, a1, a2, a3, a4, a5); }
        default: yaza_rt_v1_fail("ffi_call_i64: argc must be 0..6"); return 0;
    }
}

double yaza_ffi_v1_call_f64_1(int64_t sym, double a0) {
    void *addr = yaza_ffi_v1_lookup_sym(sym);
    if (addr == NULL) yaza_rt_v1_fail("ffi_call_f64_1: invalid symbol handle");
    yaza_ffi_f64_1_t fn;
    memcpy(&fn, &addr, sizeof(fn));
    return fn(a0);
}

double yaza_ffi_v1_call_f64_2(int64_t sym, double a0, double a1) {
    void *addr = yaza_ffi_v1_lookup_sym(sym);
    if (addr == NULL) yaza_rt_v1_fail("ffi_call_f64_2: invalid symbol handle");
    yaza_ffi_f64_2_t fn;
    memcpy(&fn, &addr, sizeof(fn));
    return fn(a0, a1);
}

int64_t yaza_ffi_v1_bytes_ptr(const unsigned char *data, uint64_t len) {
    if (len == 0 || data == NULL) return 0;
    return (int64_t)(uintptr_t)data;
}

int64_t yaza_ffi_v1_mem_alloc(int64_t size) {
    if (size <= 0 || size > 67108864) yaza_rt_v1_fail("ffi_mem_alloc: size must be 1..67108864");
    void *p = calloc(1, (size_t)size);
    if (p == NULL) yaza_rt_v1_fail("ffi_mem_alloc: out of memory");
    return (int64_t)(uintptr_t)p;
}

void yaza_ffi_v1_mem_free(int64_t ptr) {
    if (ptr == 0) return;
    free((void *)(uintptr_t)ptr);
}

int64_t yaza_ffi_v1_cstr_alloc(const YazaTextV1 *text) {
    char *s = yaza_ffi_v1_dup_cstr(text);
    if (s == NULL) yaza_rt_v1_fail("ffi_cstr_alloc: invalid text");
    return (int64_t)(uintptr_t)s;
}

YazaTextV1 *yaza_ffi_v1_cstr_read(int64_t ptr, int64_t max_len) {
    if (ptr == 0 || max_len <= 0 || max_len > 16777216) return yaza_rt_v1_text_from_cstr("");
    const char *s = (const char *)(uintptr_t)ptr;
    const void *nul = memchr(s, '\0', (size_t)max_len);
    const uint64_t n = nul != NULL ? (uint64_t)((const char *)nul - s) : (uint64_t)max_len;
    YazaTextV1 *out = yaza_text_v1_copy_to_arena(yaza_arena_v1_current(), (const unsigned char *)s, n);
    if (out == NULL) yaza_rt_v1_fail("ffi_cstr_read: arena allocation failed");
    return out;
}

int64_t yaza_ffi_v1_mem_read_i64(int64_t ptr, int64_t offset) {
    if (ptr == 0 || offset < 0) yaza_rt_v1_fail("ffi_mem_read_i64: null pointer or negative offset");
    int64_t v = 0;
    memcpy(&v, (const unsigned char *)(uintptr_t)ptr + (size_t)offset, sizeof(v));
    return v;
}

void yaza_ffi_v1_mem_write_i64(int64_t ptr, int64_t offset, int64_t val) {
    if (ptr == 0 || offset < 0) yaza_rt_v1_fail("ffi_mem_write_i64: null pointer or negative offset");
    memcpy((unsigned char *)(uintptr_t)ptr + (size_t)offset, &val, sizeof(val));
}

void yaza_ffi_v1_mem_read_bytes(int64_t ptr, int64_t len, YazaBytesV1 *out_bytes) {
    if (out_bytes == NULL) yaza_rt_v1_fail("ffi_mem_read_bytes: null output");
    if (ptr == 0 || len <= 0) {
        out_bytes->data = NULL;
        out_bytes->length = 0;
        return;
    }
    if (len > (int64_t)YAZA_RT_V1_BYTES_MAX_BYTES) yaza_rt_v1_fail("ffi_mem_read_bytes: length out of bounds");
    unsigned char *dst = (unsigned char *)yaza_rt_v1_alloc((uint64_t)len);
    memcpy(dst, (const void *)(uintptr_t)ptr, (size_t)len);
    out_bytes->data = dst;
    out_bytes->length = (uint64_t)len;
}

int64_t yaza_ffi_v1_sym_addr(int64_t sym_handle) {
    return (int64_t)(uintptr_t)yaza_ffi_v1_lookup_sym(sym_handle);
}

typedef int64_t (*yaza_ffi_fn7_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn8_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn9_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn10_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn11_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
typedef int64_t (*yaza_ffi_fn12_t)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);

int64_t yaza_ffi_v1_call_ptr_list(int64_t fn_ptr, const void *args_list_ptr) {
    if (fn_ptr == 0 || args_list_ptr == NULL) {
        yaza_rt_v1_fail("ffi_call_ptr_list: null function pointer or args list");
    }
    const YazaListV1 *list = (const YazaListV1 *)args_list_ptr;
    if (list->element_size != sizeof(int64_t) || list->length > 12) {
        yaza_rt_v1_fail("ffi_call_ptr_list: args must be List[Number] with length 0..12");
    }
    if (list->length > 0 && list->items == NULL) {
        yaza_rt_v1_fail("ffi_call_ptr_list: corrupted args list");
    }
    int64_t a[12];
    memset(a, 0, sizeof(a));
    if (list->length > 0) {
        memcpy(a, list->items, (size_t)list->length * sizeof(int64_t));
    }
    void *addr = (void *)(uintptr_t)fn_ptr;
    switch (list->length) {
        case 0:  { yaza_ffi_fn0_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(); }
        case 1:  { yaza_ffi_fn1_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0]); }
        case 2:  { yaza_ffi_fn2_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1]); }
        case 3:  { yaza_ffi_fn3_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2]); }
        case 4:  { yaza_ffi_fn4_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3]); }
        case 5:  { yaza_ffi_fn5_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4]); }
        case 6:  { yaza_ffi_fn6_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5]); }
        case 7:  { yaza_ffi_fn7_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6]); }
        case 8:  { yaza_ffi_fn8_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]); }
        case 9:  { yaza_ffi_fn9_t  fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8]); }
        case 10: { yaza_ffi_fn10_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]); }
        case 11: { yaza_ffi_fn11_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10]); }
        case 12: { yaza_ffi_fn12_t fn; memcpy(&fn, &addr, sizeof(fn)); return fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11]); }
        default: yaza_rt_v1_fail("ffi_call_ptr_list: invalid argc"); return 0;
    }
}

int64_t yaza_ffi_v1_mem_write_bytes(int64_t ptr, int64_t offset, const unsigned char *data, uint64_t len) {
    if (ptr == 0 || offset < 0) yaza_rt_v1_fail("ffi_mem_write_bytes: null pointer or negative offset");
    if (len > YAZA_RT_V1_BYTES_MAX_BYTES) yaza_rt_v1_fail("ffi_mem_write_bytes: length out of bounds");
    if (len > 0 && data != NULL) {
        memcpy((unsigned char *)(uintptr_t)ptr + (size_t)offset, data, (size_t)len);
    }
    return (int64_t)len;
}
