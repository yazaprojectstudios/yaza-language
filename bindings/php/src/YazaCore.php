<?php

declare(strict_types=1);

namespace Yaza\Core;

use FFI;
use FFI\CData;
use RuntimeException;

/**
 * Low-level FFI loader for libyaza_core (YAZA Backend Server Core v1 ABI).
 */
final class YazaCore
{
    private static ?FFI $ffi = null;
    private static ?string $loadedPath = null;

    private const CDEF = <<<'CDEF'
typedef struct {
    int32_t allowed;
    int32_t status;
    int64_t remaining;
    int64_t retry_after_ms;
} YazaCoreRateLimitDecisionV1;

typedef struct YazaCoreDbV1 YazaCoreDbV1;
typedef struct YazaCoreModuleV1 YazaCoreModuleV1;

uint32_t yaza_core_v1_abi_version(void);
const char *yaza_core_v1_version(void);
int32_t yaza_core_v1_has_argon2(void);
int32_t yaza_core_v1_has_asymmetric_jwt(void);
void yaza_core_v1_free(void *ptr);

int32_t yaza_core_v1_constant_time_eq(const uint8_t *a, size_t a_len, const uint8_t *b, size_t b_len);

int64_t yaza_core_v1_limiter_create(int64_t capacity, int64_t refill_per_sec, int64_t max_keys);
int64_t yaza_core_v1_limiter_create_shared(const char *shm_name, int64_t capacity, int64_t refill_per_sec, int64_t max_keys);
int32_t yaza_core_v1_limiter_unlink_shared(const char *shm_name);
int32_t yaza_core_v1_limiter_allow(int64_t handle, const char *key, size_t key_len, int64_t cost, YazaCoreRateLimitDecisionV1 *out_decision);
int32_t yaza_core_v1_limiter_destroy(int64_t handle);

int32_t yaza_core_v1_sha256_hex(const uint8_t *data, size_t len, char *out_hex);
int32_t yaza_core_v1_hmac_sha256_hex(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len, char *out_hex);

int32_t yaza_core_v1_jwt_sign_hs256(const char *claims_json, size_t claims_len, const uint8_t *secret, size_t secret_len, char **out_token, size_t *out_token_len);
int32_t yaza_core_v1_jwt_verify_hs256(const char *token, size_t token_len, const uint8_t *secret, size_t secret_len, int64_t now_epoch_sec, int64_t clock_skew_sec, char **out_claims_json, size_t *out_claims_len);
int32_t yaza_core_v1_jwt_verify_asymmetric(const char *token, size_t token_len, const char *key_pem_or_jwk, size_t key_len, const char *expected_alg, int64_t now_epoch_sec, int64_t clock_skew_sec, char **out_claims_json, size_t *out_claims_len);

int32_t yaza_core_v1_webhook_sign_v1(int64_t timestamp_sec, const uint8_t *payload, size_t payload_len, const uint8_t *secret, size_t secret_len, char **out_header, size_t *out_header_len);
int32_t yaza_core_v1_webhook_verify_v1(const char *header, size_t header_len, const uint8_t *payload, size_t payload_len, const uint8_t *secret, size_t secret_len, int64_t now_epoch_sec, int64_t tolerance_sec);

int32_t yaza_core_v1_password_hash(const char *password, size_t password_len, char **out_encoded, size_t *out_encoded_len);
int32_t yaza_core_v1_password_verify(const char *password, size_t password_len, const char *encoded, size_t encoded_len);

int32_t yaza_core_v1_html_escape(const char *input, size_t input_len, char **out_html, size_t *out_html_len);
int32_t yaza_core_v1_canonicalize_path(const char *raw_path, size_t raw_len, char **out_path, size_t *out_path_len);
int32_t yaza_core_v1_ssrf_is_reserved_ip(const char *ip_str, size_t ip_len);

YazaCoreDbV1 *yaza_core_v1_db_open(const char *yazabase_bin, const char *db_dir, const char *db_name);
const char *yaza_core_v1_db_last_error(const YazaCoreDbV1 *db);
int32_t yaza_core_v1_db_query_json(YazaCoreDbV1 *db, const char *sql, size_t sql_len, const char **typed_params, size_t param_count, char **out_json, size_t *out_json_len);
int32_t yaza_core_v1_db_close(YazaCoreDbV1 *db);

YazaCoreModuleV1 *yaza_core_v1_module_open(const char *shared_lib_path);
const char *yaza_core_v1_module_last_error(const YazaCoreModuleV1 *mod);
int32_t yaza_core_v1_module_call_request(YazaCoreModuleV1 *mod, const char *fn_name, const char **inputs, const size_t *input_lens, size_t input_count, char **out_data, size_t *out_len, int32_t *out_app_status);
int32_t yaza_core_v1_module_call_number(YazaCoreModuleV1 *mod, const char *fn_name, const int64_t *args, size_t arg_count, int64_t *out_value);
void yaza_core_v1_module_close(YazaCoreModuleV1 *mod);
CDEF;

