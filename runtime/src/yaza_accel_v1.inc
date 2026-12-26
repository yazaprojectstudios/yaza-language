/*
 * YAZA Hardware Compute Accelerator v1
 * Zero-extra-linker-flag dynamic dispatch supporting:
 *   1. Apple Metal GPU compute shader (yaza_gemm_f32) on macOS
 *   2. Apple Accelerate AMX/BLAS (cblas_dgemm) on macOS
 *   3. NVIDIA CUDA + cuBLAS (cublasDgemm_v2) on Linux/Windows via dlopen/LoadLibraryA
 *   4. Portable C11 64x64 cache-tiled DGEMM fallback on every platform
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t yaza_accel_v1_mutex = PTHREAD_MUTEX_INITIALIZER;
static int yaza_accel_v1_probed = 0;
static char yaza_accel_v1_info_buf[256] = "cpu-tiled-c11";

/* ---------- Portable C11 64x64 Cache-Tiled DGEMM Fallback ---------- */
static void yaza_accel_v1_dgemm_tiled_cpu(
    int64_t m, int64_t k, int64_t n,
    const double *a, const double *b, double *c
) {
    const int64_t tile = 64;
    memset(c, 0, (size_t)m * (size_t)n * sizeof(double));
    for (int64_t ii = 0; ii < m; ii += tile) {
        int64_t i_end = ii + tile;
        if (i_end > m) i_end = m;
        for (int64_t pp = 0; pp < k; pp += tile) {
            int64_t p_end = pp + tile;
            if (p_end > k) p_end = k;
            for (int64_t jj = 0; jj < n; jj += tile) {
                int64_t j_end = jj + tile;
                if (j_end > n) j_end = n;
                for (int64_t i = ii; i < i_end; ++i) {
                    const double *a_row = a + i * k;
                    double *c_row = c + i * n;
                    for (int64_t p = pp; p < p_end; ++p) {
                        double a_ip = a_row[p];
                        if (a_ip == 0.0) continue;
                        const double *b_row = b + p * n;
                        for (int64_t j = jj; j < j_end; ++j) {
                            c_row[j] += a_ip * b_row[j];
                        }
                    }
                }
            }
        }
    }
}

static void yaza_accel_v1_sgemm_tiled_cpu(
    int64_t m, int64_t k, int64_t n,
    const float *a, const float *b, float *c
) {
    const int64_t tile = 64;
    memset(c, 0, (size_t)m * (size_t)n * sizeof(float));
    for (int64_t ii = 0; ii < m; ii += tile) {
        int64_t i_end = ii + tile;
        if (i_end > m) i_end = m;
        for (int64_t pp = 0; pp < k; pp += tile) {
            int64_t p_end = pp + tile;
            if (p_end > k) p_end = k;
            for (int64_t jj = 0; jj < n; jj += tile) {
                int64_t j_end = jj + tile;
                if (j_end > n) j_end = n;
                for (int64_t i = ii; i < i_end; ++i) {
                    const float *a_row = a + i * k;
                    float *c_row = c + i * n;
                    for (int64_t p = pp; p < p_end; ++p) {
                        float a_ip = a_row[p];
                        if (a_ip == 0.0f) continue;
                        const float *b_row = b + p * n;
                        for (int64_t j = jj; j < j_end; ++j) {
                            c_row[j] += a_ip * b_row[j];
                        }
                    }
                }
            }
        }
    }
}

/* ---------- macOS: Apple Accelerate (AMX/BLAS) + Metal GPU ---------- */
#if defined(__APPLE__)
typedef void (*yaza_cblas_dgemm_fn)(
    int order, int trans_a, int trans_b,
    int m, int n, int k,
    double alpha, const double *a, int lda,
    const double *b, int ldb,
    double beta, double *c, int ldc
);
typedef void (*yaza_cblas_sgemm_fn)(
    int order, int trans_a, int trans_b,
    int m, int n, int k,
    float alpha, const float *a, int lda,
    const float *b, int ldb,
    float beta, float *c, int ldc
);
/* CblasRowMajor = 101, CblasNoTrans = 111 */
static yaza_cblas_dgemm_fn yaza_accel_cblas_dgemm = NULL;
static yaza_cblas_sgemm_fn yaza_accel_cblas_sgemm = NULL;

typedef struct {
    size_t width;
    size_t height;
    size_t depth;
} YazaMtlSize;

typedef void *(*yaza_mtl_create_device_fn)(void);
typedef void *(*yaza_objc_get_class_fn)(const char *name);
typedef void *(*yaza_sel_register_fn)(const char *name);
typedef void *(*yaza_pool_push_fn)(void);
typedef void (*yaza_pool_pop_fn)(void *pool);
typedef void *(*yaza_msg_ptr_fn)(void *obj, void *sel);
typedef void *(*yaza_msg_cstr_fn)(void *obj, void *sel, const char *s);
typedef const char *(*yaza_msg_ret_cstr_fn)(void *obj, void *sel);
typedef void *(*yaza_msg_lib_src_fn)(void *obj, void *sel, void *src, void *opts, void **err);
typedef void *(*yaza_msg_fn_name_fn)(void *obj, void *sel, void *name);
typedef void *(*yaza_msg_pso_fn)(void *obj, void *sel, void *fn, void **err);
typedef void *(*yaza_msg_buf_fn)(void *obj, void *sel, const void *ptr, size_t len, unsigned long opts);
typedef void *(*yaza_msg_buf_len_fn)(void *obj, void *sel, size_t len, unsigned long opts);
typedef void (*yaza_msg_set_pso_fn)(void *obj, void *sel, void *pso);
typedef void (*yaza_msg_set_buf_fn)(void *obj, void *sel, void *buf, size_t off, size_t idx);
typedef void (*yaza_msg_set_bytes_fn)(void *obj, void *sel, const void *ptr, size_t len, size_t idx);
typedef void (*yaza_msg_dispatch_fn)(void *obj, void *sel, YazaMtlSize grid, YazaMtlSize group);
typedef void (*yaza_msg_void_fn)(void *obj, void *sel);
typedef void *(*yaza_msg_contents_fn)(void *obj, void *sel);

