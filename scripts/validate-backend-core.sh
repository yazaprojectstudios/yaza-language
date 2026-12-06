#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
cd "$PROJECT_DIR"

HOST_OS=$(uname -s)
case "$HOST_OS" in
  Darwin) LIB_EXT=dylib ;;
  *) LIB_EXT=so ;;
esac

TMP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/yaza-backend-core-val.XXXXXX")
trap 'rm -rf "$TMP_DIR"' EXIT

printf '==> [1/6] Building YAZA Backend Core with ASan + UBSan...\n'
"$PROJECT_DIR/scripts/build-backend-core.sh" --sanitize

cat > "$TMP_DIR/c_core_test.c" << 'EOF'
#include "yaza_core_v1.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void *mt_worker(void *arg) {
    int64_t lim = *(int64_t *)arg;
    YazaCoreRateLimitDecisionV1 dec;
    for (int i = 0; i < 2500; i++) {
        char k[32];
        snprintf(k, sizeof(k), "k:%d", i & 63);
        assert(yaza_core_v1_limiter_allow(lim, k, strlen(k), 1, &dec) != YAZA_CORE_ERR_INVALID_ARG);
        char hex[65];
        assert(yaza_core_v1_hmac_sha256_hex((const uint8_t *)"s", 1, (const uint8_t *)k, strlen(k), hex) == YAZA_CORE_OK);
    }
    return NULL;
}

