#define _POSIX_C_SOURCE 200809L
#define NAPI_VERSION 8

#include <node_api.h>
#include "yaza_core_v1.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int64_t handle;
    int closed;
} YazaNodeLimiterWrap;

typedef struct {
    YazaCoreDbV1 *db;
} YazaNodeDbWrap;

typedef struct {
    YazaCoreModuleV1 *mod;
} YazaNodeModuleWrap;

static napi_value throw_err(napi_env env, const char *code, const char *msg) {
    napi_throw_error(env, code, msg);
    return NULL;
}

static int get_utf8_alloc(napi_env env, napi_value val, char **out_buf, size_t *out_len) {
    size_t len = 0;
    if (napi_get_value_string_utf8(env, val, NULL, 0, &len) != napi_ok) return 0;
    char *buf = (char *)malloc(len + 1U);
    if (!buf) return 0;
    size_t copied = 0;
    if (napi_get_value_string_utf8(env, val, buf, len + 1U, &copied) != napi_ok) {
        free(buf);
        return 0;
    }
    *out_buf = buf;
    *out_len = copied;
    return 1;
}

static void limiter_finalize(napi_env env, void *data, void *hint) {
    (void)env; (void)hint;
    YazaNodeLimiterWrap *w = (YazaNodeLimiterWrap *)data;
    if (w) {
        if (!w->closed && w->handle > 0) {
            (void)yaza_core_v1_limiter_destroy(w->handle);
            w->closed = 1;
        }
        free(w);
    }
}

static void db_finalize(napi_env env, void *data, void *hint) {
    (void)env; (void)hint;
    YazaNodeDbWrap *w = (YazaNodeDbWrap *)data;
    if (w) {
        if (w->db) {
            (void)yaza_core_v1_db_close(w->db);
            w->db = NULL;
        }
        free(w);
    }
}

static void module_finalize(napi_env env, void *data, void *hint) {
    (void)env; (void)hint;
    YazaNodeModuleWrap *w = (YazaNodeModuleWrap *)data;
    if (w) {
        if (w->mod) {
            yaza_core_v1_module_close(w->mod);
            w->mod = NULL;
        }
        free(w);
    }
}

static napi_value fn_version(napi_env env, napi_callback_info info) {
    (void)info;
    napi_value out;
    napi_create_string_utf8(env, yaza_core_v1_version(), NAPI_AUTO_LENGTH, &out);
    return out;
}

static napi_value fn_has_argon2(napi_env env, napi_callback_info info) {
    (void)info;
    napi_value out;
    napi_get_boolean(env, yaza_core_v1_has_argon2() == 1, &out);
    return out;
}

static napi_value fn_has_asymmetric_jwt(napi_env env, napi_callback_info info) {
    (void)info;
    napi_value out;
    napi_get_boolean(env, yaza_core_v1_has_asymmetric_jwt() == 1, &out);
    return out;
}

static napi_value fn_constant_time_eq(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "constantTimeEquals expects 2 strings");
    }
    char *a = NULL, *b = NULL;
    size_t alen = 0, blen = 0;
    if (!get_utf8_alloc(env, args[0], &a, &alen) || !get_utf8_alloc(env, args[1], &b, &blen)) {
        free(a); free(b);
        return throw_err(env, "EINVAL", "Arguments must be strings");
    }
    int32_t eq = yaza_core_v1_constant_time_eq((const uint8_t *)a, alen, (const uint8_t *)b, blen);
    free(a); free(b);
    napi_value out;
    napi_get_boolean(env, eq == 1, &out);
    return out;
}

static napi_value fn_limiter_create(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 3) {
        return throw_err(env, "EINVAL", "limiterCreate expects (capacity, refillPerSec, maxKeys)");
    }
    int64_t cap = 0, refill = 0, max_keys = 0;
    if (napi_get_value_int64(env, args[0], &cap) != napi_ok ||
        napi_get_value_int64(env, args[1], &refill) != napi_ok ||
        napi_get_value_int64(env, args[2], &max_keys) != napi_ok) {
        return throw_err(env, "EINVAL", "Rate limiter parameters must be integers");
    }
    int64_t h = yaza_core_v1_limiter_create(cap, refill, max_keys);
    if (h <= 0) {
        return throw_err(env, "EINVAL", "Invalid rate limiter bounds");
    }
    YazaNodeLimiterWrap *w = (YazaNodeLimiterWrap *)calloc(1, sizeof(YazaNodeLimiterWrap));
    if (!w) {
        (void)yaza_core_v1_limiter_destroy(h);
        return throw_err(env, "ENOMEM", "Out of memory");
    }
    w->handle = h;
    napi_value ext;
    if (napi_create_external(env, w, limiter_finalize, NULL, &ext) != napi_ok) {
        (void)yaza_core_v1_limiter_destroy(h);
        free(w);
        return throw_err(env, "EINTERNAL", "Failed to wrap limiter handle");
    }
    return ext;
}