static int yaza_metal_ready = 0;
static char yaza_metal_device_name[96] = "";
static void *yaza_metal_device = NULL;
static void *yaza_metal_queue = NULL;
static void *yaza_metal_pipeline = NULL;
static yaza_pool_push_fn yaza_objc_pool_push = NULL;
static yaza_pool_pop_fn yaza_objc_pool_pop = NULL;
static yaza_msg_ptr_fn yaza_msg_cmd_buf = NULL;
static yaza_msg_ptr_fn yaza_msg_comp_enc = NULL;
static yaza_msg_buf_fn yaza_msg_new_buf_bytes = NULL;
static yaza_msg_buf_len_fn yaza_msg_new_buf_len = NULL;
static yaza_msg_set_pso_fn yaza_msg_set_pso = NULL;
static yaza_msg_set_buf_fn yaza_msg_set_buf = NULL;
static yaza_msg_set_bytes_fn yaza_msg_set_bytes = NULL;
static yaza_msg_dispatch_fn yaza_msg_dispatch_tg = NULL;
static yaza_msg_void_fn yaza_msg_end_enc = NULL;
static yaza_msg_void_fn yaza_msg_commit = NULL;
static yaza_msg_void_fn yaza_msg_wait = NULL;
static yaza_msg_contents_fn yaza_msg_contents = NULL;
static yaza_msg_void_fn yaza_msg_release = NULL;
static void *yaza_sel_command_buffer = NULL;
static void *yaza_sel_compute_encoder = NULL;
static void *yaza_sel_new_buf_bytes = NULL;
static void *yaza_sel_new_buf_len = NULL;
static void *yaza_sel_set_pso = NULL;
static void *yaza_sel_set_buf = NULL;
static void *yaza_sel_set_bytes = NULL;
static void *yaza_sel_dispatch_tg = NULL;
static void *yaza_sel_end_enc = NULL;
static void *yaza_sel_commit = NULL;
static void *yaza_sel_wait = NULL;
static void *yaza_sel_contents = NULL;
static void *yaza_sel_release = NULL;

static const char *yaza_metal_gemm_msl =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "struct Dims { uint m; uint k; uint n; uint pad; };\n"
    "kernel void yaza_gemm_f32(\n"
    "    device const float* A [[buffer(0)]],\n"
    "    device const float* B [[buffer(1)]],\n"
    "    device float* C [[buffer(2)]],\n"
    "    constant Dims& d [[buffer(3)]],\n"
    "    uint2 gid [[thread_position_in_grid]],\n"
    "    uint2 lid [[thread_position_in_threadgroup]])\n"
    "{\n"
    "    threadgroup float As[16][16];\n"
    "    threadgroup float Bs[16][16];\n"
    "    uint row = gid.y;\n"
    "    uint col = gid.x;\n"
    "    float acc = 0.0f;\n"
    "    uint num_tiles = (d.k + 15u) / 16u;\n"
    "    for (uint t = 0u; t < num_tiles; ++t) {\n"
    "        uint a_col = t * 16u + lid.x;\n"
    "        uint b_row = t * 16u + lid.y;\n"
    "        As[lid.y][lid.x] = (row < d.m && a_col < d.k) ? A[row * d.k + a_col] : 0.0f;\n"
    "        Bs[lid.y][lid.x] = (b_row < d.k && col < d.n) ? B[b_row * d.n + col] : 0.0f;\n"
    "        threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    "        for (uint p = 0u; p < 16u; ++p) {\n"
    "            acc += As[lid.y][p] * Bs[p][lid.x];\n"
    "        }\n"
    "        threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    "    }\n"
    "    if (row < d.m && col < d.n) {\n"
    "        C[row * d.n + col] = acc;\n"
    "    }\n"
    "}\n";