int main(int argc, char **argv) {
    assert(yaza_core_v1_abi_version() == 1U);
    assert(strcmp(yaza_core_v1_version(), YAZA_CORE_V1_VERSION) == 0);

    // 1. Constant-time comparison
    assert(yaza_core_v1_constant_time_eq((const uint8_t *)"abc", 3, (const uint8_t *)"abc", 3) == 1);
    assert(yaza_core_v1_constant_time_eq((const uint8_t *)"abc", 3, (const uint8_t *)"abd", 3) == 0);
    assert(yaza_core_v1_constant_time_eq((const uint8_t *)"abc", 3, (const uint8_t *)"ab", 2) == 0);

    // 2. 64-shard rate limiter
    int64_t lim = yaza_core_v1_limiter_create(2, 1, 128);
    assert(lim > 0);
    YazaCoreRateLimitDecisionV1 dec;
    assert(yaza_core_v1_limiter_allow(lim, "k1", 2, 1, &dec) == YAZA_CORE_OK && dec.allowed == 1);
    assert(yaza_core_v1_limiter_allow(lim, "k1", 2, 1, &dec) == YAZA_CORE_OK && dec.allowed == 1);
    assert(yaza_core_v1_limiter_allow(lim, "k1", 2, 1, &dec) == YAZA_CORE_ERR_RATE_LIMITED && dec.allowed == 0 && dec.retry_after_ms >= 1);
    assert(yaza_core_v1_limiter_destroy(lim) == YAZA_CORE_OK);

    // 3. SHA256 & HMAC
    char hex[65];
    assert(yaza_core_v1_sha256_hex((const uint8_t *)"abc", 3, hex) == YAZA_CORE_OK);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    assert(yaza_core_v1_hmac_sha256_hex((const uint8_t *)"key", 3, (const uint8_t *)"msg", 3, hex) == YAZA_CORE_OK);

    // 4. JWT HS256 (pinned alg, exp, nbf, alg=none rejection)
    const int64_t now = 1800000000LL;
    const char *claims = "{\"sub\":\"u1\",\"exp\":1800000060,\"nbf\":1799999990}";
    char *tok = NULL;
    size_t tlen = 0;
    assert(yaza_core_v1_jwt_sign_hs256(claims, strlen(claims), (const uint8_t *)"sec", 3, &tok, &tlen) == YAZA_CORE_OK);
    char *dec_claims = NULL;
    size_t dlen = 0;
    assert(yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)"sec", 3, now, 0, &dec_claims, &dlen) == YAZA_CORE_OK);
    assert(strstr(dec_claims, "\"sub\":\"u1\"") != NULL);
    yaza_core_v1_free(dec_claims);
    assert(yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)"wrong", 5, now, 0, &dec_claims, &dlen) == YAZA_CORE_ERR_SECURITY);
    assert(yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)"sec", 3, now + 120, 0, &dec_claims, &dlen) == YAZA_CORE_ERR_SECURITY);
    assert(yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)"sec", 3, now - 100, 0, &dec_claims, &dlen) == YAZA_CORE_ERR_SECURITY);
    const char *alg_none = "eyJhbGciOiJub25lIiwidHlwIjoiSldUIn0.eyJzdWIiOiJhZG1pbiJ9.sig";
    assert(yaza_core_v1_jwt_verify_hs256(alg_none, strlen(alg_none), (const uint8_t *)"sec", 3, now, 0, &dec_claims, &dlen) == YAZA_CORE_ERR_SECURITY);
    yaza_core_v1_free(tok);

    // 4b. Float NumericDate JWT claims (exp/nbf/iat RFC 7519 interop)
    const char *float_claims = "{\"sub\":\"u-float\",\"iat\":1799999995.5,\"exp\":1800000060.5,\"nbf\":1799999990.25}";
    assert(yaza_core_v1_jwt_sign_hs256(float_claims, strlen(float_claims), (const uint8_t *)"sec", 3, &tok, &tlen) == YAZA_CORE_OK);
    assert(yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)"sec", 3, now, 0, &dec_claims, &dlen) == YAZA_CORE_OK);
    assert(strstr(dec_claims, "\"sub\":\"u-float\"") != NULL);
    yaza_core_v1_free(dec_claims);
    // Reject token whose issued-at (iat) is before the earliest plausible epoch window
    assert(yaza_core_v1_jwt_verify_hs256(tok, tlen, (const uint8_t *)"sec", 3, 1799999900LL, 0, &dec_claims, &dlen) == YAZA_CORE_ERR_SECURITY);
    yaza_core_v1_free(tok);

    // 5. Webhooks anti-replay
    char *wh = NULL;
    size_t wh_len = 0;
    assert(yaza_core_v1_webhook_sign_v1(now, (const uint8_t *)"{\"ok\":1}", 8, (const uint8_t *)"whk", 3, &wh, &wh_len) == YAZA_CORE_OK);
    assert(yaza_core_v1_webhook_verify_v1(wh, wh_len, (const uint8_t *)"{\"ok\":1}", 8, (const uint8_t *)"whk", 3, now + 10, 60) == YAZA_CORE_OK);
    assert(yaza_core_v1_webhook_verify_v1(wh, wh_len, (const uint8_t *)"{\"ok\":1}", 8, (const uint8_t *)"whk", 3, now + 500, 60) == YAZA_CORE_ERR_SECURITY);
    yaza_core_v1_free(wh);

    // 6. Password Hash & Verify
    char *pw = NULL;
    size_t pwlen = 0;
    assert(yaza_core_v1_password_hash("s3cr3t-yaza", 11, &pw, &pwlen) == YAZA_CORE_OK);
    assert(yaza_core_v1_password_verify("s3cr3t-yaza", 11, pw, pwlen) == YAZA_CORE_OK);
    assert(yaza_core_v1_password_verify("wrong", 5, pw, pwlen) == YAZA_CORE_ERR_SECURITY);
    yaza_core_v1_free(pw);

    // 7. HTML escape, Canonical path, SSRF IPv4/IPv6 + NAT64
    char *esc = NULL;
    size_t elen = 0;
    assert(yaza_core_v1_html_escape("<a href=\"x\">'&</a>", 18, &esc, &elen) == YAZA_CORE_OK);
    assert(strcmp(esc, "&lt;a href=&quot;x&quot;&gt;&#x27;&amp;&lt;&#x2F;a&gt;") == 0);
    yaza_core_v1_free(esc);

    char *cpath = NULL;
    size_t cplen = 0;
    assert(yaza_core_v1_canonicalize_path("/api//v1/./items/", 17, &cpath, &cplen) == YAZA_CORE_OK);
    assert(strcmp(cpath, "/api/v1/items") == 0);
    yaza_core_v1_free(cpath);
    assert(yaza_core_v1_canonicalize_path("/api/../../etc/passwd", 21, &cpath, &cplen) == YAZA_CORE_ERR_SECURITY);
    assert(yaza_core_v1_canonicalize_path("/api/%2e%2e/%2fetc", 18, &cpath, &cplen) == YAZA_CORE_ERR_SECURITY);
    assert(yaza_core_v1_canonicalize_path("/a\\b", 4, &cpath, &cplen) == YAZA_CORE_ERR_SECURITY);

    assert(yaza_core_v1_ssrf_is_reserved_ip("127.0.0.1", 9) == 1);
    assert(yaza_core_v1_ssrf_is_reserved_ip("169.254.169.254", 15) == 1);
    assert(yaza_core_v1_ssrf_is_reserved_ip("::1", 3) == 1);
    assert(yaza_core_v1_ssrf_is_reserved_ip("::ffff:127.0.0.1", 16) == 1);
    assert(yaza_core_v1_ssrf_is_reserved_ip("64:ff9b::10.0.0.1", 17) == 1);
    assert(yaza_core_v1_ssrf_is_reserved_ip("8.8.8.8", 7) == 0);
    assert(yaza_core_v1_ssrf_is_reserved_ip("2606:4700:4700::1111", 20) == 0);

    // 8. YazaBase SQL parameterized bind test
    if (argc >= 3) {
        YazaCoreDbV1 *db = yaza_core_v1_db_open(argv[1], argv[2], "san_db");
        assert(db != NULL);
        char *j = NULL; size_t jl = 0;
        const char *q1 = "CREATE TABLE users (id integer primary key, name text);";
        assert(yaza_core_v1_db_query_json(db, q1, strlen(q1), NULL, 0, &j, &jl) == YAZA_CORE_OK);
        yaza_core_v1_free(j);
        const char *q2 = "INSERT INTO users VALUES (?, ?);";
        const char *p2[2] = {"integer:1", "text:' OR 1=1 --"};
        int32_t rc2 = yaza_core_v1_db_query_json(db, q2, strlen(q2), p2, 2, &j, &jl);
        if (rc2 != YAZA_CORE_OK) {
            fprintf(stderr, "DB q2 error: %s\n", yaza_core_v1_db_last_error(db));
            return 1;
        }
        yaza_core_v1_free(j);
        const char *q3 = "SELECT id, name FROM users WHERE id = ?;";
        const char *p3[1] = {"integer:1"};
        int32_t rc3 = yaza_core_v1_db_query_json(db, q3, strlen(q3), p3, 1, &j, &jl);
        if (rc3 != YAZA_CORE_OK) {
            fprintf(stderr, "DB q3 error: %s\n", yaza_core_v1_db_last_error(db));
            return 1;
        }
        assert(strstr(j, "\"id\":1,") != NULL);
        assert(strstr(j, "' OR 1=1 --") != NULL);
        yaza_core_v1_free(j);

        // 8b. Pre-fork isolation check (child fork resets inherited pipe FDs cleanly)
        pid_t pid = fork();
        if (pid == 0) {
            YazaCoreDbV1 *cdb = yaza_core_v1_db_open(argv[1], argv[2], "san_db_child");
            assert(cdb != NULL);
            char *cj = NULL; size_t cjl = 0;
            const char *cq1 = "CREATE TABLE ctab (id integer primary key, v text);";
            assert(yaza_core_v1_db_query_json(cdb, cq1, strlen(cq1), NULL, 0, &cj, &cjl) == YAZA_CORE_OK);
            yaza_core_v1_free(cj);
            assert(yaza_core_v1_db_close(cdb) == YAZA_CORE_OK);
            _exit(0);
        }
        assert(pid > 0);
        int st = 0;
        assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
        // Parent's pipe must remain completely healthy after child exited!
        assert(yaza_core_v1_db_query_json(db, q3, strlen(q3), p3, 1, &j, &jl) == YAZA_CORE_OK);
        assert(strstr(j, "' OR 1=1 --") != NULL);
        yaza_core_v1_free(j);
        assert(yaza_core_v1_db_close(db) == YAZA_CORE_OK);
    }

    // 8c. 8-thread concurrent limiter + crypto contention check
    int64_t mt_lim = yaza_core_v1_limiter_create(1000000, 1000000, 2048);
    assert(mt_lim > 0);
    pthread_t threads[8];
    for (int i = 0; i < 8; i++) assert(pthread_create(&threads[i], NULL, mt_worker, &mt_lim) == 0);
    for (int i = 0; i < 8; i++) assert(pthread_join(threads[i], NULL) == 0);
    assert(yaza_core_v1_limiter_destroy(mt_lim) == YAZA_CORE_OK);

    // 8d. Cross-process mmap Shared-Memory Rate Limiter across 4 forked processes
    char shm_id[64];
    snprintf(shm_id, sizeof(shm_id), "yaza_val_shm_%ld", (long)getpid());
    yaza_core_v1_limiter_unlink_shared(shm_id);
    int64_t sh_parent = yaza_core_v1_limiter_create_shared(shm_id, 10, 1, 256);
    assert(sh_parent > 0);
    int pipes[4][2];
    pid_t kids[4];
    for (int p = 0; p < 4; p++) {
        assert(pipe(pipes[p]) == 0);
        kids[p] = fork();
        if (kids[p] == 0) {
            close(pipes[p][0]);
            int64_t sh_child = yaza_core_v1_limiter_create_shared(shm_id, 10, 1, 256);
            assert(sh_child > 0);
            int allowed_cnt = 0;
            YazaCoreRateLimitDecisionV1 sdec;
            for (int r = 0; r < 10; r++) {
                if (yaza_core_v1_limiter_allow(sh_child, "shared-client", 13, 1, &sdec) == YAZA_CORE_OK && sdec.allowed == 1) {
                    allowed_cnt++;
                }
            }
            (void)yaza_core_v1_limiter_destroy(sh_child);
            assert(write(pipes[p][1], &allowed_cnt, sizeof(allowed_cnt)) == sizeof(allowed_cnt));
            close(pipes[p][1]);
            _exit(0);
        }
        close(pipes[p][1]);
    }
    int total_allowed = 0;
    for (int p = 0; p < 4; p++) {
        int c_cnt = 0;
        assert(read(pipes[p][0], &c_cnt, sizeof(c_cnt)) == sizeof(c_cnt));
        close(pipes[p][0]);
        int wst = 0;
        assert(waitpid(kids[p], &wst, 0) == kids[p] && WIFEXITED(wst) && WEXITSTATUS(wst) == 0);
        total_allowed += c_cnt;
    }
    assert(total_allowed == 10);
    assert(yaza_core_v1_limiter_destroy(sh_parent) == YAZA_CORE_OK);
    assert(yaza_core_v1_limiter_unlink_shared(shm_id) == YAZA_CORE_OK);

    // 9. Compiled .yz --shared modules (numeric & request)
    if (argc >= 5) {
        YazaCoreModuleV1 *m_num = yaza_core_v1_module_open(argv[3]);
        assert(m_num != NULL);
        int64_t args[2] = {10000, 15};
        int64_t val = 0;
        assert(yaza_core_v1_module_call_number(m_num, "apply_discount", args, 2, &val) == YAZA_CORE_OK);
        assert(val == 8500);
        yaza_core_v1_module_close(m_num);

        YazaCoreModuleV1 *m_req = yaza_core_v1_module_open(argv[4]);
        assert(m_req != NULL);
        const char *inputs[1] = {"World"};
        size_t lens[1] = {5};
        char *out = NULL; size_t olen = 0; int32_t app_st = 0;
        assert(yaza_core_v1_module_call_request(m_req, "greet_api", inputs, lens, 1, &out, &olen, &app_st) == YAZA_CORE_OK);
        assert(strcmp(out, "{\"greeting\":\"Hello, World\"}") == 0);
        yaza_core_v1_free(out);
        yaza_core_v1_module_close(m_req);
    }

    printf("C core ASan+UBSan validation PASSED (argon2=%d)\n", yaza_core_v1_has_argon2());
    return 0;
}
EOF