static napi_value fn_limiter_create_shared(napi_env env, napi_callback_info info) {
    size_t argc = 4;
    napi_value args[4];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 4) {
        return throw_err(env, "EINVAL", "limiterCreateShared expects (shmName, capacity, refillPerSec, maxKeys)");
    }
    char *shm_name = NULL;
    size_t slen = 0;
    if (!get_utf8_alloc(env, args[0], &shm_name, &slen)) {
        return throw_err(env, "EINVAL", "shmName must be a string");
    }
    int64_t cap = 0, refill = 0, max_keys = 0;
    if (napi_get_value_int64(env, args[1], &cap) != napi_ok ||
        napi_get_value_int64(env, args[2], &refill) != napi_ok ||
        napi_get_value_int64(env, args[3], &max_keys) != napi_ok) {
        free(shm_name);
        return throw_err(env, "EINVAL", "Rate limiter parameters must be integers");
    }
    int64_t h = yaza_core_v1_limiter_create_shared(shm_name, cap, refill, max_keys);
    free(shm_name);
    if (h <= 0) {
        return throw_err(env, "EINVAL", "Failed to create/attach shared memory rate limiter");
    }
    YazaNodeLimiterWrap *w = (YazaNodeLimiterWrap *)calloc(1, sizeof(YazaNodeLimiterWrap));
    if (!w) {
        (void)yaza_core_v1_limiter_destroy(h);
        return throw_err(env, "ENOMEM", "Out of memory");
    }
    w->handle = h;
    napi_value ext;
    if (napi_create_external(env, w, limiter_finalize, NULL, &ext) != napi_ok) {
        (void)yaza_core_v1_limiter_destroy(h);
        free(w);
        return throw_err(env, "EINTERNAL", "Failed to wrap shared limiter handle");
    }
    return ext;
}

static napi_value fn_limiter_unlink_shared(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "limiterUnlinkShared expects (shmName)");
    }
    char *shm_name = NULL;
    size_t slen = 0;
    if (!get_utf8_alloc(env, args[0], &shm_name, &slen)) {
        return throw_err(env, "EINVAL", "shmName must be a string");
    }
    (void)yaza_core_v1_limiter_unlink_shared(shm_name);
    free(shm_name);
    napi_value undef;
    napi_get_undefined(env, &undef);
    return undef;
}

static napi_value fn_limiter_allow(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "limiterAllow expects (handle, key, [cost])");
    }
    YazaNodeLimiterWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) != napi_ok || !w || w->closed || w->handle <= 0) {
        return throw_err(env, "EINVAL", "Rate limiter handle is closed");
    }
    char key_stack[256];
    char *key_heap = NULL;
    const char *key_ptr = key_stack;
    size_t key_len = 0;
    if (napi_get_value_string_utf8(env, args[1], NULL, 0, &key_len) != napi_ok) {
        return throw_err(env, "EINVAL", "Key must be a string");
    }
    if (key_len < sizeof(key_stack)) {
        size_t copied = 0;
        napi_get_value_string_utf8(env, args[1], key_stack, sizeof(key_stack), &copied);
        key_len = copied;
    } else {
        if (!get_utf8_alloc(env, args[1], &key_heap, &key_len)) {
            return throw_err(env, "ENOMEM", "Out of memory");
        }
        key_ptr = key_heap;
    }
    int64_t cost = 1;
    if (argc >= 3) {
        napi_valuetype vt;
        if (napi_typeof(env, args[2], &vt) == napi_ok && vt == napi_number) {
            napi_get_value_int64(env, args[2], &cost);
        }
    }
    YazaCoreRateLimitDecisionV1 dec;
    int32_t rc = yaza_core_v1_limiter_allow(w->handle, key_ptr, key_len, cost, &dec);
    free(key_heap);
    if (rc == YAZA_CORE_ERR_INVALID_ARG) {
        return throw_err(env, "EINVAL", "Invalid rate limiter key or cost");
    }
    napi_value obj, v_allowed, v_rem, v_retry;
    napi_create_object(env, &obj);
    napi_get_boolean(env, dec.allowed == 1, &v_allowed);
    napi_create_int64(env, dec.remaining, &v_rem);
    napi_create_int64(env, dec.retry_after_ms, &v_retry);
    napi_set_named_property(env, obj, "allowed", v_allowed);
    napi_set_named_property(env, obj, "remaining", v_rem);
    napi_set_named_property(env, obj, "retryAfterMs", v_retry);
    return obj;
}

