<?php

declare(strict_types=1);

require_once __DIR__ . '/../src/YazaCore.php';
require_once __DIR__ . '/../src/YazaRateLimiter.php';
require_once __DIR__ . '/../src/YazaSecurity.php';
require_once __DIR__ . '/../src/YazaBase.php';
require_once __DIR__ . '/../src/YazaModule.php';
require_once __DIR__ . '/../src/PDO/YazaPDO.php';
require_once __DIR__ . '/../src/PDO/YazaPDOStatement.php';
require_once __DIR__ . '/../src/YazaEngine.php';
require_once __DIR__ . '/../src/Laravel/YazaServiceProvider.php';
require_once __DIR__ . '/../src/Laravel/Middleware/YazaRateLimit.php';
require_once __DIR__ . '/../src/Laravel/Middleware/YazaJwtAuth.php';

use Yaza\Core\Laravel\Middleware\YazaJwtAuth;
use Yaza\Core\Laravel\Middleware\YazaRateLimit;
use Yaza\Core\PDO\YazaPDO;
use Yaza\Core\YazaBase;
use Yaza\Core\YazaCore;
use Yaza\Core\YazaEngine;
use Yaza\Core\YazaRateLimiter;
use Yaza\Core\YazaSecurity;

function assertTrue(bool $cond, string $msg): void
{
    if (!$cond) {
        fwrite(STDERR, "Assertion failed: $msg\n");
        exit(1);
    }
}

echo "Testing YAZA PHP/Laravel FFI Core (v" . YazaCore::version() . ", argon2=" . (YazaCore::hasArgon2() ? 'true' : 'false') . ")...\n";

// 1. Rate Limiter
$limiter = YazaRateLimiter::create(2, 1, 512);
assertTrue($limiter->allow('tenant:1')['allowed'] === true, '1st token allowed');
assertTrue($limiter->allow('tenant:1')['allowed'] === true, '2nd token allowed');
$blocked = $limiter->allow('tenant:1');
assertTrue($blocked['allowed'] === false && $blocked['retry_after_ms'] >= 1, '3rd token blocked with retry');
$limiter->close();

// 2. Security primitives
$now = time();
$jwt = YazaSecurity::jwtSignHs256(['sub' => 'laravel-user-7', 'exp' => $now + 120], 'laravel-secret');
$claims = YazaSecurity::jwtVerifyHs256($jwt, 'laravel-secret', 5, $now);
assertTrue($claims['sub'] === 'laravel-user-7', 'JWT sub verified');

$threw = false;
try {
    YazaSecurity::jwtVerifyHs256('eyJhbGciOiJub25lIn0.eyJzdWIiOiIxIn0.abc', 'laravel-secret', 5, $now);
} catch (RuntimeException $e) {
    $threw = true;
}
assertTrue($threw, 'alg=none JWT must throw');

$hdr = YazaSecurity::webhookSignV1('{"order":99}', 'wh_php_secret', $now);
assertTrue(YazaSecurity::webhookVerifyV1($hdr, '{"order":99}', 'wh_php_secret', 60, $now), 'valid webhook passes');
assertTrue(!YazaSecurity::webhookVerifyV1($hdr, '{"order":100}', 'wh_php_secret', 60, $now), 'tampered webhook fails');

$pwHash = YazaSecurity::passwordHash('laravel-secret-pw');
assertTrue(YazaSecurity::passwordVerify('laravel-secret-pw', $pwHash), 'password verify ok');
assertTrue(!YazaSecurity::passwordVerify('bad-pw', $pwHash), 'wrong password rejected');

assertTrue(YazaSecurity::htmlEscape('<b>"hi"</b>') === '&lt;b&gt;&quot;hi&quot;&lt;&#x2F;b&gt;', 'HTML escape matches');
assertTrue(YazaSecurity::canonicalizePath('/api//v1/./posts') === '/api/v1/posts', 'path canonicalized');
assertTrue(YazaSecurity::isReservedIp('192.168.1.10') === true, 'private IP flagged');
assertTrue(YazaSecurity::isReservedIp('8.8.4.4') === false, 'public IP allowed');

// 3. Duck-typed Laravel middleware checks
$rlMw = new YazaRateLimit(YazaRateLimiter::create(1, 1, 128));
$req = new class {
    public string $ip = '10.1.1.1';
    public string $path = '/checkout';
    public ?array $yazaClaims = null;
    public function ip(): string { return $this->ip; }
    public function path(): string { return $this->path; }
    public function header(string $k, string $d = ''): string { return $d; }
};
$res1 = $rlMw->handle($req, fn ($r) => ['status' => 200, 'body' => 'ok']);
$res2 = $rlMw->handle($req, fn ($r) => ['status' => 200, 'body' => 'ok']);
assertTrue(($res1['status'] ?? 0) === 200 && ($res2['status'] ?? 0) === 429, 'Laravel rate limit middleware enforces 429');

