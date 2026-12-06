<?php

declare(strict_types=1);

/**
 * Canonical OPcache preload entrypoint for PHP-FPM under `ffi.enable=preload`.
 *
 * Configure in php.ini:
 *   opcache.preload=/path/to/yaza-language/bindings/php/yaza_core_preload.php
 */

$ext = PHP_OS_FAMILY === 'Darwin' ? 'dylib' : (PHP_OS_FAMILY === 'Windows' ? 'dll' : 'so');
$candidates = array_filter([
    getenv('YAZA_CORE_LIB') ?: null,
    dirname(__DIR__, 2) . '/build/libyaza_core.' . $ext,
    dirname(__DIR__, 2) . '/lib/libyaza_core.' . $ext,
    '/usr/local/lib/libyaza_core.' . $ext,
]);

$libPath = null;
foreach ($candidates as $candidate) {
    if (is_file($candidate)) {
        $libPath = $candidate;
        break;
    }
}

if ($libPath !== null && extension_loaded('ffi')) {
    $decl = file_get_contents(__DIR__ . '/yaza_core_ffi.h');
    $header = "#define FFI_SCOPE \"yaza_core\"\n#define FFI_LIB \"" . addslashes($libPath) . "\"\n"
        . preg_replace('/^#define\s+FFI_SCOPE\b.*$/m', '', $decl);
    $tmpHeader = sys_get_temp_dir() . '/yaza_core_preload_' . md5($libPath) . '.h';
    file_put_contents($tmpHeader, $header);
    FFI::load($tmpHeader);
}