static napi_value fn_limiter_close(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) return NULL;
    YazaNodeLimiterWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) == napi_ok && w && !w->closed && w->handle > 0) {
        (void)yaza_core_v1_limiter_destroy(w->handle);
        w->closed = 1;
        w->handle = 0;
    }
    napi_value undef;
    napi_get_undefined(env, &undef);
    return undef;
}

static napi_value fn_sha256_hex(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "sha256Hex expects (data)");
    }
    char *s = NULL;
    size_t slen = 0;
    if (!get_utf8_alloc(env, args[0], &s, &slen)) return throw_err(env, "EINVAL", "data must be a string");
    char hex[65];
    int32_t rc = yaza_core_v1_sha256_hex((const uint8_t *)s, slen, hex);
    free(s);
    if (rc != YAZA_CORE_OK) return throw_err(env, "EINTERNAL", "SHA-256 failed");
    napi_value out;
    napi_create_string_utf8(env, hex, 64, &out);
    return out;
}

static napi_value fn_hmac_sha256_hex(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "hmacSha256Hex expects (key, message)");
    }
    char *k = NULL, *m = NULL;
    size_t klen = 0, mlen = 0;
    if (!get_utf8_alloc(env, args[0], &k, &klen) || !get_utf8_alloc(env, args[1], &m, &mlen)) {
        free(k); free(m);
        return throw_err(env, "EINVAL", "key and message must be strings");
    }
    char hex[65];
    int32_t rc = yaza_core_v1_hmac_sha256_hex((const uint8_t *)k, klen, (const uint8_t *)m, mlen, hex);
    free(k); free(m);
    if (rc != YAZA_CORE_OK) return throw_err(env, "EINTERNAL", "HMAC-SHA-256 failed");
    napi_value out;
    napi_create_string_utf8(env, hex, 64, &out);
    return out;
}

static napi_value fn_jwt_sign_hs256(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "jwtSignHs256 expects (claimsJson, secret)");
    }
    char *claims = NULL, *secret = NULL;
    size_t clen = 0, slen = 0;
    if (!get_utf8_alloc(env, args[0], &claims, &clen) || !get_utf8_alloc(env, args[1], &secret, &slen)) {
        free(claims); free(secret);
        return throw_err(env, "EINVAL", "claimsJson and secret must be strings");
    }
    char *tok = NULL;
    size_t tlen = 0;
    int32_t rc = yaza_core_v1_jwt_sign_hs256(claims, clen, (const uint8_t *)secret, slen, &tok, &tlen);
    free(claims); free(secret);
    if (rc != YAZA_CORE_OK || !tok) {
        yaza_core_v1_free(tok);
        return throw_err(env, "EINVAL", "Failed to sign HS256 JWT");
    }
    napi_value out;
    napi_create_string_utf8(env, tok, tlen, &out);
    yaza_core_v1_free(tok);
    return out;
}

static napi_value fn_jwt_verify_hs256(napi_env env, napi_callback_info info) {
    size_t argc = 4;
    napi_value args[4];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "jwtVerifyHs256 expects (token, secret, [clockSkewSec], [nowSec])");
    }
    char *tok = NULL, *secret = NULL;
    size_t tlen = 0, slen = 0;
    if (!get_utf8_alloc(env, args[0], &tok, &tlen) || !get_utf8_alloc(env, args[1], &secret, &slen)) {
        free(tok); free(secret);
        return throw_err(env, "EINVAL", "token and secret must be strings");
    }
    int64_t skew = 0, now_sec = 0;
    if (argc >= 3) {
        napi_valuetype vt;
        if (napi_typeof(env, args[2], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[2], &skew);
    }
    if (argc >= 4) {
        napi_valuetype vt;
        if (napi_typeof(env, args[3], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[3], &now_sec);
    }
    char *claims = NULL;
    size_t clen = 0;
    int32_t rc = yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)secret, slen, now_sec, skew, &claims, &clen);
    free(tok); free(secret);
    if (rc != YAZA_CORE_OK || !claims) {
        yaza_core_v1_free(claims);
        return throw_err(env, "EYAZASEC", "Invalid, tampered, or expired JWT token");
    }
    napi_value out;
    napi_create_string_utf8(env, claims, clen, &out);
    yaza_core_v1_free(claims);
    return out;
}