static void yaza_accel_v1_probe_apple(void) {
    /* 1. Probe Apple Accelerate AMX/BLAS */
    void *acc_lib = dlopen("/System/Library/Frameworks/Accelerate.framework/Accelerate", RTLD_LAZY);
    if (acc_lib != NULL) {
        void *sym = dlsym(acc_lib, "cblas_dgemm");
        if (sym != NULL) {
            memcpy(&yaza_accel_cblas_dgemm, &sym, sizeof(yaza_accel_cblas_dgemm));
        }
        void *ssym = dlsym(acc_lib, "cblas_sgemm");
        if (ssym != NULL) {
            memcpy(&yaza_accel_cblas_sgemm, &ssym, sizeof(yaza_accel_cblas_sgemm));
        }
    }

    /* 2. Probe Apple Metal GPU compute */
    void *mtl_lib = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY);
    void *objc_lib = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY);
    if (mtl_lib != NULL && objc_lib != NULL) {
        void *sym_create = dlsym(mtl_lib, "MTLCreateSystemDefaultDevice");
        void *sym_cls = dlsym(objc_lib, "objc_getClass");
        void *sym_sel = dlsym(objc_lib, "sel_registerName");
        void *sym_send = dlsym(objc_lib, "objc_msgSend");
        void *sym_push = dlsym(objc_lib, "objc_autoreleasePoolPush");
        void *sym_pop = dlsym(objc_lib, "objc_autoreleasePoolPop");
        if (sym_create && sym_cls && sym_sel && sym_send && sym_push && sym_pop) {
            yaza_mtl_create_device_fn create_dev = NULL;
            yaza_objc_get_class_fn get_cls = NULL;
            yaza_sel_register_fn reg_sel = NULL;
            yaza_msg_ptr_fn msg_ptr = NULL;
            yaza_msg_cstr_fn msg_cstr = NULL;
            yaza_msg_ret_cstr_fn msg_ret_cstr = NULL;
            yaza_msg_lib_src_fn msg_lib_src = NULL;
            yaza_msg_fn_name_fn msg_fn_name = NULL;
            yaza_msg_pso_fn msg_pso = NULL;

            memcpy(&create_dev, &sym_create, sizeof(create_dev));
            memcpy(&get_cls, &sym_cls, sizeof(get_cls));
            memcpy(&reg_sel, &sym_sel, sizeof(reg_sel));
            memcpy(&yaza_objc_pool_push, &sym_push, sizeof(yaza_objc_pool_push));
            memcpy(&yaza_objc_pool_pop, &sym_pop, sizeof(yaza_objc_pool_pop));
            memcpy(&msg_ptr, &sym_send, sizeof(msg_ptr));
            memcpy(&msg_cstr, &sym_send, sizeof(msg_cstr));
            memcpy(&msg_ret_cstr, &sym_send, sizeof(msg_ret_cstr));
            memcpy(&msg_lib_src, &sym_send, sizeof(msg_lib_src));
            memcpy(&msg_fn_name, &sym_send, sizeof(msg_fn_name));
            memcpy(&msg_pso, &sym_send, sizeof(msg_pso));
            memcpy(&yaza_msg_cmd_buf, &sym_send, sizeof(yaza_msg_cmd_buf));
            memcpy(&yaza_msg_comp_enc, &sym_send, sizeof(yaza_msg_comp_enc));
            memcpy(&yaza_msg_new_buf_bytes, &sym_send, sizeof(yaza_msg_new_buf_bytes));
            memcpy(&yaza_msg_new_buf_len, &sym_send, sizeof(yaza_msg_new_buf_len));
            memcpy(&yaza_msg_set_pso, &sym_send, sizeof(yaza_msg_set_pso));
            memcpy(&yaza_msg_set_buf, &sym_send, sizeof(yaza_msg_set_buf));
            memcpy(&yaza_msg_set_bytes, &sym_send, sizeof(yaza_msg_set_bytes));
            memcpy(&yaza_msg_dispatch_tg, &sym_send, sizeof(yaza_msg_dispatch_tg));
            memcpy(&yaza_msg_end_enc, &sym_send, sizeof(yaza_msg_end_enc));
            memcpy(&yaza_msg_commit, &sym_send, sizeof(yaza_msg_commit));
            memcpy(&yaza_msg_wait, &sym_send, sizeof(yaza_msg_wait));
            memcpy(&yaza_msg_contents, &sym_send, sizeof(yaza_msg_contents));
            memcpy(&yaza_msg_release, &sym_send, sizeof(yaza_msg_release));

            void *pool = yaza_objc_pool_push();
            void *dev = create_dev();
            void *ns_str_cls = get_cls("NSString");
            if (dev != NULL && ns_str_cls != NULL) {
                void *sel_utf8 = reg_sel("stringWithUTF8String:");
                void *sel_name = reg_sel("name");
                void *sel_cstr = reg_sel("UTF8String");
                void *sel_queue = reg_sel("newCommandQueue");
                void *sel_lib = reg_sel("newLibraryWithSource:options:error:");
                void *sel_fn = reg_sel("newFunctionWithName:");
                void *sel_pso = reg_sel("newComputePipelineStateWithFunction:error:");
                yaza_sel_command_buffer = reg_sel("commandBuffer");
                yaza_sel_compute_encoder = reg_sel("computeCommandEncoder");
                yaza_sel_new_buf_bytes = reg_sel("newBufferWithBytes:length:options:");
                yaza_sel_new_buf_len = reg_sel("newBufferWithLength:options:");
                yaza_sel_set_pso = reg_sel("setComputePipelineState:");
                yaza_sel_set_buf = reg_sel("setBuffer:offset:atIndex:");
                yaza_sel_set_bytes = reg_sel("setBytes:length:atIndex:");
                yaza_sel_dispatch_tg = reg_sel("dispatchThreadgroups:threadsPerThreadgroup:");
                yaza_sel_end_enc = reg_sel("endEncoding");
                yaza_sel_commit = reg_sel("commit");
                yaza_sel_wait = reg_sel("waitUntilCompleted");
                yaza_sel_contents = reg_sel("contents");
                yaza_sel_release = reg_sel("release");

                void *dev_ns = msg_ptr(dev, sel_name);
                const char *dname = dev_ns ? msg_ret_cstr(dev_ns, sel_cstr) : "Metal";
                if (dname != NULL) {
                    snprintf(yaza_metal_device_name, sizeof(yaza_metal_device_name), "%s", dname);
                } else {
                    snprintf(yaza_metal_device_name, sizeof(yaza_metal_device_name), "Metal");
                }

                void *queue = msg_ptr(dev, sel_queue);
                void *msl_ns = msg_cstr(ns_str_cls, sel_utf8, yaza_metal_gemm_msl);
                void *err_obj = NULL;
                void *lib = (queue && msl_ns) ? msg_lib_src(dev, sel_lib, msl_ns, NULL, &err_obj) : NULL;
                void *fn_ns = msg_cstr(ns_str_cls, sel_utf8, "yaza_gemm_f32");
                void *fn = (lib && fn_ns) ? msg_fn_name(lib, sel_fn, fn_ns) : NULL;
                void *pso = fn ? msg_pso(dev, sel_pso, fn, &err_obj) : NULL;
                if (fn != NULL) yaza_msg_release(fn, yaza_sel_release);
                if (lib != NULL) yaza_msg_release(lib, yaza_sel_release);
                if (queue != NULL && pso != NULL) {
                    yaza_metal_device = dev;
                    yaza_metal_queue = queue;
                    yaza_metal_pipeline = pso;
                    yaza_metal_ready = 1;
                } else {
                    if (pso != NULL) yaza_msg_release(pso, yaza_sel_release);
                    if (queue != NULL) yaza_msg_release(queue, yaza_sel_release);
                    yaza_msg_release(dev, yaza_sel_release);
                }
            } else if (dev != NULL) {
                void *sel_rel = reg_sel("release");
                yaza_msg_release(dev, sel_rel);
            }
            yaza_objc_pool_pop(pool);
        }
    }
}