printf '==> [2/6] Compiling & testing `yaza build --shared` on .yz modules...\n'
cat > "$TMP_DIR/mod_num.yz" << 'EOF'
fn apply_discount(price_cents: Number, pct: Number) -> Number:
    return price_cents - ((price_cents * pct) / 100)

start:
    exit(0)
EOF

cat > "$TMP_DIR/mod_req.yz" << 'EOF'
fn greet_api(name: Text) -> Result[Text, Text]:
    if text_length(name) == 0:
        return err("missing name")
    let a: Text = text_try_concat("{\"greeting\":\"Hello, ", name)?
    let b: Text = text_try_concat(a, "\"}")?
    return ok(b)

start:
    exit(0)
EOF

YAZA_STDLIB_DIR="$PROJECT_DIR/std" YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime" \
  "$PROJECT_DIR/build/yaza" build --shared --release "$TMP_DIR/mod_num.yz" --export-number apply_discount -o "$TMP_DIR/libmod_num.$LIB_EXT"
YAZA_STDLIB_DIR="$PROJECT_DIR/std" YAZA_RUNTIME_DIR="$PROJECT_DIR/runtime" \
  "$PROJECT_DIR/build/yaza" build --shared --release "$TMP_DIR/mod_req.yz" --export-request greet_api -o "$TMP_DIR/libmod_req.$LIB_EXT"