static napi_value fn_jwt_verify_asymmetric(napi_env env, napi_callback_info info) {
    size_t argc = 5;
    napi_value args[5];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 3) {
        return throw_err(env, "EINVAL", "jwtVerifyAsymmetric expects (token, pemOrJwk, expectedAlg, [clockSkewSec], [nowSec])");
    }
    char *tok = NULL, *key = NULL, *alg = NULL;
    size_t tlen = 0, klen = 0, alen = 0;
    if (!get_utf8_alloc(env, args[0], &tok, &tlen) ||
        !get_utf8_alloc(env, args[1], &key, &klen) ||
        !get_utf8_alloc(env, args[2], &alg, &alen)) {
        free(tok); free(key); free(alg);
        return throw_err(env, "EINVAL", "token, key, and expectedAlg must be strings");
    }
    int64_t skew = 0, now_sec = 0;
    if (argc >= 4) {
        napi_valuetype vt;
        if (napi_typeof(env, args[3], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[3], &skew);
    }
    if (argc >= 5) {
        napi_valuetype vt;
        if (napi_typeof(env, args[4], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[4], &now_sec);
    }
    char *claims = NULL;
    size_t clen = 0;
    int32_t rc = yaza_core_v1_jwt_verify_asymmetric(tok, tlen, key, klen, alg, now_sec, skew, &claims, &clen);
    free(tok); free(key); free(alg);
    if (rc != YAZA_CORE_OK || !claims) {
        yaza_core_v1_free(claims);
        return throw_err(env, "EYAZASEC", "Invalid, tampered, or expired asymmetric JWT token");
    }
    napi_value out;
    napi_create_string_utf8(env, claims, clen, &out);
    yaza_core_v1_free(claims);
    return out;
}

static napi_value fn_webhook_sign_v1(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "webhookSignV1 expects (payload, secret, [timestampSec])");
    }
    char *payload = NULL, *secret = NULL;
    size_t plen = 0, slen = 0;
    if (!get_utf8_alloc(env, args[0], &payload, &plen) || !get_utf8_alloc(env, args[1], &secret, &slen)) {
        free(payload); free(secret);
        return throw_err(env, "EINVAL", "payload and secret must be strings");
    }
    int64_t ts = 0;
    if (argc >= 3) {
        napi_valuetype vt;
        if (napi_typeof(env, args[2], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[2], &ts);
    }
    char *hdr = NULL;
    size_t hlen = 0;
    int32_t rc = yaza_core_v1_webhook_sign_v1(ts, (const uint8_t *)payload, plen, (const uint8_t *)secret, slen, &hdr, &hlen);
    free(payload); free(secret);
    if (rc != YAZA_CORE_OK || !hdr) {
        yaza_core_v1_free(hdr);
        return throw_err(env, "EINVAL", "Webhook signing failed");
    }
    napi_value out;
    napi_create_string_utf8(env, hdr, hlen, &out);
    yaza_core_v1_free(hdr);
    return out;
}

static napi_value fn_webhook_verify_v1(napi_env env, napi_callback_info info) {
    size_t argc = 5;
    napi_value args[5];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 3) {
        return throw_err(env, "EINVAL", "webhookVerifyV1 expects (header, payload, secret, [toleranceSec], [nowSec])");
    }
    char *hdr = NULL, *payload = NULL, *secret = NULL;
    size_t hlen = 0, plen = 0, slen = 0;
    if (!get_utf8_alloc(env, args[0], &hdr, &hlen) ||
        !get_utf8_alloc(env, args[1], &payload, &plen) ||
        !get_utf8_alloc(env, args[2], &secret, &slen)) {
        free(hdr); free(payload); free(secret);
        return throw_err(env, "EINVAL", "header, payload, secret must be strings");
    }
    int64_t tol = 300, now_sec = 0;
    if (argc >= 4) {
        napi_valuetype vt;
        if (napi_typeof(env, args[3], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[3], &tol);
    }
    if (argc >= 5) {
        napi_valuetype vt;
        if (napi_typeof(env, args[4], &vt) == napi_ok && vt == napi_number) napi_get_value_int64(env, args[4], &now_sec);
    }
    int32_t rc = yaza_core_v1_webhook_verify_v1(hdr, hlen, (const uint8_t *)payload, plen, (const uint8_t *)secret, slen, now_sec, tol);
    free(hdr); free(payload); free(secret);
    napi_value out;
    napi_get_boolean(env, rc == YAZA_CORE_OK, &out);
    return out;
}