static int yaza_accel_v1_metal_matmul_f32(
    int64_t m, int64_t k, int64_t n,
    const float *a, const float *b, float *c
) {
    if (!yaza_metal_ready) return 0;
    size_t na = (size_t)m * (size_t)k;
    size_t nb = (size_t)k * (size_t)n;
    size_t nc = (size_t)m * (size_t)n;
    if (na > SIZE_MAX / sizeof(float) || nb > SIZE_MAX / sizeof(float) || nc > SIZE_MAX / sizeof(float)) {
        return 0;
    }
    void *pool = yaza_objc_pool_push();
    int ok = 0;
    void *buf_a = yaza_msg_new_buf_bytes(yaza_metal_device, yaza_sel_new_buf_bytes, a, na * sizeof(float), 0UL);
    void *buf_b = yaza_msg_new_buf_bytes(yaza_metal_device, yaza_sel_new_buf_bytes, b, nb * sizeof(float), 0UL);
    void *buf_c = yaza_msg_new_buf_len(yaza_metal_device, yaza_sel_new_buf_len, nc * sizeof(float), 0UL);
    void *cmd = yaza_msg_cmd_buf(yaza_metal_queue, yaza_sel_command_buffer);
    void *enc = cmd ? yaza_msg_comp_enc(cmd, yaza_sel_compute_encoder) : NULL;
    if (buf_a && buf_b && buf_c && cmd && enc) {
        uint32_t dims[4] = { (uint32_t)m, (uint32_t)k, (uint32_t)n, 0U };
        yaza_msg_set_pso(enc, yaza_sel_set_pso, yaza_metal_pipeline);
        yaza_msg_set_buf(enc, yaza_sel_set_buf, buf_a, 0UL, 0UL);
        yaza_msg_set_buf(enc, yaza_sel_set_buf, buf_b, 0UL, 1UL);
        yaza_msg_set_buf(enc, yaza_sel_set_buf, buf_c, 0UL, 2UL);
        yaza_msg_set_bytes(enc, yaza_sel_set_bytes, dims, sizeof(dims), 3UL);
        size_t tgx = 16UL;
        size_t tgy = 16UL;
        YazaMtlSize groups = { ((size_t)n + tgx - 1UL) / tgx, ((size_t)m + tgy - 1UL) / tgy, 1UL };
        YazaMtlSize group_sz = { tgx, tgy, 1UL };
        yaza_msg_dispatch_tg(enc, yaza_sel_dispatch_tg, groups, group_sz);
        yaza_msg_end_enc(enc, yaza_sel_end_enc);
        yaza_msg_commit(cmd, yaza_sel_commit);
        yaza_msg_wait(cmd, yaza_sel_wait);
        const float *fc = (const float *)yaza_msg_contents(buf_c, yaza_sel_contents);
        if (fc != NULL) {
            memcpy(c, fc, nc * sizeof(float));
            ok = 1;
        }
    }
    if (buf_a) yaza_msg_release(buf_a, yaza_sel_release);
    if (buf_b) yaza_msg_release(buf_b, yaza_sel_release);
    if (buf_c) yaza_msg_release(buf_c, yaza_sel_release);
    yaza_objc_pool_pop(pool);
    return ok;
}

static int yaza_accel_v1_metal_matmul(
    int64_t m, int64_t k, int64_t n,
    const double *a, const double *b, double *c
) {
    if (!yaza_metal_ready) return 0;
    size_t na = (size_t)m * (size_t)k;
    size_t nb = (size_t)k * (size_t)n;
    size_t nc = (size_t)m * (size_t)n;
    if (na > SIZE_MAX / sizeof(float) || nb > SIZE_MAX / sizeof(float) || nc > SIZE_MAX / sizeof(float)) {
        return 0;
    }
    float *fa = (float *)malloc(na * sizeof(float));
    float *fb = (float *)malloc(nb * sizeof(float));
    float *fc = (float *)malloc(nc * sizeof(float));
    if (fa == NULL || fb == NULL || fc == NULL) {
        free(fa);
        free(fb);
        free(fc);
        return 0;
    }
    for (size_t i = 0; i < na; ++i) fa[i] = (float)a[i];
    for (size_t i = 0; i < nb; ++i) fb[i] = (float)b[i];
    int ok = yaza_accel_v1_metal_matmul_f32(m, k, n, fa, fb, fc);
    if (ok) {
        for (size_t i = 0; i < nc; ++i) c[i] = (double)fc[i];
    }
    free(fa);
    free(fb);
    free(fc);
    return ok;
}
#endif

