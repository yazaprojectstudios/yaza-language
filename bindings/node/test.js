const { YazaBaseClient, YazaRateLimiter, YazaSecurity, connect } = require('./index');
const assert = require('assert');
const fs = require('fs');
const path = require('path');

console.log('Testing YAZA Node.js N-API Backend Core (v' + YazaSecurity.version() + ')...');

// 1. Native rate limiter
const limiter = new YazaRateLimiter(3, 1, 1024);
assert.strictEqual(limiter.allow('ip:1').allowed, true);
assert.strictEqual(limiter.allow('ip:1').allowed, true);
assert.strictEqual(limiter.allow('ip:1').allowed, true);
const rejected = limiter.allow('ip:1');
assert.strictEqual(rejected.allowed, false);
assert.ok(rejected.retryAfterMs >= 1);
limiter.close();

// 2. Native JWT (pinned HS256), webhook HMAC, Argon2id/PBKDF2, SSRF, XSS
const now = Math.floor(Date.now() / 1000);
const token = YazaSecurity.jwtSignHs256({ sub: '42', role: 'admin', exp: now + 60 }, 'supersecret-key');
const claims = YazaSecurity.jwtVerifyHs256(token, 'supersecret-key', 5, now);
assert.strictEqual(claims.sub, '42');
assert.throws(() => YazaSecurity.jwtVerifyHs256('eyJhbGciOiJub25lIn0.eyJzdWIiOiIxIn0.abc', 'supersecret-key'));

const sigHdr = YazaSecurity.webhookSignV1('{"event":"paid"}', 'whsec_test', now);
assert.strictEqual(YazaSecurity.webhookVerifyV1(sigHdr, '{"event":"paid"}', 'whsec_test', 300, now), true);
assert.strictEqual(YazaSecurity.webhookVerifyV1(sigHdr, '{"event":"tampered"}', 'whsec_test', 300, now), false);

const pwHash = YazaSecurity.passwordHash('hunter2!yaza');
assert.strictEqual(YazaSecurity.passwordVerify('hunter2!yaza', pwHash), true);
assert.strictEqual(YazaSecurity.passwordVerify('wrong-pass', pwHash), false);

assert.strictEqual(YazaSecurity.htmlEscape('<script>"xss"</script>'), '&lt;script&gt;&quot;xss&quot;&lt;&#x2F;script&gt;');
assert.strictEqual(YazaSecurity.canonicalizePath('/api//v1/./items'), '/api/v1/items');
assert.throws(() => YazaSecurity.canonicalizePath('/api/../../etc/passwd'));

assert.strictEqual(YazaSecurity.isReservedIp('127.0.0.1'), true);
assert.strictEqual(YazaSecurity.isReservedIp('169.254.169.254'), true);
assert.strictEqual(YazaSecurity.isReservedIp('::ffff:10.0.0.1'), true);
assert.strictEqual(YazaSecurity.isReservedIp('8.8.8.8'), false);

// 3. Persistent YazaBase SQL via core session pool
const testDir = '/tmp/yazabase_node_test';
if (fs.existsSync(testDir)) {
  fs.rmSync(testDir, { recursive: true, force: true });
}

const client = connect(testDir, 'main', path.resolve(__dirname, '../../build/yazabase-cli'));
try {
  client.query('CREATE TABLE users (id integer primary key, name text, email text);');
  client.query('INSERT INTO users VALUES (?, ?, ?);', [1, 'Alice Smith', 'https://alice.example.com:8443/profile']);
  client.query("INSERT INTO users VALUES (2, 'Bob Jones', 'bob@acme.org');");
  client.query("INSERT INTO users VALUES (3, 'Charlie Brown', 'charlie@gmail.com');");

  const allUsers = client.query('SELECT * FROM users;');
  assert.strictEqual(allUsers.length, 3);
  assert.strictEqual(allUsers[0].name, 'Alice Smith');
  assert.strictEqual(allUsers[0].email, 'https://alice.example.com:8443/profile');

  const paramRow = client.query('SELECT * FROM users WHERE id = ?;', [1]);
  assert.strictEqual(paramRow.length, 1);
  assert.strictEqual(paramRow[0].name, 'Alice Smith');

  const likeUsers = client.query("SELECT * FROM users WHERE name LIKE 'Ali%';");
  assert.strictEqual(likeUsers.length, 1);
  assert.strictEqual(likeUsers[0].name, 'Alice Smith');

  client.query('CREATE TABLE metrics (id integer primary key, ratio double, active boolean, note text);');
  client.query('INSERT INTO metrics VALUES (?, ?, ?, ?);', [7, 3.25, true, null]);
  const mRows = client.query('SELECT * FROM metrics WHERE id = ?;', [7]);
  assert.strictEqual(mRows.length, 1);
  assert.strictEqual(mRows[0].id, 7);
  assert.strictEqual(typeof mRows[0].id, 'number');
  assert.ok(Math.abs(mRows[0].ratio - 3.25) < 1e-9);
  assert.strictEqual(mRows[0].active, true);
  assert.strictEqual(mRows[0].note, null);
} finally {
  client.close();
}

console.log('Node.js N-API backend core tests passed successfully!');