printf '==> [3/6] Running C ASan+UBSan test suite...\n'
clang -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -I"$PROJECT_DIR/runtime/include" \
  "$TMP_DIR/c_core_test.c" \
  "$PROJECT_DIR/build/libyaza_core.$LIB_EXT" \
  -Wl,-rpath,"$PROJECT_DIR/build" \
  -o "$TMP_DIR/c_core_test"

ASAN_OPTIONS=detect_leaks=0 "$TMP_DIR/c_core_test" \
  "$PROJECT_DIR/build/yazabase-cli" \
  "$TMP_DIR/db_san" \
  "$TMP_DIR/libmod_num.$LIB_EXT" \
  "$TMP_DIR/libmod_req.$LIB_EXT"

printf '==> [4/6] Rebuilding release libyaza_core + Node.js N-API addon...\n'
"$PROJECT_DIR/scripts/build-backend-core.sh"
"$PROJECT_DIR/bindings/node/scripts/build-native.sh"

printf '==> [5/6] Running Node, PHP/Laravel, Python/FastAPI & Go suites (including compiled .yz module calls)...\n'
node "$PROJECT_DIR/bindings/node/test.js"
node -e "
  const assert = require('assert');
  const { YazaModule, YazaSecurity, middleware } = require('./bindings/node/index');
  const m1 = new YazaModule('$TMP_DIR/libmod_num.$LIB_EXT');
  assert.strictEqual(m1.callNumber('apply_discount', 2000, 25), 1500);
  m1.close();
  const m2 = new YazaModule('$TMP_DIR/libmod_req.$LIB_EXT');
  assert.strictEqual(m2.callRequest('greet_api', 'Express'), '{\"greeting\":\"Hello, Express\"}');
  m2.close();

  const rl = middleware.rateLimit({ capacity: 1, refillPerSec: 1 });
  const pg = middleware.pathGuard();
  const ja = middleware.jwtAuth({ secret: 'mw-secret' });
  const now = Math.floor(Date.now() / 1000);
  const tok = YazaSecurity.jwtSignHs256({ sub: '9', exp: now + 60 }, 'mw-secret');
  const makeRes = () => ({ statusCode: 200, headers: {}, body: '', setHeader(k, v) { this.headers[k] = v; }, end(b) { this.body = b; } });

  const rBad = makeRes();
  pg({ url: '/../../etc/passwd' }, rBad, () => assert.fail('must block traversal'));
  assert.strictEqual(rBad.statusCode, 400);

  const reqOk = { url: '/items', ip: '9.9.9.9', headers: { authorization: 'Bearer ' + tok } };
  const rOk = makeRes();
  pg(reqOk, rOk, () => rl(reqOk, rOk, () => ja(reqOk, rOk, () => {})));
  assert.strictEqual(rOk.statusCode, 200);
  assert.strictEqual(reqOk.yazaClaims.sub, '9');

  const r429 = makeRes();
  rl(reqOk, r429, () => assert.fail('must rate limit 2nd hit'));
  assert.strictEqual(r429.statusCode, 429);
  rl.close();
  console.log('Node YazaModule (.yz --shared) + Express middleware PASSED');
