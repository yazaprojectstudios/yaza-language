#ifndef YAZA_CORE_V1_H
#define YAZA_CORE_V1_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(YAZA_CORE_BUILD)
#    define YAZA_CORE_API __declspec(dllexport)
#  else
#    define YAZA_CORE_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && __GNUC__ >= 4
#  define YAZA_CORE_API __attribute__((visibility("default")))
#else
#  define YAZA_CORE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define YAZA_CORE_V1_ABI_VERSION 1U
#define YAZA_CORE_V1_VERSION "1.4.0-backend-core"

enum {
    YAZA_CORE_OK = 0,
    YAZA_CORE_ERR_INVALID_ARG = -1,
    YAZA_CORE_ERR_OOM = -2,
    YAZA_CORE_ERR_SECURITY = -3,
    YAZA_CORE_ERR_RATE_LIMITED = -4,
    YAZA_CORE_ERR_DB = -5,
    YAZA_CORE_ERR_MODULE = -6
};

typedef struct YazaCoreRateLimitDecisionV1 {
    int32_t allowed;        /* 1 = allowed, 0 = rejected */
    int32_t status;         /* YAZA_CORE_OK, YAZA_CORE_ERR_RATE_LIMITED, or error */
    int64_t remaining;      /* remaining tokens when allowed, 0 otherwise */
    int64_t retry_after_ms; /* suggested retry delay in ms when rejected */
} YazaCoreRateLimitDecisionV1;

typedef struct YazaCoreDbV1 YazaCoreDbV1;
typedef struct YazaCoreModuleV1 YazaCoreModuleV1;

/* Runtime metadata & memory ownership */
YAZA_CORE_API uint32_t yaza_core_v1_abi_version(void);
YAZA_CORE_API const char *yaza_core_v1_version(void);
YAZA_CORE_API int32_t yaza_core_v1_has_argon2(void);
YAZA_CORE_API int32_t yaza_core_v1_has_asymmetric_jwt(void);
YAZA_CORE_API void yaza_core_v1_free(void *ptr);

/* Constant-time byte slice comparison (returns 1 if equal, 0 otherwise) */
YAZA_CORE_API int32_t yaza_core_v1_constant_time_eq(const uint8_t *a, size_t a_len,
                                                   const uint8_t *b, size_t b_len);

/* 64-shard thread-safe & optional process-shared (PHP-FPM / Gunicorn) LRU token bucket rate limiter */
YAZA_CORE_API int64_t yaza_core_v1_limiter_create(int64_t capacity,
                                                  int64_t refill_per_sec,
                                                  int64_t max_keys);
YAZA_CORE_API int64_t yaza_core_v1_limiter_create_shared(const char *shm_name,
                                                         int64_t capacity,
                                                         int64_t refill_per_sec,
                                                         int64_t max_keys);
YAZA_CORE_API int32_t yaza_core_v1_limiter_unlink_shared(const char *shm_name);
YAZA_CORE_API int32_t yaza_core_v1_limiter_allow(int64_t handle,
                                                 const char *key,
                                                 size_t key_len,
                                                 int64_t cost,
                                                 YazaCoreRateLimitDecisionV1 *out_decision);
YAZA_CORE_API int32_t yaza_core_v1_limiter_destroy(int64_t handle);

/* Hashing & HMAC */
YAZA_CORE_API int32_t yaza_core_v1_sha256_hex(const uint8_t *data,
                                              size_t len,
                                              char out_hex[65]);
YAZA_CORE_API int32_t yaza_core_v1_hmac_sha256_hex(const uint8_t *key,
                                                   size_t key_len,
                                                   const uint8_t *msg,
                                                   size_t msg_len,
                                                   char out_hex[65]);

/* Strict HS256 JWT sign & verify (algorithm-pinned, checks exp/nbf) */
YAZA_CORE_API int32_t yaza_core_v1_jwt_sign_hs256(const char *claims_json,
                                                  size_t claims_len,
                                                  const uint8_t *secret,
                                                  size_t secret_len,
                                                  char **out_token,
                                                  size_t *out_token_len);
YAZA_CORE_API int32_t yaza_core_v1_jwt_verify_hs256(const char *token,
                                                    size_t token_len,
                                                    const uint8_t *secret,
                                                    size_t secret_len,
                                                    int64_t now_epoch_sec,
                                                    int64_t clock_skew_sec,
                                                    char **out_claims_json,
                                                    size_t *out_claims_len);