/* ---------- Linux / Windows: Dynamic NVIDIA CUDA + cuBLAS ---------- */
#if defined(__linux__) || defined(_WIN32)
typedef int (*yaza_cu_init_fn)(unsigned int flags);
typedef int (*yaza_cu_dev_count_fn)(int *count);
typedef int (*yaza_cu_dev_get_fn)(int *dev, int ordinal);
typedef int (*yaza_cu_dev_name_fn)(char *name, int len, int dev);
typedef int (*yaza_cu_primary_ctx_retain_fn)(void **ctx, int dev);
typedef int (*yaza_cu_ctx_set_current_fn)(void *ctx);
typedef int (*yaza_cu_mem_alloc_fn)(uint64_t *dptr, size_t bytes);
typedef int (*yaza_cu_htod_fn)(uint64_t dst, const void *src, size_t bytes);
typedef int (*yaza_cu_dtoh_fn)(void *dst, uint64_t src, size_t bytes);
typedef int (*yaza_cu_mem_free_fn)(uint64_t dptr);
typedef int (*yaza_cublas_create_fn)(void **handle);
typedef int (*yaza_cublas_dgemm_fn)(
    void *handle, int transa, int transb,
    int m, int n, int k,
    const double *alpha, const double *A, int lda,
    const double *B, int ldb,
    const double *beta, double *C, int ldc
);
typedef int (*yaza_cublas_sgemm_fn)(
    void *handle, int transa, int transb,
    int m, int n, int k,
    const float *alpha, const float *A, int lda,
    const float *B, int ldb,
    const float *beta, float *C, int ldc
);

static pthread_mutex_t yaza_cuda_mutex = PTHREAD_MUTEX_INITIALIZER;
static int yaza_cuda_ready = 0;
static char yaza_cuda_device_name[96] = "";
static void *yaza_cu_ctx = NULL;
static yaza_cu_ctx_set_current_fn yaza_cu_set_ctx = NULL;
static yaza_cu_mem_alloc_fn yaza_cu_alloc = NULL;
static yaza_cu_htod_fn yaza_cu_htod = NULL;
static yaza_cu_dtoh_fn yaza_cu_dtoh = NULL;
static yaza_cu_mem_free_fn yaza_cu_free = NULL;
static yaza_cublas_dgemm_fn yaza_cublas_dgemm = NULL;
static yaza_cublas_sgemm_fn yaza_cublas_sgemm = NULL;
static void *yaza_cublas_handle = NULL;

static void *yaza_accel_dyn_open(const char *name) {
#if defined(_WIN32)
    return (void *)LoadLibraryA(name);
#else
    return dlopen(name, RTLD_LAZY);
#endif
}

static void *yaza_accel_dyn_sym(void *lib, const char *sym) {
#if defined(_WIN32)
    FARPROC p = GetProcAddress((HMODULE)lib, sym);
    void *out = NULL;
    memcpy(&out, &p, sizeof(out));
    return out;
#else
    return dlsym(lib, sym);
#endif
}

static void yaza_accel_v1_probe_cuda(void) {
#if defined(_WIN32)
    void *cu_lib = yaza_accel_dyn_open("nvcuda.dll");
    void *cb_lib = yaza_accel_dyn_open("cublas64_12.dll");
    if (!cb_lib) cb_lib = yaza_accel_dyn_open("cublas64_11.dll");
#else
    void *cu_lib = yaza_accel_dyn_open("libcuda.so.1");
    void *cb_lib = yaza_accel_dyn_open("libcublas.so.12");
    if (!cb_lib) cb_lib = yaza_accel_dyn_open("libcublas.so");
#endif
    if (!cu_lib || !cb_lib) return;

    void *s_init = yaza_accel_dyn_sym(cu_lib, "cuInit");
    void *s_cnt = yaza_accel_dyn_sym(cu_lib, "cuDeviceGetCount");
    void *s_dev_get = yaza_accel_dyn_sym(cu_lib, "cuDeviceGet");
    void *s_name = yaza_accel_dyn_sym(cu_lib, "cuDeviceGetName");
    void *s_ctx_ret = yaza_accel_dyn_sym(cu_lib, "cuDevicePrimaryCtxRetain");
    void *s_ctx_set = yaza_accel_dyn_sym(cu_lib, "cuCtxSetCurrent");
    void *s_alloc = yaza_accel_dyn_sym(cu_lib, "cuMemAlloc_v2");
    void *s_htod = yaza_accel_dyn_sym(cu_lib, "cuMemcpyHtoD_v2");
    void *s_dtoh = yaza_accel_dyn_sym(cu_lib, "cuMemcpyDtoH_v2");
    void *s_free = yaza_accel_dyn_sym(cu_lib, "cuMemFree_v2");
    void *s_cb_create = yaza_accel_dyn_sym(cb_lib, "cublasCreate_v2");
    void *s_cb_dgemm = yaza_accel_dyn_sym(cb_lib, "cublasDgemm_v2");
    void *s_cb_sgemm = yaza_accel_dyn_sym(cb_lib, "cublasSgemm_v2");
    if (!s_init || !s_cnt || !s_dev_get || !s_ctx_ret || !s_ctx_set || !s_alloc || !s_htod || !s_dtoh || !s_free || !s_cb_create || !s_cb_dgemm) return;

    yaza_cu_init_fn cu_init = NULL;
    yaza_cu_dev_count_fn cu_cnt = NULL;
    yaza_cu_dev_get_fn cu_dev_get = NULL;
    yaza_cu_dev_name_fn cu_name = NULL;
    yaza_cu_primary_ctx_retain_fn cu_ctx_retain = NULL;
    yaza_cublas_create_fn cb_create = NULL;
    memcpy(&cu_init, &s_init, sizeof(cu_init));
    memcpy(&cu_cnt, &s_cnt, sizeof(cu_cnt));
    memcpy(&cu_dev_get, &s_dev_get, sizeof(cu_dev_get));
    memcpy(&cu_name, &s_name, sizeof(cu_name));
    memcpy(&cu_ctx_retain, &s_ctx_ret, sizeof(cu_ctx_retain));
    memcpy(&yaza_cu_set_ctx, &s_ctx_set, sizeof(yaza_cu_set_ctx));
    memcpy(&yaza_cu_alloc, &s_alloc, sizeof(yaza_cu_alloc));
    memcpy(&yaza_cu_htod, &s_htod, sizeof(yaza_cu_htod));
    memcpy(&yaza_cu_dtoh, &s_dtoh, sizeof(yaza_cu_dtoh));
    memcpy(&yaza_cu_free, &s_free, sizeof(yaza_cu_free));
    memcpy(&cb_create, &s_cb_create, sizeof(cb_create));
    memcpy(&yaza_cublas_dgemm, &s_cb_dgemm, sizeof(yaza_cublas_dgemm));
    if (s_cb_sgemm) memcpy(&yaza_cublas_sgemm, &s_cb_sgemm, sizeof(yaza_cublas_sgemm));

    int dev_count = 0;
    int cu_dev = 0;
    if (cu_init(0U) != 0 || cu_cnt(&dev_count) != 0 || dev_count <= 0) return;
    if (cu_dev_get(&cu_dev, 0) != 0) return;
    if (cu_ctx_retain(&yaza_cu_ctx, cu_dev) != 0 || yaza_cu_ctx == NULL) return;
    if (yaza_cu_set_ctx(yaza_cu_ctx) != 0) return;
    if (cu_name != NULL && cu_name(yaza_cuda_device_name, (int)sizeof(yaza_cuda_device_name), cu_dev) != 0) {
        snprintf(yaza_cuda_device_name, sizeof(yaza_cuda_device_name), "CUDA");
    }
    if (cb_create(&yaza_cublas_handle) == 0 && yaza_cublas_handle != NULL) {
        yaza_cuda_ready = 1;
    }
}