static napi_value fn_password_hash(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "passwordHash expects (password)");
    }
    char *pw = NULL;
    size_t pwlen = 0;
    if (!get_utf8_alloc(env, args[0], &pw, &pwlen)) return throw_err(env, "EINVAL", "password must be a string");
    char *enc = NULL;
    size_t elen = 0;
    int32_t rc = yaza_core_v1_password_hash(pw, pwlen, &enc, &elen);
    free(pw);
    if (rc != YAZA_CORE_OK || !enc) {
        yaza_core_v1_free(enc);
        return throw_err(env, "EYAZASEC", "Password hashing failed");
    }
    napi_value out;
    napi_create_string_utf8(env, enc, elen, &out);
    yaza_core_v1_free(enc);
    return out;
}

static napi_value fn_password_verify(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "passwordVerify expects (password, encodedHash)");
    }
    char *pw = NULL, *enc = NULL;
    size_t pwlen = 0, elen = 0;
    if (!get_utf8_alloc(env, args[0], &pw, &pwlen) || !get_utf8_alloc(env, args[1], &enc, &elen)) {
        free(pw); free(enc);
        return throw_err(env, "EINVAL", "Arguments must be strings");
    }
    int32_t rc = yaza_core_v1_password_verify(pw, pwlen, enc, elen);
    free(pw); free(enc);
    napi_value out;
    napi_get_boolean(env, rc == YAZA_CORE_OK, &out);
    return out;
}

static napi_value fn_html_escape(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "htmlEscape expects (input)");
    }
    char *s = NULL;
    size_t slen = 0;
    if (!get_utf8_alloc(env, args[0], &s, &slen)) return throw_err(env, "EINVAL", "input must be a string");
    char *escaped = NULL;
    size_t elen = 0;
    int32_t rc = yaza_core_v1_html_escape(s, slen, &escaped, &elen);
    free(s);
    if (rc != YAZA_CORE_OK || !escaped) {
        yaza_core_v1_free(escaped);
        return throw_err(env, "ENOMEM", "HTML escape failed");
    }
    napi_value out;
    napi_create_string_utf8(env, escaped, elen, &out);
    yaza_core_v1_free(escaped);
    return out;
}

static napi_value fn_canonicalize_path(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "canonicalizePath expects (rawPath)");
    }
    char *raw = NULL;
    size_t rlen = 0;
    if (!get_utf8_alloc(env, args[0], &raw, &rlen)) return throw_err(env, "EINVAL", "rawPath must be a string");
    char *norm = NULL;
    size_t nlen = 0;
    int32_t rc = yaza_core_v1_canonicalize_path(raw, rlen, &norm, &nlen);
    free(raw);
    if (rc != YAZA_CORE_OK || !norm) {
        yaza_core_v1_free(norm);
        return throw_err(env, "EYAZASEC", "Path traversal or invalid escape rejected");
    }
    napi_value out;
    napi_create_string_utf8(env, norm, nlen, &out);
    yaza_core_v1_free(norm);
    return out;
}

static napi_value fn_is_reserved_ip(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "isReservedIp expects (ipString)");
    }
    char *ip = NULL;
    size_t ilen = 0;
    if (!get_utf8_alloc(env, args[0], &ip, &ilen)) return throw_err(env, "EINVAL", "ipString must be a string");
    int32_t rc = yaza_core_v1_ssrf_is_reserved_ip(ip, ilen);
    free(ip);
    if (rc < 0) return throw_err(env, "EINVAL", "Invalid IP address");
    napi_value out;
    napi_get_boolean(env, rc == 1, &out);
    return out;
}