putenv('YAZA_JWT_SECRET=laravel-secret');
$jwtMw = new YazaJwtAuth('laravel-secret');
$reqAuthed = new class($jwt) {
    private string $tok;
    public ?array $yazaClaims = null;
    public function __construct(string $tok) { $this->tok = $tok; }
    public function header(string $k, string $d = ''): string {
        return strtolower($k) === 'authorization' ? 'Bearer ' . $this->tok : $d;
    }
};
$jwtRes = $jwtMw->handle($reqAuthed, fn ($r) => ['status' => 200, 'claims' => $r->yazaClaims]);
assertTrue(($jwtRes['status'] ?? 0) === 200 && ($jwtRes['claims']['sub'] ?? '') === 'laravel-user-7', 'Laravel JWT middleware passes claims');

// 4. Persistent YazaBase SQL
$dbDir = '/tmp/yazabase_php_test';
if (is_dir($dbDir)) {
    array_map('unlink', glob("$dbDir/*") ?: []);
    @rmdir($dbDir);
}
$db = YazaBase::open($dbDir, 'main', dirname(__DIR__, 3) . '/build/yazabase-cli');
$db->query('CREATE TABLE tasks (id integer primary key, label text);');
$db->query('INSERT INTO tasks VALUES (?, ?);', [1, 'https://laravel.yaza:8080/tasks']);
$rows = $db->query('SELECT * FROM tasks WHERE id = ?;', [1]);
assertTrue(count($rows) === 1 && $rows[0]['label'] === 'https://laravel.yaza:8080/tasks', 'YazaBase auto-typed param query from PHP FFI works');
assertTrue($rows[0]['id'] === 1, 'Typed integer column decoded as PHP int');
$db->query('CREATE TABLE metrics (id integer primary key, ratio double, active boolean, note text);');
$db->query('INSERT INTO metrics VALUES (?, ?, ?, ?);', [9, 2.5, true, null]);
$mRows = $db->query('SELECT * FROM metrics WHERE id = ?;', [9]);
assertTrue($mRows[0]['id'] === 9 && abs($mRows[0]['ratio'] - 2.5) < 1e-9 && $mRows[0]['active'] === true && $mRows[0]['note'] === null, 'Typed double/bool/null decoded cleanly in PHP');
$db->close();

// 5. Mode 2 Full Engine Replacement: YazaPDO + named :params + transactions
$pdoDir = '/tmp/yazabase_php_pdo_test';
if (is_dir($pdoDir)) {
    array_map('unlink', glob("$pdoDir/*") ?: []);
    @rmdir($pdoDir);
}
$engine = YazaEngine::boot([
    'mode' => 'full',
    'db_dir' => $pdoDir,
    'db_name' => 'app',
    'yazabase_bin' => dirname(__DIR__, 3) . '/build/yazabase-cli',
]);
assertTrue($engine->mode === 'full' && $engine->pdo instanceof YazaPDO, 'YazaEngine::boot full mode provides YazaPDO');
$engine->pdo->exec('CREATE TABLE accounts (id integer primary key, name text, balance double, active boolean);');
$stmt = $engine->pdo->prepare('INSERT INTO accounts VALUES (:id, :name, :bal, :active);');
$stmt->execute([':id' => 11, ':name' => 'Laravel PDO', ':bal' => 125.75, ':active' => true]);
$sel = $engine->pdo->prepare('SELECT * FROM accounts WHERE id = :id;');
$sel->execute([':id' => 11]);
$rowObj = $sel->fetch(YazaPDO::FETCH_OBJ);
assertTrue($rowObj->id === 11 && $rowObj->name === 'Laravel PDO' && abs($rowObj->balance - 125.75) < 1e-9 && $rowObj->active === true, 'YazaPDO FETCH_OBJ & named params work');
$engine->close();

// 6. Cross-process mmap Shared-Memory Rate Limiter + clusterStore hook
$shmName = 'php_shm_' . getmypid();
YazaRateLimiter::unlinkShared($shmName);
$sh1 = YazaRateLimiter::create(2, 1, 256, null, $shmName);
$sh2 = YazaRateLimiter::create(2, 1, 256, null, $shmName);
assertTrue($sh1->allow('k:shm')['allowed'] === true, 'SHM 1st ok');
assertTrue($sh2->allow('k:shm')['allowed'] === true, 'SHM 2nd ok across 2nd handle');
assertTrue($sh1->allow('k:shm')['allowed'] === false, 'SHM 3rd blocked');
$sh1->close();
$sh2->close();
YazaRateLimiter::unlinkShared($shmName);

$clusterMw = new YazaRateLimit(null, fn (string $k, int $c) => ['allowed' => false, 'retry_after_ms' => 1500]);
$clRes = $clusterMw->handle($req, fn ($r) => ['status' => 200]);
assertTrue(($clRes['status'] ?? 0) === 429, 'Laravel clusterStore hook triggers 429');

echo "PHP/Laravel FFI backend core tests passed successfully!\n";