static int yaza_accel_v1_cuda_matmul(
    int64_t m, int64_t k, int64_t n,
    const double *a, const double *b, double *c
) {
    if (!yaza_cuda_ready) return 0;
    pthread_mutex_lock(&yaza_cuda_mutex);
    if (yaza_cu_set_ctx(yaza_cu_ctx) != 0) {
        pthread_mutex_unlock(&yaza_cuda_mutex);
        return 0;
    }
    size_t ba = (size_t)m * (size_t)k * sizeof(double);
    size_t bb = (size_t)k * (size_t)n * sizeof(double);
    size_t bc = (size_t)m * (size_t)n * sizeof(double);
    uint64_t da = 0ULL, db = 0ULL, dc = 0ULL;
    if (yaza_cu_alloc(&da, ba) != 0) { pthread_mutex_unlock(&yaza_cuda_mutex); return 0; }
    if (yaza_cu_alloc(&db, bb) != 0) { yaza_cu_free(da); pthread_mutex_unlock(&yaza_cuda_mutex); return 0; }
    if (yaza_cu_alloc(&dc, bc) != 0) { yaza_cu_free(da); yaza_cu_free(db); pthread_mutex_unlock(&yaza_cuda_mutex); return 0; }
    int ok = 0;
    if (yaza_cu_htod(da, a, ba) == 0 && yaza_cu_htod(db, b, bb) == 0) {
        const double alpha = 1.0;
        const double beta = 0.0;
        const double *pa = NULL;
        const double *pb = NULL;
        double *pc = NULL;
        memcpy(&pa, &da, sizeof(pa));
        memcpy(&pb, &db, sizeof(pb));
        memcpy(&pc, &dc, sizeof(pc));
        /* Row-major C(m,n)=A(m,k)*B(k,n) == Col-major C^T(n,m)=B^T(n,k)*A^T(k,m) */
        if (yaza_cublas_dgemm(yaza_cublas_handle, 0, 0, (int)n, (int)m, (int)k,
                              &alpha, pb, (int)n, pa, (int)k, &beta, pc, (int)n) == 0) {
            if (yaza_cu_dtoh(c, dc, bc) == 0) ok = 1;
        }
    }
    yaza_cu_free(da);
    yaza_cu_free(db);
    yaza_cu_free(dc);
    pthread_mutex_unlock(&yaza_cuda_mutex);
    return ok;
}

static int yaza_accel_v1_cuda_matmul_f32(
    int64_t m, int64_t k, int64_t n,
    const float *a, const float *b, float *c
) {
    if (!yaza_cuda_ready || yaza_cublas_sgemm == NULL) return 0;
    pthread_mutex_lock(&yaza_cuda_mutex);
    if (yaza_cu_set_ctx(yaza_cu_ctx) != 0) {
        pthread_mutex_unlock(&yaza_cuda_mutex);
        return 0;
    }
    size_t ba = (size_t)m * (size_t)k * sizeof(float);
    size_t bb = (size_t)k * (size_t)n * sizeof(float);
    size_t bc = (size_t)m * (size_t)n * sizeof(float);
    uint64_t da = 0ULL, db = 0ULL, dc = 0ULL;
    if (yaza_cu_alloc(&da, ba) != 0) { pthread_mutex_unlock(&yaza_cuda_mutex); return 0; }
    if (yaza_cu_alloc(&db, bb) != 0) { yaza_cu_free(da); pthread_mutex_unlock(&yaza_cuda_mutex); return 0; }
    if (yaza_cu_alloc(&dc, bc) != 0) { yaza_cu_free(da); yaza_cu_free(db); pthread_mutex_unlock(&yaza_cuda_mutex); return 0; }
    int ok = 0;
    if (yaza_cu_htod(da, a, ba) == 0 && yaza_cu_htod(db, b, bb) == 0) {
        const float alpha = 1.0f;
        const float beta = 0.0f;
        const float *pa = NULL;
        const float *pb = NULL;
        float *pc = NULL;
        memcpy(&pa, &da, sizeof(pa));
        memcpy(&pb, &db, sizeof(pb));
        memcpy(&pc, &dc, sizeof(pc));
        if (yaza_cublas_sgemm(yaza_cublas_handle, 0, 0, (int)n, (int)m, (int)k,
                              &alpha, pb, (int)n, pa, (int)k, &beta, pc, (int)n) == 0) {
            if (yaza_cu_dtoh(c, dc, bc) == 0) ok = 1;
        }
    }
    yaza_cu_free(da);
    yaza_cu_free(db);
    yaza_cu_free(dc);
    pthread_mutex_unlock(&yaza_cuda_mutex);
    return ok;
}
#endif

