function createMiddleware({ YazaRateLimiter, YazaSecurity }) {
  /**
   * Express / Connect rate-limit middleware powered by YAZA's 64-shard native C core.
   */
  function rateLimit(options = {}) {
    const capacity = options.capacity ?? 120;
    const refillPerSec = options.refillPerSec ?? 20;
    const maxKeys = options.maxKeys ?? 65536;
    const cost = options.cost ?? 1;
    const keyFn =
      options.keyFn ||
      ((req) => {
        const ip =
          req.ip ||
          (req.socket && req.socket.remoteAddress) ||
          (req.headers && req.headers['x-forwarded-for']) ||
          '127.0.0.1';
        return `${ip}:${req.path || req.url || '/'}`;
      });

    const limiter = new YazaRateLimiter(capacity, refillPerSec, maxKeys);

    function expressRateLimit(req, res, next) {
      const decision = limiter.allow(String(keyFn(req)), cost);
      if (typeof res.setHeader === 'function') {
        res.setHeader('X-RateLimit-Remaining', String(decision.remaining));
      }
      if (!decision.allowed) {
        const retrySec = Math.max(1, Math.ceil(decision.retryAfterMs / 1000));
        if (typeof res.setHeader === 'function') {
          res.setHeader('Retry-After', String(retrySec));
        }
        if (typeof res.status === 'function' && typeof res.json === 'function') {
          return res.status(429).json({
            error: 'rate_limited',
            retryAfterMs: decision.retryAfterMs,
          });
        }
        res.statusCode = 429;
        if (typeof res.setHeader === 'function') res.setHeader('Content-Type', 'application/json');
        return res.end(JSON.stringify({ error: 'rate_limited', retryAfterMs: decision.retryAfterMs }));
      }
      return next();
    }

    expressRateLimit.close = () => limiter.close();
    return expressRateLimit;
  }

  /**
   * Express / Connect pinned HS256 JWT Bearer auth middleware (`alg=none` rejected).
   */
  function jwtAuth(options = {}) {
    const secret = options.secret || process.env.YAZA_JWT_SECRET;
    if (!secret) {
      throw new Error('Yaza middleware.jwtAuth requires a non-empty `secret`.');
    }
    const clockSkewSec = options.clockSkewSec ?? 5;

    return function expressJwtAuth(req, res, next) {
      const hdr = (req.headers && (req.headers.authorization || req.headers.Authorization)) || '';
      if (!hdr.startsWith('Bearer ')) {
        if (typeof res.status === 'function' && typeof res.json === 'function') {
          return res.status(401).json({ error: 'unauthorized', message: 'Missing Bearer token' });
        }
        res.statusCode = 401;
        if (typeof res.setHeader === 'function') res.setHeader('Content-Type', 'application/json');
        return res.end(JSON.stringify({ error: 'unauthorized', message: 'Missing Bearer token' }));
      }
      try {
        req.yazaClaims = YazaSecurity.jwtVerifyHs256(hdr.slice(7), secret, clockSkewSec);
        return next();
      } catch (_) {
        if (typeof res.status === 'function' && typeof res.json === 'function') {
          return res.status(401).json({ error: 'unauthorized', message: 'Invalid or expired JWT' });
        }
        res.statusCode = 401;
        if (typeof res.setHeader === 'function') res.setHeader('Content-Type', 'application/json');
        return res.end(JSON.stringify({ error: 'unauthorized', message: 'Invalid or expired JWT' }));
      }
    };
  }

  /**
   * Express / Connect canonical URL path guard blocking traversal (`../`, `%2e%2e`, backslashes, NUL).
   */
  function pathGuard() {
    return function expressPathGuard(req, res, next) {
      const rawUrl = String(req.url || '/').split('?')[0];
      try {
        req.yazaCanonicalPath = YazaSecurity.canonicalizePath(rawUrl);
        return next();
      } catch (_) {
        if (typeof res.status === 'function' && typeof res.json === 'function') {
          return res.status(400).json({ error: 'invalid_path' });
        }
        res.statusCode = 400;
        if (typeof res.setHeader === 'function') res.setHeader('Content-Type', 'application/json');
        return res.end(JSON.stringify({ error: 'invalid_path' }));
      }
    };
  }

  return {
    rateLimit,
    jwtAuth,
    pathGuard,
  };
}

module.exports = { createMiddleware };
