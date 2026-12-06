const path = require('path');
const fs = require('fs');

function loadNative() {
  const candidates = [
    process.env.YAZA_NODE_NATIVE,
    path.resolve(__dirname, `prebuilds/${process.platform}-${process.arch}/yaza_node_native.node`),
    path.resolve(__dirname, 'build/yaza_node_native.node'),
    path.resolve(__dirname, '../../build/yaza_node_native.node'),
  ].filter(Boolean);
  for (const p of candidates) {
    if (fs.existsSync(p)) {
      return require(p);
    }
  }
  throw new Error(
    'YAZA Node native addon (yaza_node_native.node) not built. Run `npm run build` in bindings/node.'
  );
}

const native = loadNative();

class YazaRateLimiter {
  constructor(capacity = 120, refillPerSec = 20, maxKeys = 65536, options = {}) {
    if (options && options.sharedName) {
      this._sharedName = String(options.sharedName);
      this._handle = native.limiterCreateShared(this._sharedName, capacity, refillPerSec, maxKeys);
    } else {
      this._sharedName = null;
      this._handle = native.limiterCreate(capacity, refillPerSec, maxKeys);
    }
  }

  static unlinkShared(sharedName) {
    native.limiterUnlinkShared(String(sharedName));
  }

  allow(key, cost = 1) {
    if (!this._handle) {
      throw new Error('YazaRateLimiter is closed.');
    }
    return native.limiterAllow(this._handle, String(key), cost);
  }

  close() {
    if (this._handle) {
      native.limiterClose(this._handle);
      this._handle = null;
    }
  }
}

const YazaSecurity = {
  version: () => native.version(),
  hasArgon2: () => native.hasArgon2(),
  hasAsymmetricJwt: () => native.hasAsymmetricJwt(),
  constantTimeEquals: (a, b) => native.constantTimeEquals(String(a), String(b)),
  sha256Hex: (data) => native.sha256Hex(String(data)),
  hmacSha256Hex: (key, msg) => native.hmacSha256Hex(String(key), String(msg)),
  jwtSignHs256: (claims, secret) =>
    native.jwtSignHs256(typeof claims === 'string' ? claims : JSON.stringify(claims), String(secret)),
  jwtVerifyHs256: (token, secret, clockSkewSec = 0, nowSec = 0) =>
    JSON.parse(native.jwtVerifyHs256(String(token), String(secret), clockSkewSec, nowSec)),
  jwtVerifyAsymmetric: (token, publicKeyOrJwk, expectedAlg = 'RS256', clockSkewSec = 0, nowSec = 0) => {
    const keyStr = typeof publicKeyOrJwk === 'string' ? publicKeyOrJwk : JSON.stringify(publicKeyOrJwk);
    return JSON.parse(
      native.jwtVerifyAsymmetric(String(token), keyStr, String(expectedAlg), clockSkewSec, nowSec)
    );
  },
  webhookSignV1: (payload, secret, timestampSec = 0) =>
    native.webhookSignV1(
      typeof payload === 'string' ? payload : JSON.stringify(payload),
      String(secret),
      timestampSec
    ),
  webhookVerifyV1: (header, payload, secret, toleranceSec = 300, nowSec = 0) =>
    native.webhookVerifyV1(
      String(header),
      typeof payload === 'string' ? payload : JSON.stringify(payload),
      String(secret),
      toleranceSec,
      nowSec
    ),
  passwordHash: (password) => native.passwordHash(String(password)),
  passwordVerify: (password, encodedHash) => native.passwordVerify(String(password), String(encodedHash)),
  htmlEscape: (input) => native.htmlEscape(String(input)),
  canonicalizePath: (rawPath) => native.canonicalizePath(String(rawPath)),
  isReservedIp: (ip) => native.isReservedIp(String(ip)),
};

const EXPLICIT_YAZABASE_PARAM_RE = /^(boolean|smallint|integer|bigint|double|text|date|uuid|time|timestamp|timestamptz|null|decimal\(\d+,\d+\)):/;

function encodeParam(val) {
  if (val === null || val === undefined) return 'null:text';
  if (typeof val === 'boolean') return `boolean:${val ? 'true' : 'false'}`;
  if (typeof val === 'bigint') return `bigint:${val.toString()}`;
  if (typeof val === 'number') {
    if (Number.isInteger(val) && val >= -2147483648 && val <= 2147483647) {
      return `integer:${val}`;
    }
    if (Number.isInteger(val)) return `bigint:${val}`;
    return `double:${val}`;
  }
  const str = String(val);
  return EXPLICIT_YAZABASE_PARAM_RE.test(str) ? str : `text:${str}`;
}

