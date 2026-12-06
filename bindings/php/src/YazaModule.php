<?php

declare(strict_types=1);

namespace Yaza\Core;

use FFI;
use FFI\CData;
use RuntimeException;

/**
 * In-process loader for native `.yz` shared libraries compiled via `yaza build --shared`.
 */
final class YazaModule
{
    private FFI $ffi;
    private ?CData $handle;

    private function __construct(FFI $ffi, CData $handle)
    {
        $this->ffi = $ffi;
        $this->handle = $handle;
    }

    public static function open(string $sharedLibPath, ?string $coreLibPath = null): self
    {
        $ffi = YazaCore::ffi($coreLibPath);
        $handle = $ffi->yaza_core_v1_module_open($sharedLibPath);
        if ($handle === null) {
            throw new RuntimeException('Failed to open compiled YAZA shared module: ' . $sharedLibPath);
        }
        return new self($ffi, $handle);
    }

    public function callRequest(string $fnName, string ...$inputs): string
    {
        if ($this->handle === null) {
            throw new RuntimeException('YazaModule handle is closed.');
        }
        $count = count($inputs);
        $ptrs = null;
        $lens = null;
        $cStrings = [];
        if ($count > 0) {
            $ptrs = $this->ffi->new('char *[' . $count . ']');
            $lens = $this->ffi->new('size_t[' . $count . ']');
            foreach (array_values($inputs) as $i => $input) {
                $len = strlen($input);
                $buf = $this->ffi->new('char[' . max(1, $len + 1) . ']', false);
                if ($len > 0) {
                    FFI::memcpy($buf, $input, $len);
                }
                $buf[$len] = "\0";
                $cStrings[] = $buf;
                $ptrs[$i] = $buf;
                $lens[$i] = $len;
            }
        }
        $outData = $this->ffi->new('char *');
        $outLen = $this->ffi->new('size_t');
        $appStatus = $this->ffi->new('int32_t');
        try {
            $rc = (int)$this->ffi->yaza_core_v1_module_call_request(
                $this->handle,
                $fnName,
                $ptrs,
                $lens,
                $count,
                FFI::addr($outData),
                FFI::addr($outLen),
                FFI::addr($appStatus)
            );
        } finally {
            foreach ($cStrings as $buf) {
                FFI::free($buf);
            }
        }
        $output = YazaCore::consumeOwnedString($this->ffi, FFI::addr($outData), FFI::addr($outLen));
        if ($rc !== 0) {
            $err = $this->ffi->yaza_core_v1_module_last_error($this->handle);
            throw new RuntimeException('YazaModule call failed: ' . ($output !== '' ? $output : ($err ?: 'error ' . $appStatus->cdata)));
        }
        return $output;
    }

    public function callNumber(string $fnName, int ...$args): int
    {
        if ($this->handle === null) {
            throw new RuntimeException('YazaModule handle is closed.');
        }
        $count = count($args);
        $arr = $count > 0 ? $this->ffi->new('int64_t[' . $count . ']') : null;
        foreach (array_values($args) as $i => $val) {
            $arr[$i] = $val;
        }
        $outVal = $this->ffi->new('int64_t');
        $rc = (int)$this->ffi->yaza_core_v1_module_call_number(
            $this->handle,
            $fnName,
            $arr,
            $count,
            FFI::addr($outVal)
        );
        if ($rc !== 0) {
            $err = $this->ffi->yaza_core_v1_module_last_error($this->handle);
            throw new RuntimeException('YazaModule number call failed: ' . ($err ?: 'unknown error'));
        }
        return (int)$outVal->cdata;
    }

    public function close(): void
    {
        if ($this->handle !== null) {
            $this->ffi->yaza_core_v1_module_close($this->handle);
            $this->handle = null;
        }
    }

    public function __destruct()
    {
        $this->close();
    }
}