/* Asymmetric JWT verification (expected_alg: "RS256", "ES256", "EdDSA"; key: PEM SPKI or JWK JSON) */
YAZA_CORE_API int32_t yaza_core_v1_jwt_verify_asymmetric(const char *token,
                                                         size_t token_len,
                                                         const char *key_pem_or_jwk,
                                                         size_t key_len,
                                                         const char *expected_alg,
                                                         int64_t now_epoch_sec,
                                                         int64_t clock_skew_sec,
                                                         char **out_claims_json,
                                                         size_t *out_claims_len);

/* Anti-replay signed webhooks (Stripe-style t=<ts>,v1=<hex>) */
YAZA_CORE_API int32_t yaza_core_v1_webhook_sign_v1(int64_t timestamp_sec,
                                                   const uint8_t *payload,
                                                   size_t payload_len,
                                                   const uint8_t *secret,
                                                   size_t secret_len,
                                                   char **out_header,
                                                   size_t *out_header_len);
YAZA_CORE_API int32_t yaza_core_v1_webhook_verify_v1(const char *header,
                                                     size_t header_len,
                                                     const uint8_t *payload,
                                                     size_t payload_len,
                                                     const uint8_t *secret,
                                                     size_t secret_len,
                                                     int64_t now_epoch_sec,
                                                     int64_t tolerance_sec);

/* Password hashing & verification (Argon2id OWASP profile when linked, PBKDF2-SHA256 fallback) */
YAZA_CORE_API int32_t yaza_core_v1_password_hash(const char *password,
                                                 size_t password_len,
                                                 char **out_encoded,
                                                 size_t *out_encoded_len);
YAZA_CORE_API int32_t yaza_core_v1_password_verify(const char *password,
                                                   size_t password_len,
                                                   const char *encoded,
                                                   size_t encoded_len);

/* Web & Network Security Filters */
YAZA_CORE_API int32_t yaza_core_v1_html_escape(const char *input,
                                               size_t input_len,
                                               char **out_html,
                                               size_t *out_html_len);
YAZA_CORE_API int32_t yaza_core_v1_canonicalize_path(const char *raw_path,
                                                     size_t raw_len,
                                                     char **out_path,
                                                     size_t *out_path_len);
/* Returns 1 if IP is private/loopback/link-local/metadata/reserved, 0 if public, -1 if invalid */
YAZA_CORE_API int32_t yaza_core_v1_ssrf_is_reserved_ip(const char *ip_str, size_t ip_len);

/* Persistent Embedded YazaBase Client (reuses YAZA framed pipe session pool) */
YAZA_CORE_API YazaCoreDbV1 *yaza_core_v1_db_open(const char *yazabase_bin,
                                                 const char *db_dir,
                                                 const char *db_name);
YAZA_CORE_API const char *yaza_core_v1_db_last_error(const YazaCoreDbV1 *db);
/* Executes SQL (with optional typed bind params e.g. "text:Alice", "bigint:42") and emits JSON */
YAZA_CORE_API int32_t yaza_core_v1_db_query_json(YazaCoreDbV1 *db,
                                                 const char *sql,
                                                 size_t sql_len,
                                                 const char *const *typed_params,
                                                 size_t param_count,
                                                 char **out_json,
                                                 size_t *out_json_len);
YAZA_CORE_API int32_t yaza_core_v1_db_close(YazaCoreDbV1 *db);

/* Loader & invoker for `yaza build --shared` native `.yz` backend modules */
YAZA_CORE_API YazaCoreModuleV1 *yaza_core_v1_module_open(const char *shared_lib_path);
YAZA_CORE_API const char *yaza_core_v1_module_last_error(const YazaCoreModuleV1 *mod);
YAZA_CORE_API int32_t yaza_core_v1_module_call_request(YazaCoreModuleV1 *mod,
                                                       const char *fn_name,
                                                       const char *const *inputs,
                                                       const size_t *input_lens,
                                                       size_t input_count,
                                                       char **out_data,
                                                       size_t *out_len,
                                                       int32_t *out_app_status);
YAZA_CORE_API int32_t yaza_core_v1_module_call_number(YazaCoreModuleV1 *mod,
                                                      const char *fn_name,
                                                      const int64_t *args,
                                                      size_t arg_count,
                                                      int64_t *out_value);
YAZA_CORE_API void yaza_core_v1_module_close(YazaCoreModuleV1 *mod);

#ifdef __cplusplus
}
#endif

#endif /* YAZA_CORE_V1_H */