static napi_value fn_db_open(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "dbOpen expects (dirPath, dbName, [binPath])");
    }
    char *dir = NULL, *name = NULL, *bin = NULL;
    size_t dlen = 0, nlen = 0, blen = 0;
    if (!get_utf8_alloc(env, args[0], &dir, &dlen) || !get_utf8_alloc(env, args[1], &name, &nlen)) {
        free(dir); free(name);
        return throw_err(env, "EINVAL", "dirPath and dbName must be strings");
    }
    if (argc >= 3) {
        napi_valuetype vt;
        if (napi_typeof(env, args[2], &vt) == napi_ok && vt == napi_string) {
            (void)get_utf8_alloc(env, args[2], &bin, &blen);
        }
    }
    YazaCoreDbV1 *db = yaza_core_v1_db_open(bin, dir, name);
    free(dir); free(name); free(bin);
    if (!db) return throw_err(env, "EYAZADB", "Failed to open YazaBase core handle");
    YazaNodeDbWrap *w = (YazaNodeDbWrap *)calloc(1, sizeof(YazaNodeDbWrap));
    if (!w) {
        (void)yaza_core_v1_db_close(db);
        return throw_err(env, "ENOMEM", "Out of memory");
    }
    w->db = db;
    napi_value ext;
    if (napi_create_external(env, w, db_finalize, NULL, &ext) != napi_ok) {
        (void)yaza_core_v1_db_close(db);
        free(w);
        return throw_err(env, "EINTERNAL", "Failed to wrap db handle");
    }
    return ext;
}

static napi_value fn_db_query_json(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "dbQueryJson expects (handle, sql, [typedParamsArray])");
    }
    YazaNodeDbWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) != napi_ok || !w || !w->db) {
        return throw_err(env, "EINVAL", "Database handle is closed");
    }
    char *sql = NULL;
    size_t slen = 0;
    if (!get_utf8_alloc(env, args[1], &sql, &slen)) return throw_err(env, "EINVAL", "sql must be a string");

    uint32_t param_count = 0;
    char **params = NULL;
    if (argc >= 3) {
        bool is_arr = false;
        if (napi_is_array(env, args[2], &is_arr) == napi_ok && is_arr) {
            napi_get_array_length(env, args[2], &param_count);
            if (param_count > 0) {
                params = (char **)calloc(param_count, sizeof(char *));
                if (!params) { free(sql); return throw_err(env, "ENOMEM", "Out of memory"); }
                for (uint32_t i = 0; i < param_count; i++) {
                    napi_value el;
                    size_t elen = 0;
                    napi_get_element(env, args[2], i, &el);
                    if (!get_utf8_alloc(env, el, &params[i], &elen)) {
                        for (uint32_t j = 0; j < i; j++) free(params[j]);
                        free(params); free(sql);
                        return throw_err(env, "EINVAL", "All SQL parameters must be strings");
                    }
                }
            }
        }
    }

    char *json = NULL;
    size_t jlen = 0;
    int32_t rc = yaza_core_v1_db_query_json(
        w->db, sql, slen, (const char *const *)params, (size_t)param_count, &json, &jlen);
    free(sql);
    for (uint32_t i = 0; i < param_count; i++) free(params[i]);
    free(params);

    if (rc != YAZA_CORE_OK || !json) {
        const char *msg = yaza_core_v1_db_last_error(w->db);
        yaza_core_v1_free(json);
        return throw_err(env, "EYAZADB", (msg && msg[0]) ? msg : "YazaBase query failed");
    }
    napi_value out;
    napi_create_string_utf8(env, json, jlen, &out);
    yaza_core_v1_free(json);
    return out;
}

static napi_value fn_db_close(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) return NULL;
    YazaNodeDbWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) == napi_ok && w && w->db) {
        (void)yaza_core_v1_db_close(w->db);
        w->db = NULL;
    }
    napi_value undef;
    napi_get_undefined(env, &undef);
    return undef;
}

static napi_value fn_module_open(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) {
        return throw_err(env, "EINVAL", "moduleOpen expects (sharedLibPath)");
    }
    char *path = NULL;
    size_t plen = 0;
    if (!get_utf8_alloc(env, args[0], &path, &plen)) return throw_err(env, "EINVAL", "path must be a string");
    YazaCoreModuleV1 *mod = yaza_core_v1_module_open(path);
    free(path);
    if (!mod) return throw_err(env, "EYAZAMOD", "Failed to dlopen YAZA shared module");
    YazaNodeModuleWrap *w = (YazaNodeModuleWrap *)calloc(1, sizeof(YazaNodeModuleWrap));
    if (!w) {
        yaza_core_v1_module_close(mod);
        return throw_err(env, "ENOMEM", "Out of memory");
    }
    w->mod = mod;
    napi_value ext;
    if (napi_create_external(env, w, module_finalize, NULL, &ext) != napi_ok) {
        yaza_core_v1_module_close(mod);
        free(w);
        return throw_err(env, "EINTERNAL", "Failed to wrap module handle");
    }
    return ext;
}