"

php -d ffi.enable=1 "$PROJECT_DIR/bindings/php/tests/test_yaza_core.php"
php -d ffi.enable=1 -r "
  require '$PROJECT_DIR/bindings/php/src/YazaCore.php';
  require '$PROJECT_DIR/bindings/php/src/YazaModule.php';
  \$m1 = Yaza\Core\YazaModule::open('$TMP_DIR/libmod_num.$LIB_EXT');
  if (\$m1->callNumber('apply_discount', 5000, 10) !== 4500) exit(1);
  \$m1->close();
  \$m2 = Yaza\Core\YazaModule::open('$TMP_DIR/libmod_req.$LIB_EXT');
  if (\$m2->callRequest('greet_api', 'Laravel') !== '{\"greeting\":\"Hello, Laravel\"}') exit(1);
  \$m2->close();
  echo \"PHP YazaModule (.yz --shared) invocation PASSED\\n\";
"

python3 "$PROJECT_DIR/bindings/python/test_yaza_core.py"
PYTHONPATH="$PROJECT_DIR/bindings/python" python3 -c "
from yaza_core import YazaModule
m1 = YazaModule('$TMP_DIR/libmod_num.$LIB_EXT')
assert m1.call_number('apply_discount', 4000, 15) == 3400
m1.close()
m2 = YazaModule('$TMP_DIR/libmod_req.$LIB_EXT')
assert m2.call_request('greet_api', 'FastAPI') == '{\"greeting\":\"Hello, FastAPI\"}'
m2.close()
print('Python YazaModule (.yz --shared) invocation PASSED')
"

