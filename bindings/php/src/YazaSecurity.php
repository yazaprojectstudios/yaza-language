<?php

declare(strict_types=1);

namespace Yaza\Core;

use FFI;
use InvalidArgumentException;
use JsonException;
use RuntimeException;

/**
 * Constant-time cryptography, strict HS256 JWT, anti-replay webhooks, Argon2id, XSS escaping,
 * path canonicalization, and SSRF IP validation via YAZA C core.
 */
final class YazaSecurity
{
    public static function sha256Hex(string $data, ?string $libPath = null): string
    {
        $ffi = YazaCore::ffi($libPath);
        $in = YazaCore::uint8Buffer($data);
        $hex = $ffi->new('char[65]');
        $rc = (int)$ffi->yaza_core_v1_sha256_hex($in, strlen($data), $hex);
        if ($rc !== 0) {
            throw new RuntimeException('SHA-256 hashing failed.');
        }
        return FFI::string($hex, 64);
    }

    public static function hmacSha256Hex(string $key, string $message, ?string $libPath = null): string
    {
        $ffi = YazaCore::ffi($libPath);
        $k = YazaCore::uint8Buffer($key);
        $m = YazaCore::uint8Buffer($message);
        $hex = $ffi->new('char[65]');
        $rc = (int)$ffi->yaza_core_v1_hmac_sha256_hex($k, strlen($key), $m, strlen($message), $hex);
        if ($rc !== 0) {
            throw new RuntimeException('HMAC-SHA-256 computation failed.');
        }
        return FFI::string($hex, 64);
    }

    public static function constantTimeEquals(string $a, string $b, ?string $libPath = null): bool
    {
        $ffi = YazaCore::ffi($libPath);
        return (int)$ffi->yaza_core_v1_constant_time_eq(
            YazaCore::uint8Buffer($a),
            strlen($a),
            YazaCore::uint8Buffer($b),
            strlen($b)
        ) === 1;
    }

    /**
     * @param array<string, mixed> $claims
     */
    public static function jwtSignHs256(array $claims, string $secret, ?string $libPath = null): string
    {
        try {
            $json = json_encode($claims, JSON_THROW_ON_ERROR | JSON_UNESCAPED_SLASHES);
        } catch (JsonException $e) {
            throw new InvalidArgumentException('Invalid JWT claims array: ' . $e->getMessage(), 0, $e);
        }
        $ffi = YazaCore::ffi($libPath);
        $outTok = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_jwt_sign_hs256(
            $json,
            strlen($json),
            YazaCore::uint8Buffer($secret),
            strlen($secret),
            FFI::addr($outTok),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('JWT signing failed.');
        }
        return YazaCore::consumeOwnedString($ffi, FFI::addr($outTok), FFI::addr($outLen));
    }

    /**
     * @return array<string, mixed>
     */
    public static function jwtVerifyHs256(
        string $token,
        string $secret,
        int $clockSkewSec = 0,
        ?int $nowEpochSec = null,
        ?string $libPath = null
    ): array {
        $ffi = YazaCore::ffi($libPath);
        $outClaims = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_jwt_verify_hs256(
            $token,
            strlen($token),
            YazaCore::uint8Buffer($secret),
            strlen($secret),
            $nowEpochSec ?? time(),
            $clockSkewSec,
            FFI::addr($outClaims),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('Invalid, tampered, or expired JWT token.');
        }
        $json = YazaCore::consumeOwnedString($ffi, FFI::addr($outClaims), FFI::addr($outLen));
        $decoded = json_decode($json, true, 64, JSON_THROW_ON_ERROR);
        if (!is_array($decoded)) {
            throw new RuntimeException('Decoded JWT claims must be a JSON object.');
        }
        return $decoded;
    }

    public static function hasAsymmetricJwt(?string $libPath = null): bool
    {
        return YazaCore::hasAsymmetricJwt($libPath);
    }