static napi_value fn_module_call_request(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "moduleCallRequest expects (modHandle, fnName, [inputsArray])");
    }
    YazaNodeModuleWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) != napi_ok || !w || !w->mod) {
        return throw_err(env, "EINVAL", "Module handle is closed");
    }
    char *fn_name = NULL;
    size_t fnlen = 0;
    if (!get_utf8_alloc(env, args[1], &fn_name, &fnlen)) return throw_err(env, "EINVAL", "fnName must be a string");

    uint32_t icount = 0;
    char **inputs = NULL;
    size_t *ilens = NULL;
    if (argc >= 3) {
        bool is_arr = false;
        if (napi_is_array(env, args[2], &is_arr) == napi_ok && is_arr) {
            napi_get_array_length(env, args[2], &icount);
            if (icount > 0) {
                inputs = (char **)calloc(icount, sizeof(char *));
                ilens = (size_t *)calloc(icount, sizeof(size_t));
                if (!inputs || !ilens) { free(inputs); free(ilens); free(fn_name); return throw_err(env, "ENOMEM", "OOM"); }
                for (uint32_t i = 0; i < icount; i++) {
                    napi_value el;
                    napi_get_element(env, args[2], i, &el);
                    if (!get_utf8_alloc(env, el, &inputs[i], &ilens[i])) {
                        for (uint32_t j = 0; j < i; j++) free(inputs[j]);
                        free(inputs); free(ilens); free(fn_name);
                        return throw_err(env, "EINVAL", "All module inputs must be strings");
                    }
                }
            }
        }
    }
    char *out_data = NULL;
    size_t out_len = 0;
    int32_t app_status = 0;
    int32_t rc = yaza_core_v1_module_call_request(
        w->mod, fn_name, (const char *const *)inputs, ilens, (size_t)icount, &out_data, &out_len, &app_status);
    free(fn_name);
    for (uint32_t i = 0; i < icount; i++) free(inputs[i]);
    free(inputs); free(ilens);
    if (rc != YAZA_CORE_OK) {
        napi_value err_res;
        const char *msg = (out_data && out_data[0]) ? out_data : yaza_core_v1_module_last_error(w->mod);
        napi_create_error(env, NULL, NULL, &err_res);
        yaza_core_v1_free(out_data);
        return throw_err(env, "EYAZAMOD", (msg && msg[0]) ? msg : "Module invocation failed");
    }
    napi_value out;
    napi_create_string_utf8(env, out_data ? out_data : "", out_len, &out);
    yaza_core_v1_free(out_data);
    return out;
}

static napi_value fn_module_call_number(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        return throw_err(env, "EINVAL", "moduleCallNumber expects (modHandle, fnName, [argsArray])");
    }
    YazaNodeModuleWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) != napi_ok || !w || !w->mod) {
        return throw_err(env, "EINVAL", "Module handle is closed");
    }
    char *fn_name = NULL;
    size_t fnlen = 0;
    if (!get_utf8_alloc(env, args[1], &fn_name, &fnlen)) return throw_err(env, "EINVAL", "fnName must be a string");

    uint32_t acount = 0;
    int64_t num_args[6];
    if (argc >= 3) {
        bool is_arr = false;
        if (napi_is_array(env, args[2], &is_arr) == napi_ok && is_arr) {
            napi_get_array_length(env, args[2], &acount);
            if (acount > 6U) { free(fn_name); return throw_err(env, "EINVAL", "At most 6 numeric arguments supported"); }
            for (uint32_t i = 0; i < acount; i++) {
                napi_value el;
                napi_get_element(env, args[2], i, &el);
                if (napi_get_value_int64(env, el, &num_args[i]) != napi_ok) {
                    free(fn_name);
                    return throw_err(env, "EINVAL", "All numeric arguments must be integers");
                }
            }
        }
    }
    int64_t out_val = 0;
    int32_t rc = yaza_core_v1_module_call_number(w->mod, fn_name, num_args, (size_t)acount, &out_val);
    free(fn_name);
    if (rc != YAZA_CORE_OK) {
        return throw_err(env, "EYAZAMOD", yaza_core_v1_module_last_error(w->mod));
    }
    napi_value out;
    napi_create_int64(env, out_val, &out);
    return out;
}

