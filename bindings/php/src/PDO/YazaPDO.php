<?php

declare(strict_types=1);

namespace Yaza\Core\PDO;

use RuntimeException;
use Throwable;
use Yaza\Core\YazaBase;

/**
 * PDO-compatible drop-in database connection backed by YazaBase's native session pool
 * (for Mode 2: Full Engine Replacement in PHP & Laravel applications).
 */
class YazaPDO
{
    public const FETCH_ASSOC = 2;
    public const FETCH_NUM = 3;
    public const FETCH_BOTH = 4;
    public const FETCH_OBJ = 5;
    public const FETCH_COLUMN = 7;

    public const PARAM_NULL = 0;
    public const PARAM_INT = 1;
    public const PARAM_STR = 2;
    public const PARAM_BOOL = 5;

    private YazaBase $db;
    private bool $inTransaction = false;
    private int $defaultFetchMode = self::FETCH_ASSOC;
    private string $lastErrorCode = '00000';
    /** @var array{0: string, 1: int|null, 2: string|null} */
    private array $lastErrorInfo = ['00000', null, null];

    public function __construct(string $dsn, ?string $username = null, ?string $password = null, array $options = [])
    {
        [$dir, $dbName, $bin] = self::parseDsn($dsn, $options);
        $this->db = YazaBase::open($dir, $dbName, $bin);
    }

    /**
     * @return array{0: string, 1: string, 2: string|null}
     */
    private static function parseDsn(string $dsn, array $options): array
    {
        $bin = isset($options['yazabase_bin']) ? (string)$options['yazabase_bin'] : null;
        if (str_starts_with($dsn, 'yaza:') || str_starts_with($dsn, 'yazabase:')) {
            $body = preg_replace('/^(yaza|yazabase):/', '', $dsn) ?? '';
            $dir = './yazabase_data';
            $dbName = 'main';
            foreach (explode(';', $body) as $part) {
                $part = trim($part);
                if ($part === '' || !str_contains($part, '=')) {
                    if ($part !== '') {
                        $dir = $part;
                    }
                    continue;
                }
                [$k, $v] = explode('=', $part, 2);
                $k = strtolower(trim($k));
                $v = trim($v);
                if ($k === 'dir' || $k === 'path' || $k === 'host') {
                    $dir = $v;
                } elseif ($k === 'dbname' || $k === 'db') {
                    $dbName = $v;
                } elseif ($k === 'bin') {
                    $bin = $v;
                }
            }
            return [$dir, $dbName, $bin];
        }
        return [$dsn !== '' ? $dsn : './yazabase_data', (string)($options['dbname'] ?? 'main'), $bin];
    }

    public function getNative(): YazaBase
    {
        return $this->db;
    }

    public function prepare(string $query, array $options = []): YazaPDOStatement
    {
        return new YazaPDOStatement($this, $query, $this->defaultFetchMode);
    }

    public function query(string $query, ?int $fetchMode = null): YazaPDOStatement
    {
        $stmt = $this->prepare($query);
        $stmt->execute();
        if ($fetchMode !== null) {
            $stmt->setFetchMode($fetchMode);
        }
        return $stmt;
    }

    public function exec(string $statement): int|false
    {
        try {
            $this->lastErrorCode = '00000';
            $this->lastErrorInfo = ['00000', null, null];
            $rows = $this->db->query($statement);
            return count($rows);
        } catch (Throwable $e) {
            $this->recordError($e->getMessage());
            return false;
        }
    }

    public function beginTransaction(): bool
    {
        if ($this->inTransaction) {
            throw new RuntimeException('There is already an active transaction');
        }
        $this->db->query('BEGIN TRANSACTION;');
        $this->inTransaction = true;
        return true;
    }

    public function commit(): bool
    {
        if (!$this->inTransaction) {
            throw new RuntimeException('There is no active transaction');
        }
        $this->db->query('COMMIT;');
        $this->inTransaction = false;
        return true;
    }

    public function rollBack(): bool
    {
        if (!$this->inTransaction) {
            throw new RuntimeException('There is no active transaction');
        }
        $this->db->query('ROLLBACK;');
        $this->inTransaction = false;
        return true;
    }

    public function inTransaction(): bool
    {
        return $this->inTransaction;
    }

    public function errorCode(): string
    {
        return $this->lastErrorCode;
    }

    public function errorInfo(): array
    {
        return $this->lastErrorInfo;
    }

    public function close(): void
    {
        $this->db->close();
    }

    public function recordError(string $message): void
    {
        $this->lastErrorCode = 'HY000';
        $this->lastErrorInfo = ['HY000', 1, $message];
    }
}