    /**
     * Verify asymmetric JWT (RS256, ES256, EdDSA) using PEM public key or JWK object/JSON.
     *
     * @param string|array<string, mixed> $publicKeyOrJwk
     * @return array<string, mixed>
     */
    public static function jwtVerifyAsymmetric(
        string $token,
        string|array $publicKeyOrJwk,
        string $expectedAlg = 'RS256',
        int $clockSkewSec = 0,
        ?int $nowEpochSec = null,
        ?string $libPath = null
    ): array {
        $keyStr = is_array($publicKeyOrJwk)
            ? json_encode($publicKeyOrJwk, JSON_THROW_ON_ERROR | JSON_UNESCAPED_SLASHES)
            : $publicKeyOrJwk;
        $ffi = YazaCore::ffi($libPath);
        $outClaims = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_jwt_verify_asymmetric(
            $token,
            strlen($token),
            $keyStr,
            strlen($keyStr),
            $expectedAlg,
            $nowEpochSec ?? time(),
            $clockSkewSec,
            FFI::addr($outClaims),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('Invalid, tampered, or expired asymmetric JWT token.');
        }
        $json = YazaCore::consumeOwnedString($ffi, FFI::addr($outClaims), FFI::addr($outLen));
        $decoded = json_decode($json, true, 64, JSON_THROW_ON_ERROR);
        if (!is_array($decoded)) {
            throw new RuntimeException('Decoded JWT claims must be a JSON object.');
        }
        return $decoded;
    }

    public static function webhookSignV1(
        string $payload,
        string $secret,
        ?int $timestampSec = null,
        ?string $libPath = null
    ): string {
        $ffi = YazaCore::ffi($libPath);
        $outHdr = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_webhook_sign_v1(
            $timestampSec ?? time(),
            YazaCore::uint8Buffer($payload),
            strlen($payload),
            YazaCore::uint8Buffer($secret),
            strlen($secret),
            FFI::addr($outHdr),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('Webhook signing failed.');
        }
        return YazaCore::consumeOwnedString($ffi, FFI::addr($outHdr), FFI::addr($outLen));
    }

    public static function webhookVerifyV1(
        string $header,
        string $payload,
        string $secret,
        int $toleranceSec = 300,
        ?int $nowEpochSec = null,
        ?string $libPath = null
    ): bool {
        $ffi = YazaCore::ffi($libPath);
        return (int)$ffi->yaza_core_v1_webhook_verify_v1(
            $header,
            strlen($header),
            YazaCore::uint8Buffer($payload),
            strlen($payload),
            YazaCore::uint8Buffer($secret),
            strlen($secret),
            $nowEpochSec ?? time(),
            $toleranceSec
        ) === 0;
    }

    public static function passwordHash(string $password, ?string $libPath = null): string
    {
        $ffi = YazaCore::ffi($libPath);
        $outHash = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_password_hash(
            $password,
            strlen($password),
            FFI::addr($outHash),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('Password hashing failed.');
        }
        return YazaCore::consumeOwnedString($ffi, FFI::addr($outHash), FFI::addr($outLen));
    }

    public static function passwordVerify(string $password, string $encoded, ?string $libPath = null): bool
    {
        $ffi = YazaCore::ffi($libPath);
        return (int)$ffi->yaza_core_v1_password_verify(
            $password,
            strlen($password),
            $encoded,
            strlen($encoded)
        ) === 0;
    }

    public static function htmlEscape(string $input, ?string $libPath = null): string
    {
        $ffi = YazaCore::ffi($libPath);
        $outHtml = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_html_escape(
            $input,
            strlen($input),
            FFI::addr($outHtml),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('HTML escaping failed.');
        }
        return YazaCore::consumeOwnedString($ffi, FFI::addr($outHtml), FFI::addr($outLen));
    }

    public static function canonicalizePath(string $rawPath, ?string $libPath = null): string
    {
        $ffi = YazaCore::ffi($libPath);
        $outPath = $ffi->new('char *');
        $outLen = $ffi->new('size_t');
        $rc = (int)$ffi->yaza_core_v1_canonicalize_path(
            $rawPath,
            strlen($rawPath),
            FFI::addr($outPath),
            FFI::addr($outLen)
        );
        if ($rc !== 0) {
            throw new RuntimeException('Path traversal or invalid escape sequence rejected.');
        }
        return YazaCore::consumeOwnedString($ffi, FFI::addr($outPath), FFI::addr($outLen));
    }

    public static function isReservedIp(string $ipAddress, ?string $libPath = null): bool
    {
        $ffi = YazaCore::ffi($libPath);
        $rc = (int)$ffi->yaza_core_v1_ssrf_is_reserved_ip($ipAddress, strlen($ipAddress));
        if ($rc === -1) {
            throw new InvalidArgumentException('Invalid IP address format.');
        }
        return $rc === 1;
    }
}
