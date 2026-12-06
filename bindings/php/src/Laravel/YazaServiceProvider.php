<?php

declare(strict_types=1);

namespace Yaza\Core\Laravel;

use Yaza\Core\YazaBase;
use Yaza\Core\YazaRateLimiter;

/**
 * Laravel Service Provider wiring YazaRateLimiter & YazaBase singletons into the container.
 */
class YazaServiceProvider
{
    /** @var object|null */
    protected $app;

    public function __construct($app = null)
    {
        $this->app = $app;
    }

    public function register(): void
    {
        if (!is_object($this->app) || !method_exists($this->app, 'singleton')) {
            return;
        }

        $this->app->singleton(YazaRateLimiter::class, function () {
            $capacity = (int)(getenv('YAZA_RL_CAPACITY') ?: 120);
            $refill = (int)(getenv('YAZA_RL_REFILL_PER_SEC') ?: 20);
            $maxKeys = (int)(getenv('YAZA_RL_MAX_KEYS') ?: 65536);
            return YazaRateLimiter::create($capacity, $refill, $maxKeys);
        });

        $this->app->singleton(YazaBase::class, function () {
            $dir = getenv('YAZABASE_DIR') ?: './storage/yazabase';
            $name = getenv('YAZABASE_NAME') ?: 'app';
            return YazaBase::open($dir, $name);
        });
    }

    public function boot(): void
    {
        // Native FFI library is lazily initialized on first YazaCore call.
    }
}
