<?php

declare(strict_types=1);

namespace Yaza\Core;

use FFI;
use FFI\CData;
use RuntimeException;

/**
 * Persistent YazaBase SQL database connection via YAZA native core session pool.
 */
final class YazaBase
{
    private FFI $ffi;
    private ?CData $handle;

    private function __construct(FFI $ffi, CData $handle)
    {
        $this->ffi = $ffi;
        $this->handle = $handle;
    }

    public static function open(string $dirPath, string $dbName = 'main', ?string $yazabaseBin = null, ?string $libPath = null): self
    {
        $ffi = YazaCore::ffi($libPath);
        $handle = $ffi->yaza_core_v1_db_open($yazabaseBin, $dirPath, $dbName);
        if ($handle === null) {
            throw new RuntimeException('Failed to open YazaBase core handle.');
        }
        return new self($ffi, $handle);
    }

    private const EXPLICIT_TYPE_REGEX = '/^(boolean|smallint|integer|bigint|double|text|date|uuid|time|timestamp|timestamptz|null|decimal\(\d+,\d+\)):/';

    public static function encodeParam(mixed $val): string
    {
        if ($val === null) {
            return 'null:text';
        }
        if (is_bool($val)) {
            return 'boolean:' . ($val ? 'true' : 'false');
        }
        if (is_int($val)) {
            return ($val >= -2147483648 && $val <= 2147483647)
                ? 'integer:' . $val
                : 'bigint:' . $val;
        }
        if (is_float($val)) {
            return 'double:' . $val;
        }
        $str = (string)$val;
        if (preg_match(self::EXPLICIT_TYPE_REGEX, $str) === 1) {
            return $str;
        }
        return 'text:' . $str;
    }

    /**
     * Execute SQL with native PHP parameters or explicit typed bind parameters
     * (e.g. [42, "Alice"] or ["bigint:42", "text:Alice"]).
     *
     * @param list<mixed> $params
     * @return list<array<string, int|float|bool|string|null>>
     */
    public function query(string $sql, array $params = []): array
    {
        if ($this->handle === null) {
            throw new RuntimeException('YazaBase handle is closed.');
        }
        $count = count($params);
        $paramArr = null;
        $cStrings = [];
        if ($count > 0) {
            $paramArr = $this->ffi->new('char *[' . $count . ']');
            foreach (array_values($params) as $i => $val) {
                $s = self::encodeParam($val);
                $buf = $this->ffi->new('char[' . (strlen($s) + 1) . ']', false);
                if (strlen($s) > 0) {
                    FFI::memcpy($buf, $s, strlen($s));
                }
                $buf[strlen($s)] = "\0";
                $cStrings[] = $buf;
                $paramArr[$i] = $buf;
            }
        }
        $outJson = $this->ffi->new('char *');
        $outLen = $this->ffi->new('size_t');
        try {
            $rc = (int)$this->ffi->yaza_core_v1_db_query_json(
                $this->handle,
                $sql,
                strlen($sql),
                $paramArr,
                $count,
                FFI::addr($outJson),
                FFI::addr($outLen)
            );
        } finally {
            foreach ($cStrings as $buf) {
                FFI::free($buf);
            }
        }
        if ($rc !== 0) {
            $err = $this->ffi->yaza_core_v1_db_last_error($this->handle);
            throw new RuntimeException('YazaBase query failed: ' . ($err ?: 'unknown error'));
        }
        $json = YazaCore::consumeOwnedString($this->ffi, FFI::addr($outJson), FFI::addr($outLen));
        $decoded = json_decode($json, true, 64, JSON_THROW_ON_ERROR);
        return $decoded['rows'] ?? [];
    }

    public function close(): void
    {
        if ($this->handle !== null) {
            $this->ffi->yaza_core_v1_db_close($this->handle);
            $this->handle = null;
        }
    }

    public function __destruct()
    {
        $this->close();
    }
}
