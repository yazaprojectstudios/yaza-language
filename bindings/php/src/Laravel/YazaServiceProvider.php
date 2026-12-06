<?php

declare(strict_types=1);

namespace Yaza\Core\Laravel;

use Yaza\Core\PDO\YazaPDO;
use Yaza\Core\YazaBase;
use Yaza\Core\YazaRateLimiter;

/**
 * Laravel Service Provider wiring YAZA in either:
 *  - YAZA_MODE=accelerate (RateLimiter + Security + YazaBase client)
 *  - YAZA_MODE=full       (+ YazaPDO & Laravel 'yazabase' DB extension)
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
            $shared = getenv('YAZA_RL_SHARED_NAME');
            return YazaRateLimiter::create($capacity, $refill, $maxKeys, null, is_string($shared) && $shared !== '' ? $shared : null);
        });

        $this->app->singleton(YazaBase::class, function () {
            $dir = getenv('YAZABASE_DIR') ?: './storage/yazabase';
            $name = getenv('YAZABASE_NAME') ?: 'app';
            return YazaBase::open($dir, $name);
        });

        $mode = getenv('YAZA_MODE') ?: 'accelerate';
        if ($mode === 'full') {
            $this->app->singleton(YazaPDO::class, function () {
                $dir = getenv('YAZABASE_DIR') ?: './storage/yazabase';
                $name = getenv('YAZABASE_NAME') ?: 'app';
                return new YazaPDO("yaza:dir=$dir;dbname=$name");
            });
        }
    }

    public function boot(): void
    {
        $mode = getenv('YAZA_MODE') ?: 'accelerate';
        if ($mode === 'full' && is_object($this->app) && method_exists($this->app, 'resolved') && $this->app->resolved('db')) {
            $dbManager = $this->app->make('db');
            if (is_object($dbManager) && method_exists($dbManager, 'extend')) {
                $dbManager->extend('yazabase', function (array $config, string $name) {
                    $dir = (string)($config['dir'] ?? './storage/yazabase');
                    $dbName = (string)($config['database'] ?? $name);
                    return new YazaPDO("yaza:dir=$dir;dbname=$dbName");
                });
            }
        }
    }
}