static napi_value fn_module_close(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 1) return NULL;
    YazaNodeModuleWrap *w = NULL;
    if (napi_get_value_external(env, args[0], (void **)&w) == napi_ok && w && w->mod) {
        yaza_core_v1_module_close(w->mod);
        w->mod = NULL;
    }
    napi_value undef;
    napi_get_undefined(env, &undef);
    return undef;
}

static napi_value init_module(napi_env env, napi_value exports) {
    napi_property_descriptor props[] = {
        {"version", NULL, fn_version, NULL, NULL, NULL, napi_default, NULL},
        {"hasArgon2", NULL, fn_has_argon2, NULL, NULL, NULL, napi_default, NULL},
        {"hasAsymmetricJwt", NULL, fn_has_asymmetric_jwt, NULL, NULL, NULL, napi_default, NULL},
        {"constantTimeEquals", NULL, fn_constant_time_eq, NULL, NULL, NULL, napi_default, NULL},
        {"limiterCreate", NULL, fn_limiter_create, NULL, NULL, NULL, napi_default, NULL},
        {"limiterCreateShared", NULL, fn_limiter_create_shared, NULL, NULL, NULL, napi_default, NULL},
        {"limiterUnlinkShared", NULL, fn_limiter_unlink_shared, NULL, NULL, NULL, napi_default, NULL},
        {"limiterAllow", NULL, fn_limiter_allow, NULL, NULL, NULL, napi_default, NULL},
        {"limiterClose", NULL, fn_limiter_close, NULL, NULL, NULL, napi_default, NULL},
        {"sha256Hex", NULL, fn_sha256_hex, NULL, NULL, NULL, napi_default, NULL},
        {"hmacSha256Hex", NULL, fn_hmac_sha256_hex, NULL, NULL, NULL, napi_default, NULL},
        {"jwtSignHs256", NULL, fn_jwt_sign_hs256, NULL, NULL, NULL, napi_default, NULL},
        {"jwtVerifyHs256", NULL, fn_jwt_verify_hs256, NULL, NULL, NULL, napi_default, NULL},
        {"jwtVerifyAsymmetric", NULL, fn_jwt_verify_asymmetric, NULL, NULL, NULL, napi_default, NULL},
        {"webhookSignV1", NULL, fn_webhook_sign_v1, NULL, NULL, NULL, napi_default, NULL},
        {"webhookVerifyV1", NULL, fn_webhook_verify_v1, NULL, NULL, NULL, napi_default, NULL},
        {"passwordHash", NULL, fn_password_hash, NULL, NULL, NULL, napi_default, NULL},
        {"passwordVerify", NULL, fn_password_verify, NULL, NULL, NULL, napi_default, NULL},
        {"htmlEscape", NULL, fn_html_escape, NULL, NULL, NULL, napi_default, NULL},
        {"canonicalizePath", NULL, fn_canonicalize_path, NULL, NULL, NULL, napi_default, NULL},
        {"isReservedIp", NULL, fn_is_reserved_ip, NULL, NULL, NULL, napi_default, NULL},
        {"dbOpen", NULL, fn_db_open, NULL, NULL, NULL, napi_default, NULL},
        {"dbQueryJson", NULL, fn_db_query_json, NULL, NULL, NULL, napi_default, NULL},
        {"dbClose", NULL, fn_db_close, NULL, NULL, NULL, napi_default, NULL},
        {"moduleOpen", NULL, fn_module_open, NULL, NULL, NULL, napi_default, NULL},
        {"moduleCallRequest", NULL, fn_module_call_request, NULL, NULL, NULL, napi_default, NULL},
        {"moduleCallNumber", NULL, fn_module_call_number, NULL, NULL, NULL, napi_default, NULL},
        {"moduleClose", NULL, fn_module_close, NULL, NULL, NULL, napi_default, NULL},
    };
    napi_define_properties(env, exports, sizeof(props) / sizeof(props[0]), props);
    return exports;
}

NAPI_MODULE(NODE_GYP_MODULE_NAME, init_module)