class YazaBaseClient {
  constructor(dirPath, dbName = 'main', cliPath = null) {
    this.dirPath = path.resolve(dirPath);
    this.dbName = dbName;
    this.cliPath = cliPath || this._findCli();
    this._handle = native.dbOpen(this.dirPath, this.dbName, this.cliPath);
  }

  _findCli() {
    const candidates = [
      process.env.YAZA_YAZABASE_BIN,
      path.resolve(__dirname, '../../build/yazabase-cli'),
      path.resolve(__dirname, '../../build/yazabase'),
      path.join(process.env.HOME || '', '.yaza/bin/yazabase'),
      '/usr/local/bin/yazabase',
      'yazabase-cli',
      'yazabase',
    ].filter(Boolean);
    for (const c of candidates) {
      if (path.isAbsolute(c) && fs.existsSync(c)) return c;
    }
    return 'yazabase-cli';
  }

  query(sql, params = []) {
    if (!this._handle) {
      throw new Error('YazaBaseClient is closed.');
    }
    const raw = native.dbQueryJson(this._handle, String(sql), params.map(encodeParam));
    const parsed = JSON.parse(raw);
    return Array.isArray(parsed.rows) ? parsed.rows : [];
  }

  close() {
    if (this._handle) {
      native.dbClose(this._handle);
      this._handle = null;
    }
  }
}

class YazaModule {
  constructor(sharedLibPath) {
    this._handle = native.moduleOpen(path.resolve(sharedLibPath));
  }

  callRequest(fnName, ...inputs) {
    if (!this._handle) {
      throw new Error('YazaModule is closed.');
    }
    return native.moduleCallRequest(this._handle, String(fnName), inputs.map(String));
  }

  callNumber(fnName, ...args) {
    if (!this._handle) {
      throw new Error('YazaModule is closed.');
    }
    return native.moduleCallNumber(this._handle, String(fnName), args.map(Number));
  }

  close() {
    if (this._handle) {
      native.moduleClose(this._handle);
      this._handle = null;
    }
  }
}

function connect(dirPath, dbName = 'main', cliPath = null) {
  return new YazaBaseClient(dirPath, dbName, cliPath);
}

const { createMiddleware } = require('./middleware');
const { PgCompatPool, SqliteCompatDatabase } = require('./sql_adapter');
const middleware = createMiddleware({ YazaRateLimiter, YazaSecurity });

/**
 * Dual-mode engine factory:
 *  - mode="accelerate": Native RateLimiter + Security + YazaBaseClient + YazaModule
 *  - mode="full":       Adds pg.Pool (`pg`) & better-sqlite3 (`sqlite`) drop-in adapters
 */
function createEngine(options = {}) {
  const mode = options.mode || process.env.YAZA_MODE || 'accelerate';
  if (mode !== 'accelerate' && mode !== 'full') {
    throw new Error(`Invalid YAZA engine mode: ${mode} (expected 'accelerate' or 'full')`);
  }
  const limiter = new YazaRateLimiter(
    options.rateLimitCapacity ?? 120,
    options.rateLimitRefillPerSec ?? 20,
    options.rateLimitMaxKeys ?? 65536,
    options.sharedLimiterName ? { sharedName: options.sharedLimiterName } : {}
  );
  const dbDir = options.dbDir || process.env.YAZABASE_DIR || null;
  const dbName = options.dbName || process.env.YAZABASE_NAME || 'main';
  const db = dbDir ? new YazaBaseClient(dbDir, dbName, options.cliPath || null) : null;
  const engine = {
    mode,
    limiter,
    security: YazaSecurity,
    db,
    middleware,
    pg: mode === 'full' && db ? new PgCompatPool(db) : null,
    sqlite: mode === 'full' && db ? new SqliteCompatDatabase(db) : null,
    close() {
      if (db) db.close();
      limiter.close();
    },
  };
  return engine;
}

module.exports = {
  native,
  YazaBaseClient,
  YazaRateLimiter,
  YazaSecurity,
  YazaModule,
  PgCompatPool,
  SqliteCompatDatabase,
  createEngine,
  connect,
  middleware,
};