    public static function ffi(?string $libraryPath = null): FFI
    {
        if (self::$ffi !== null) {
            return self::$ffi;
        }
        if ($libraryPath === null) {
            try {
                self::$ffi = FFI::scope('yaza_core');
                self::$loadedPath = 'preloaded:yaza_core';
                return self::$ffi;
            } catch (\FFI\Exception $e) {
                // Fall back to runtime FFI::cdef when ffi.enable=true (CLI or enabled INI).
            }
        }
        $resolved = self::resolveLibraryPath($libraryPath);
        self::$ffi = FFI::cdef(self::CDEF, $resolved);
        self::$loadedPath = $resolved;
        return self::$ffi;
    }

    public static function loadedLibraryPath(): ?string
    {
        return self::$loadedPath;
    }

    public static function version(?string $libraryPath = null): string
    {
        return self::ffi($libraryPath)->yaza_core_v1_version();
    }

    public static function hasArgon2(?string $libraryPath = null): bool
    {
        return self::ffi($libraryPath)->yaza_core_v1_has_argon2() === 1;
    }

    public static function hasAsymmetricJwt(?string $libraryPath = null): bool
    {
        return self::ffi($libraryPath)->yaza_core_v1_has_asymmetric_jwt() === 1;
    }

    public static function uint8Buffer(string $bytes, ?FFI $ffi = null): CData
    {
        $instance = $ffi ?? self::ffi();
        $len = strlen($bytes);
        $buf = $instance->new('uint8_t[' . max(1, $len) . ']');
        if ($len > 0) {
            FFI::memcpy($buf, $bytes, $len);
        }
        return $buf;
    }

    public static function consumeOwnedString(FFI $ffi, CData $ptrBox, CData $lenBox): string
    {
        $ptr = $ptrBox[0];
        $len = (int)$lenBox[0];
        if ($ptr === null) {
            return '';
        }
        try {
            return $len > 0 ? FFI::string($ptr, $len) : '';
        } finally {
            $ffi->yaza_core_v1_free($ptr);
        }
    }

    private static function resolveLibraryPath(?string $hint): string
    {
        $ext = PHP_OS_FAMILY === 'Darwin' ? 'dylib' : (PHP_OS_FAMILY === 'Windows' ? 'dll' : 'so');
        $envPath = getenv('YAZA_CORE_LIB');
        $candidates = array_filter([
            $hint,
            is_string($envPath) && $envPath !== '' ? $envPath : null,
            dirname(__DIR__, 3) . '/build/libyaza_core.' . $ext,
            dirname(__DIR__, 3) . '/lib/libyaza_core.' . $ext,
            dirname(__DIR__, 2) . '/build/libyaza_core.' . $ext,
            getcwd() . '/build/libyaza_core.' . $ext,
            (getenv('HOME') ?: '') . '/.yaza/lib/libyaza_core.' . $ext,
            '/usr/local/lib/libyaza_core.' . $ext,
        ]);
        foreach ($candidates as $candidate) {
            if (is_file($candidate)) {
                return $candidate;
            }
        }
        throw new RuntimeException(
            'Could not locate libyaza_core.' . $ext . '; run scripts/build-backend-core.sh or set YAZA_CORE_LIB.'
        );
    }
}
