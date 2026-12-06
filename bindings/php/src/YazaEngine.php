<?php

declare(strict_types=1);

namespace Yaza\Core;

use InvalidArgumentException;
use Yaza\Core\PDO\YazaPDO;

/**
 * Dual-Mode Engine Switcher for PHP & Laravel:
 *  - mode="accelerate": YazaRateLimiter + YazaSecurity + YazaBase native client + YazaModule
 *  - mode="full":       Includes YazaPDO drop-in PDO adapter on top of the core
 */
final class YazaEngine
{
    public string $mode;
    public YazaRateLimiter $limiter;
    public ?YazaBase $db = null;
    public ?YazaPDO $pdo = null;

    private function __construct(string $mode, YazaRateLimiter $limiter, ?YazaBase $db, ?YazaPDO $pdo)
    {
        $this->mode = $mode;
        $this->limiter = $limiter;
        $this->db = $db;
        $this->pdo = $pdo;
    }

    /**
     * @param array{
     *   mode?: 'accelerate'|'full',
     *   db_dir?: string,
     *   db_name?: string,
     *   yazabase_bin?: string|null,
     *   rl_capacity?: int,
     *   rl_refill_per_sec?: int,
     *   rl_max_keys?: int,
     *   rl_shared_name?: string|null
     * } $config
     */
    public static function boot(array $config = []): self
    {
        $mode = $config['mode'] ?? (getenv('YAZA_MODE') ?: 'accelerate');
        if ($mode !== 'accelerate' && $mode !== 'full') {
            throw new InvalidArgumentException("Invalid YazaEngine mode: $mode (expected 'accelerate' or 'full')");
        }
        $shared = $config['rl_shared_name'] ?? (getenv('YAZA_RL_SHARED_NAME') ?: null);
        $limiter = YazaRateLimiter::create(
            (int)($config['rl_capacity'] ?? (getenv('YAZA_RL_CAPACITY') ?: 120)),
            (int)($config['rl_refill_per_sec'] ?? (getenv('YAZA_RL_REFILL_PER_SEC') ?: 20)),
            (int)($config['rl_max_keys'] ?? (getenv('YAZA_RL_MAX_KEYS') ?: 65536)),
            null,
            is_string($shared) && $shared !== '' ? $shared : null
        );
        $db = null;
        $pdo = null;
        $dir = $config['db_dir'] ?? (getenv('YAZABASE_DIR') ?: null);
        $name = $config['db_name'] ?? (getenv('YAZABASE_NAME') ?: 'main');
        $bin = $config['yazabase_bin'] ?? null;

        if (is_string($dir) && $dir !== '') {
            if ($mode === 'full') {
                $opts = $bin !== null ? ['yazabase_bin' => $bin] : [];
                $pdo = new YazaPDO("yaza:dir=$dir;dbname=$name", null, null, $opts);
                $db = $pdo->getNative();
            } else {
                $db = YazaBase::open($dir, $name, $bin);
            }
        }
        return new self($mode, $limiter, $db, $pdo);
    }

    public function close(): void
    {
        if ($this->pdo !== null) {
            $this->pdo->close();
            $this->pdo = null;
            $this->db = null;
        } elseif ($this->db !== null) {
            $this->db->close();
            $this->db = null;
        }
        $this->limiter->close();
    }
}
