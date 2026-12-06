<?php

declare(strict_types=1);

namespace Yaza\Core;

use FFI;
use InvalidArgumentException;
use RuntimeException;

/**
 * 64-shard thread-safe native LRU token-bucket rate limiter backed by YAZA C core.
 */
final class YazaRateLimiter
{
    private FFI $ffi;
    private int $handle;

    private function __construct(FFI $ffi, int $handle)
    {
        $this->ffi = $ffi;
        $this->handle = $handle;
    }

    public static function create(
        int $capacity,
        int $refillPerSec,
        int $maxKeys = 65536,
        ?string $libPath = null,
        ?string $sharedName = null
    ): self {
        $ffi = YazaCore::ffi($libPath);
        if ($sharedName !== null && $sharedName !== '') {
            $handle = (int)$ffi->yaza_core_v1_limiter_create_shared($sharedName, $capacity, $refillPerSec, $maxKeys);
        } else {
            $handle = (int)$ffi->yaza_core_v1_limiter_create($capacity, $refillPerSec, $maxKeys);
        }
        if ($handle <= 0) {
            throw new InvalidArgumentException('Failed to create YazaRateLimiter with provided parameters.');
        }
        return new self($ffi, $handle);
    }

    public static function unlinkShared(string $sharedName, ?string $libPath = null): void
    {
        YazaCore::ffi($libPath)->yaza_core_v1_limiter_unlink_shared($sharedName);
    }

    /**
     * @return array{allowed: bool, remaining: int, retry_after_ms: int}
     */
    public function allow(string $key, int $cost = 1): array
    {
        if ($this->handle <= 0) {
            throw new RuntimeException('YazaRateLimiter handle is closed.');
        }
        $decision = $this->ffi->new('YazaCoreRateLimitDecisionV1');
        $rc = (int)$this->ffi->yaza_core_v1_limiter_allow(
            $this->handle,
            $key,
            strlen($key),
            $cost,
            FFI::addr($decision)
        );
        if ($rc === -1) {
            throw new InvalidArgumentException('Invalid key or cost passed to YazaRateLimiter::allow.');
        }
        return [
            'allowed' => (int)$decision->allowed === 1,
            'remaining' => (int)$decision->remaining,
            'retry_after_ms' => (int)$decision->retry_after_ms,
        ];
    }

    public function close(): void
    {
        if ($this->handle > 0) {
            $this->ffi->yaza_core_v1_limiter_destroy($this->handle);
            $this->handle = 0;
        }
    }

    public function __destruct()
    {
        $this->close();
    }
}
