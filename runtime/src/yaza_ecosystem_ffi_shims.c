#include "yaza_ecosystem_ffi_shims.h"

#include <stdlib.h>
#include <string.h>

#if defined(YAZA_HAS_LLAMA)
#include <llama.h>
#endif

#if defined(YAZA_HAS_OPEN62541)
#include <open62541/client_highlevel.h>
#endif

#if defined(YAZA_HAS_ZENOH)
#include <zenoh.h>
#endif

void *yaza_llama_load_model(const char *model_path, int64_t n_gpu_layers) {
#if defined(YAZA_HAS_LLAMA)
    if (model_path == NULL) return NULL;
    struct llama_model_params params = llama_model_default_params();
    params.n_gpu_layers = (int32_t)n_gpu_layers;
    return (void *)llama_load_model_from_file(model_path, params);
#else
    (void)model_path;
    (void)n_gpu_layers;
    return NULL;
#endif
}

void *yaza_llama_new_context(void *model_ptr, int64_t n_ctx, int64_t n_threads) {
#if defined(YAZA_HAS_LLAMA)
    if (model_ptr == NULL) return NULL;
    struct llama_context_params params = llama_context_default_params();
    params.n_ctx = (uint32_t)n_ctx;
    params.n_threads = (int32_t)n_threads;
    return (void *)llama_new_context_with_model((struct llama_model *)model_ptr, params);
#else
    (void)model_ptr;
    (void)n_ctx;
    (void)n_threads;
    return NULL;
#endif
}

int64_t yaza_llama_eval_tokens(void *ctx_ptr, const int32_t *tokens, int64_t count) {
#if defined(YAZA_HAS_LLAMA)
    if (ctx_ptr == NULL || tokens == NULL || count <= 0) return -1;
    struct llama_batch batch = llama_batch_get_one((llama_token *)(uintptr_t)tokens, (int32_t)count);
    return (int64_t)llama_decode((struct llama_context *)ctx_ptr, batch);
#else
    (void)ctx_ptr;
    (void)tokens;
    (void)count;
    return -1;
#endif
}

int64_t yaza_opcua_read_f64(void *client_ptr, int64_t ns_idx, const char *node_id, double *out_val) {
#if defined(YAZA_HAS_OPEN62541)
    if (client_ptr == NULL || node_id == NULL || out_val == NULL) return -1;
    UA_Variant value;
    UA_Variant_init(&value);
    UA_NodeId nid = UA_NODEID_STRING_ALLOC((UA_UInt16)ns_idx, node_id);
    UA_StatusCode st = UA_Client_readValueAttribute((UA_Client *)client_ptr, nid, &value);
    UA_NodeId_clear(&nid);
    if (st == UA_STATUSCODE_GOOD && UA_Variant_hasScalarType(&value, &UA_TYPES[UA_TYPES_DOUBLE])) {
        *out_val = *(UA_Double *)value.data;
        UA_Variant_clear(&value);
        return 0;
    }
    UA_Variant_clear(&value);
    return st == UA_STATUSCODE_GOOD ? -2 : (int64_t)st;
#else
    (void)client_ptr;
    (void)ns_idx;
    (void)node_id;
    (void)out_val;
    return -1;
#endif
}

int64_t yaza_opcua_write_f64(void *client_ptr, int64_t ns_idx, const char *node_id, const double *val) {
#if defined(YAZA_HAS_OPEN62541)
    if (client_ptr == NULL || node_id == NULL || val == NULL) return -1;
    UA_Double d = *val;
    UA_Variant value;
    UA_Variant_setScalar(&value, &d, &UA_TYPES[UA_TYPES_DOUBLE]);
    UA_NodeId nid = UA_NODEID_STRING_ALLOC((UA_UInt16)ns_idx, node_id);
    UA_StatusCode st = UA_Client_writeValueAttribute((UA_Client *)client_ptr, nid, &value);
    UA_NodeId_clear(&nid);
    return (int64_t)st;
#else
    (void)client_ptr;
    (void)ns_idx;
    (void)node_id;
    (void)val;
    return -1;
#endif
}

void *yaza_zenoh_open(const char *locator) {
#if defined(YAZA_HAS_ZENOH)
    z_owned_config_t cfg;
    z_config_default(&cfg);
    (void)locator;
    z_owned_session_t *sess = (z_owned_session_t *)malloc(sizeof(*sess));
    if (sess == NULL) return NULL;
    if (z_open(sess, z_move(cfg), NULL) < 0) {
        free(sess);
        return NULL;
    }
    return (void *)sess;
#else
    (void)locator;
    return NULL;
#endif
}

int64_t yaza_zenoh_put(void *session_ptr, const char *key_expr, const unsigned char *data, int64_t len) {
#if defined(YAZA_HAS_ZENOH)
    if (session_ptr == NULL || key_expr == NULL || len < 0) return -1;
    z_view_keyexpr_t ke;
    if (z_view_keyexpr_from_str(&ke, key_expr) < 0) return -2;
    z_owned_bytes_t payload;
    z_bytes_copy_from_buf(&payload, data, (size_t)len);
    return (int64_t)z_put(z_loan(*(z_owned_session_t *)session_ptr), z_loan(ke), z_move(payload), NULL);
#else
    (void)session_ptr;
    (void)key_expr;
    (void)data;
    (void)len;
    return -1;
#endif
}

int64_t yaza_zenoh_get_first(void *session_ptr, const char *selector, unsigned char *out_buf, int64_t max_len) {
#if defined(YAZA_HAS_ZENOH)
    if (session_ptr == NULL || selector == NULL || out_buf == NULL || max_len <= 0) return -1;
    (void)session_ptr;
    (void)selector;
    (void)out_buf;
    (void)max_len;
    return -2;
#else
    (void)session_ptr;
    (void)selector;
    (void)out_buf;
    (void)max_len;
    return -1;
#endif
}

void yaza_zenoh_close(void *session_ptr) {
#if defined(YAZA_HAS_ZENOH)
    if (session_ptr == NULL) return;
    z_drop(z_move(*(z_owned_session_t *)session_ptr));
    free(session_ptr);
#else
    (void)session_ptr;
#endif
}
