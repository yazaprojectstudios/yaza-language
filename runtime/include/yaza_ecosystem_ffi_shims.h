#ifndef YAZA_ECOSYSTEM_FFI_SHIMS_H
#define YAZA_ECOSYSTEM_FFI_SHIMS_H

#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

/* Optional C-ABI bridge helpers for libraries with struct-by-value APIs.
 * Build as a shared library with zero dependencies (returns safe error codes),
 * or define YAZA_HAS_ORT / YAZA_HAS_LLAMA / YAZA_HAS_OPEN62541 / YAZA_HAS_ZENOH. */

void *yaza_llama_load_model(const char *model_path, int64_t n_gpu_layers);
void *yaza_llama_new_context(void *model_ptr, int64_t n_ctx, int64_t n_threads);
int64_t yaza_llama_eval_tokens(void *ctx_ptr, const int32_t *tokens, int64_t count);

int64_t yaza_opcua_read_f64(void *client_ptr, int64_t ns_idx, const char *node_id, double *out_val);
int64_t yaza_opcua_write_f64(void *client_ptr, int64_t ns_idx, const char *node_id, const double *val);

void *yaza_zenoh_open(const char *locator);
int64_t yaza_zenoh_put(void *session_ptr, const char *key_expr, const unsigned char *data, int64_t len);
int64_t yaza_zenoh_get_first(void *session_ptr, const char *selector, unsigned char *out_buf, int64_t max_len);
void yaza_zenoh_close(void *session_ptr);

#if defined(__cplusplus)
}
#endif

#endif