(cd "$PROJECT_DIR/bindings/go" && go test -count=1 -v ./...)

printf '==> [6/6] Running native hot-path throughput check (Node N-API & PHP FFI)...\n'
node -e "
  const { YazaRateLimiter, YazaSecurity } = require('./bindings/node/index');
  const lim = new YazaRateLimiter(10000000, 10000000, 4096);
  const N = 200000;
  const t0 = process.hrtime.bigint();
  for (let i = 0; i < N; i++) lim.allow('user:' + (i & 63), 1);
  const ms = Number(process.hrtime.bigint() - t0) / 1e6;
  lim.close();
  console.log('Node N-API YazaRateLimiter: ' + Math.round((N / ms) * 1000).toLocaleString() + ' ops/sec (' + ms.toFixed(1) + ' ms for ' + N + ')');

  const tok = YazaSecurity.jwtSignHs256({ sub: 'bench', exp: 2000000000 }, 'bench-secret');
  const t1 = process.hrtime.bigint();
  for (let i = 0; i < 50000; i++) YazaSecurity.jwtVerifyHs256(tok, 'bench-secret', 0, 1800000000);
  const ms2 = Number(process.hrtime.bigint() - t1) / 1e6;
  console.log('Node N-API jwtVerifyHs256: ' + Math.round((50000 / ms2) * 1000).toLocaleString() + ' ops/sec (' + ms2.toFixed(1) + ' ms for 50k)');
"

php -d ffi.enable=1 -r "
  require '$PROJECT_DIR/bindings/php/src/YazaCore.php';
  require '$PROJECT_DIR/bindings/php/src/YazaRateLimiter.php';
  \$lim = Yaza\Core\YazaRateLimiter::create(10000000, 10000000, 4096);
  \$N = 100000;
  \$t0 = hrtime(true);
  for (\$i = 0; \$i < \$N; \$i++) \$lim->allow('user:' . (\$i & 63), 1);
  \$ms = (hrtime(true) - \$t0) / 1e6;
  \$lim->close();
  echo 'PHP FFI YazaRateLimiter: ' . number_format(round((\$N / \$ms) * 1000)) . ' ops/sec (' . number_format(\$ms, 1) . ' ms for ' . \$N . ')' . \"\n\";
"

printf 'ALL BACKEND CORE VALIDATIONS PASSED!\n'