static void yaza_accel_v1_ensure_probed(void) {
    pthread_mutex_lock(&yaza_accel_v1_mutex);
    if (!yaza_accel_v1_probed) {
        yaza_accel_v1_probed = 1;
        char tmp[256];
        size_t pos = 0;
        tmp[0] = '\0';
#if defined(__APPLE__)
        yaza_accel_v1_probe_apple();
        if (yaza_metal_ready) {
            int w = snprintf(tmp + pos, sizeof(tmp) - pos, "metal(%s)+", yaza_metal_device_name);
            if (w > 0 && (size_t)w < sizeof(tmp) - pos) pos += (size_t)w;
        }
        if (yaza_accel_cblas_dgemm != NULL) {
            int w = snprintf(tmp + pos, sizeof(tmp) - pos, "accelerate-amx+");
            if (w > 0 && (size_t)w < sizeof(tmp) - pos) pos += (size_t)w;
        }
#elif defined(__linux__) || defined(_WIN32)
        yaza_accel_v1_probe_cuda();
        if (yaza_cuda_ready) {
            int w = snprintf(tmp + pos, sizeof(tmp) - pos, "cuda(%s)+", yaza_cuda_device_name);
            if (w > 0 && (size_t)w < sizeof(tmp) - pos) pos += (size_t)w;
        }
#endif
        snprintf(tmp + pos, sizeof(tmp) - pos, "cpu-tiled-c11");
        snprintf(yaza_accel_v1_info_buf, sizeof(yaza_accel_v1_info_buf), "%s", tmp);
    }
    pthread_mutex_unlock(&yaza_accel_v1_mutex);
}

YazaTextV1 *yaza_accel_v1_backend_info(void) {
    yaza_accel_v1_ensure_probed();
    YazaTextV1 *result = yaza_text_v1_copy_to_arena(
        yaza_arena_v1_current(),
        (const unsigned char *)yaza_accel_v1_info_buf,
        (uint64_t)strlen(yaza_accel_v1_info_buf)
    );
    if (result == NULL) {
        yaza_rt_v1_fail("accel_backend_info exceeded the active arena allocation limit");
    }
    return result;
}

/*
 * mode:
 *   0 = auto (CUDA >= 65536 FLOPs -> Accelerate AMX >= 4096 FLOPs -> C11 tiled CPU)
 *   1 = force cpu-tiled-c11
 *   2 = force Apple Metal GPU compute shader (fallback cpu-tiled)
 *   3 = force Apple Accelerate AMX BLAS (fallback cpu-tiled)
 *   4 = force NVIDIA CUDA cuBLAS (fallback cpu-tiled)
 * returns:
 *  -1 = invalid arguments/bounds
 *   1 = cpu-tiled-c11
 *   2 = accelerate-amx
 *   3 = cuda-cublas
 *   4 = metal-gpu
 */
int64_t yaza_accel_v1_matmul_f64(void *a_list_ptr, void *b_list_ptr, void *out_list_ptr, void *meta_list_ptr) {
    if (!a_list_ptr || !b_list_ptr || !out_list_ptr || !meta_list_ptr) return -1;
    const YazaListV1 *a_list = (const YazaListV1 *)a_list_ptr;
    const YazaListV1 *b_list = (const YazaListV1 *)b_list_ptr;
    YazaListV1 *out_list = (YazaListV1 *)out_list_ptr;
    const YazaListV1 *meta_list = (const YazaListV1 *)meta_list_ptr;
    if (out_list == a_list || out_list == b_list) return -1;
    if (a_list->element_size != sizeof(double) || b_list->element_size != sizeof(double) ||
        out_list->element_size != sizeof(double) || meta_list->element_size != sizeof(int64_t)) {
        return -1;
    }
    if (meta_list->length < 4 || !meta_list->items || !a_list->items || !b_list->items || !out_list->items) {
        return -1;
    }
    const int64_t *meta = (const int64_t *)meta_list->items;
    int64_t m = meta[0];
    int64_t k = meta[1];
    int64_t n = meta[2];
    int64_t mode = meta[3];
    if (m <= 0 || k <= 0 || n <= 0) return -1;
    if (m > 65536 || k > 65536 || n > 65536) return -1;
    if ((uint64_t)m > UINT64_MAX / (uint64_t)k || (uint64_t)k > UINT64_MAX / (uint64_t)n || (uint64_t)m > UINT64_MAX / (uint64_t)n) {
        return -1;
    }
    if ((uint64_t)m * (uint64_t)k > a_list->length ||
        (uint64_t)k * (uint64_t)n > b_list->length ||
        (uint64_t)m * (uint64_t)n > out_list->length) {
        return -1;
    }
    yaza_accel_v1_ensure_probed();
    const double *a = (const double *)a_list->items;
    const double *b = (const double *)b_list->items;
    double *c = (double *)out_list->items;

#if defined(__APPLE__)
    if (mode == 2 && yaza_metal_ready) {
        if (yaza_accel_v1_metal_matmul(m, k, n, a, b, c)) return 4;
    }
    if ((mode == 3 || (mode == 0 && (double)m * (double)k * (double)n >= 4096.0)) && yaza_accel_cblas_dgemm != NULL) {
        yaza_accel_cblas_dgemm(101, 111, 111, (int)m, (int)n, (int)k, 1.0, a, (int)k, b, (int)n, 0.0, c, (int)n);
        return 2;
    }
#elif defined(__linux__) || defined(_WIN32)
    if ((mode == 4 || (mode == 0 && (double)m * (double)k * (double)n >= 65536.0)) && yaza_cuda_ready) {
        if (yaza_accel_v1_cuda_matmul(m, k, n, a, b, c)) return 3;
    }
#endif
    yaza_accel_v1_dgemm_tiled_cpu(m, k, n, a, b, c);
    return 1;
}

