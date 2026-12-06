<?php

declare(strict_types=1);

namespace Yaza\Core\PDO;

use InvalidArgumentException;
use Throwable;

/**
 * PDOStatement-compatible cursor supporting both positional (`?`) and named (`:name`) bindings.
 */
class YazaPDOStatement
{
    private YazaPDO $pdo;
    private string $rawSql;
    private int $fetchMode;
    /** @var array<int|string, mixed> */
    private array $bound = [];
    /** @var list<array<string, int|float|bool|string|null>> */
    private array $rows = [];
    private int $cursor = 0;

    public function __construct(YazaPDO $pdo, string $sql, int $fetchMode = YazaPDO::FETCH_ASSOC)
    {
        $this->pdo = $pdo;
        $this->rawSql = $sql;
        $this->fetchMode = $fetchMode;
    }

    public function setFetchMode(int $mode): bool
    {
        $this->fetchMode = $mode;
        return true;
    }

    public function bindValue(int|string $param, mixed $value, int $type = 0): bool
    {
        $this->bound[$param] = $value;
        return true;
    }

    public function execute(?array $params = null): bool
    {
        $values = $params ?? $this->bound;
        [$rewrittenSql, $positional] = self::compilePlaceholders($this->rawSql, $values);
        try {
            $this->rows = $this->pdo->getNative()->query($rewrittenSql, $positional);
            $this->cursor = 0;
            return true;
        } catch (Throwable $e) {
            $this->pdo->recordError($e->getMessage());
            throw $e;
        }
    }

    public function fetch(?int $mode = null): mixed
    {
        if ($this->cursor >= count($this->rows)) {
            return false;
        }
        $row = $this->rows[$this->cursor++];
        return $this->formatRow($row, $mode ?? $this->fetchMode);
    }

    /**
     * @return list<mixed>
     */
    public function fetchAll(?int $mode = null): array
    {
        $m = $mode ?? $this->fetchMode;
        $out = [];
        while ($this->cursor < count($this->rows)) {
            $out[] = $this->formatRow($this->rows[$this->cursor++], $m);
        }
        return $out;
    }

    public function fetchColumn(int $column = 0): mixed
    {
        $row = $this->fetch(YazaPDO::FETCH_NUM);
        if ($row === false) {
            return false;
        }
        return $row[$column] ?? false;
    }

    public function rowCount(): int
    {
        return count($this->rows);
    }

    public function columnCount(): int
    {
        return count($this->rows) > 0 ? count($this->rows[0]) : 0;
    }

    /**
     * Rewrite unquoted `:named` parameters to positional `?` for YazaBase, preserving exact
     * occurrence order and respecting single/double-quoted string literals.
     *
     * @param array<int|string, mixed> $params
     * @return array{0: string, 1: list<mixed>}
     */
    private static function compilePlaceholders(string $sql, array $params): array
    {
        $hasNamed = false;
        foreach (array_keys($params) as $k) {
            if (is_string($k)) {
                $hasNamed = true;
                break;
            }
        }
        if (!$hasNamed) {
            ksort($params);
            return [$sql, array_values($params)];
        }

        $out = '';
        $positional = [];
        $len = strlen($sql);
        $i = 0;
        $inSingle = false;
        $inDouble = false;

        while ($i < $len) {
            $ch = $sql[$i];
            if ($ch === "'" && !$inDouble) {
                $out .= $ch;
                if ($inSingle && $i + 1 < $len && $sql[$i + 1] === "'") {
                    $out .= "'";
                    $i += 2;
                    continue;
                }
                $inSingle = !$inSingle;
                $i++;
            } elseif ($ch === '"' && !$inSingle) {
                $inDouble = !$inDouble;
                $out .= $ch;
                $i++;
            } elseif (!$inSingle && !$inDouble && $ch === ':' && $i + 1 < $len && ctype_alpha($sql[$i + 1])) {
                $j = $i + 1;
                while ($j < $len && (ctype_alnum($sql[$j]) || $sql[$j] === '_')) {
                    $j++;
                }
                $name = substr($sql, $i + 1, $j - $i - 1);
                if (array_key_exists(':' . $name, $params)) {
                    $positional[] = $params[':' . $name];
                } elseif (array_key_exists($name, $params)) {
                    $positional[] = $params[$name];
                } else {
                    throw new InvalidArgumentException("Missing named SQL parameter: :$name");
                }
                $out .= '?';
                $i = $j;
            } else {
                $out .= $ch;
                $i++;
            }
        }
        return [$out, $positional];
    }

    /**
     * @param array<string, int|float|bool|string|null> $row
     */
    private function formatRow(array $row, int $mode): mixed
    {
        if ($mode === YazaPDO::FETCH_NUM) {
            return array_values($row);
        }
        if ($mode === YazaPDO::FETCH_BOTH) {
            return array_merge(array_values($row), $row);
        }
        if ($mode === YazaPDO::FETCH_OBJ) {
            return (object)$row;
        }
        if ($mode === YazaPDO::FETCH_COLUMN) {
            $vals = array_values($row);
            return $vals[0] ?? null;
        }
        return $row;
    }
}