int64_t yaza_accel_v1_matmul_f32_bytes(
    const unsigned char *a_data, uint64_t a_len,
    const unsigned char *b_data, uint64_t b_len,
    unsigned char *out_data, uint64_t out_len,
    void *meta_list_ptr
) {
    if (!a_data || !b_data || !out_data || !meta_list_ptr) return -1;
    if (out_data == a_data || out_data == b_data) return -1;
    const YazaListV1 *meta_list = (const YazaListV1 *)meta_list_ptr;
    if (meta_list->element_size != sizeof(int64_t) || meta_list->length < 4 || !meta_list->items) {
        return -1;
    }
    const int64_t *meta = (const int64_t *)meta_list->items;
    int64_t m = meta[0];
    int64_t k = meta[1];
    int64_t n = meta[2];
    int64_t mode = meta[3];
    if (m <= 0 || k <= 0 || n <= 0 || m > 65536 || k > 65536 || n > 65536) return -1;
    if ((uint64_t)m > UINT64_MAX / (uint64_t)k ||
        (uint64_t)k > UINT64_MAX / (uint64_t)n ||
        (uint64_t)m > UINT64_MAX / (uint64_t)n) {
        return -1;
    }
    uint64_t ea = (uint64_t)m * (uint64_t)k;
    uint64_t eb = (uint64_t)k * (uint64_t)n;
    uint64_t ec = (uint64_t)m * (uint64_t)n;
    if (ea > UINT64_MAX / sizeof(float) || eb > UINT64_MAX / sizeof(float) || ec > UINT64_MAX / sizeof(float)) {
        return -1;
    }
    uint64_t ba = ea * sizeof(float);
    uint64_t bb = eb * sizeof(float);
    uint64_t bc = ec * sizeof(float);
    if (ba > a_len || bb > b_len || bc > out_len) return -1;

    yaza_accel_v1_ensure_probed();
    int a_aligned = (((uintptr_t)a_data) & 3U) == 0U;
    int b_aligned = (((uintptr_t)b_data) & 3U) == 0U;
    int c_aligned = (((uintptr_t)out_data) & 3U) == 0U;
    float *tmp_a = NULL;
    float *tmp_b = NULL;
    float *tmp_c = NULL;
    const float *fa = NULL;
    const float *fb = NULL;
    float *fc = NULL;
    if (a_aligned) {
        fa = (const float *)a_data;
    } else {
        tmp_a = (float *)malloc((size_t)ba);
        if (!tmp_a) return -1;
        memcpy(tmp_a, a_data, (size_t)ba);
        fa = tmp_a;
    }
    if (b_aligned) {
        fb = (const float *)b_data;
    } else {
        tmp_b = (float *)malloc((size_t)bb);
        if (!tmp_b) { free(tmp_a); return -1; }
        memcpy(tmp_b, b_data, (size_t)bb);
        fb = tmp_b;
    }
    if (c_aligned) {
        fc = (float *)out_data;
    } else {
        tmp_c = (float *)malloc((size_t)bc);
        if (!tmp_c) { free(tmp_a); free(tmp_b); return -1; }
        fc = tmp_c;
    }

    int64_t backend = 1;
    int dispatched = 0;
#if defined(__APPLE__)
    double flops = (double)m * (double)k * (double)n;
    if (!dispatched && (mode == 2 || (mode == 0 && flops >= 16777216.0)) && yaza_metal_ready) {
        if (yaza_accel_v1_metal_matmul_f32(m, k, n, fa, fb, fc)) {
            backend = 4;
            dispatched = 1;
        }
    }
    if (!dispatched && (mode == 3 || (mode == 0 && flops >= 4096.0)) && yaza_accel_cblas_sgemm != NULL) {
        yaza_accel_cblas_sgemm(101, 111, 111, (int)m, (int)n, (int)k, 1.0f, fa, (int)k, fb, (int)n, 0.0f, fc, (int)n);
        backend = 2;
        dispatched = 1;
    }
#elif defined(__linux__) || defined(_WIN32)
    double flops = (double)m * (double)k * (double)n;
    if (!dispatched && (mode == 4 || (mode == 0 && flops >= 65536.0)) && yaza_cuda_ready) {
        if (yaza_accel_v1_cuda_matmul_f32(m, k, n, fa, fb, fc)) {
            backend = 3;
            dispatched = 1;
        }
    }
#endif
    if (!dispatched) {
        yaza_accel_v1_sgemm_tiled_cpu(m, k, n, fa, fb, fc);
        backend = 1;
    }
    if (tmp_c != NULL) {
        memcpy(out_data, tmp_c, (size_t)bc);
        free(tmp_c);
    }
    free(tmp_a);
    free(tmp_b);
    return backend;
}
