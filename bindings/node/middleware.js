function createMiddleware({ YazaRateLimiter, YazaSecurity }) {
  /**
   * Express / Connect rate-limit middleware powered by YAZA's 64-shard native C core.
   */
  function rateLimit(options = {}) {
    const capacity = options.capacity ?? 120;
    const refillPerSec = options.refillPerSec ?? 20;
    const maxKeys = options.maxKeys ?? 65536;
    const cost = options.cost ?? 1;
    const sharedName = options.sharedName || process.env.YAZA_RL_SHARED_NAME || null;
    const clusterStore = options.clusterStore || null;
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

    const limiter = new YazaRateLimiter(
      capacity,
      refillPerSec,
      maxKeys,
      sharedName ? { sharedName } : {}
    );

    function send429(res, retryAfterMs) {
      const retrySec = Math.max(1, Math.ceil(retryAfterMs / 1000));
      if (typeof res.setHeader === 'function') {
        res.setHeader('X-RateLimit-Remaining', '0');
        res.setHeader('Retry-After', String(retrySec));
      }
      if (typeof res.status === 'function' && typeof res.json === 'function') {
        return res.status(429).json({
          error: 'rate_limited',
          retryAfterMs,
        });
      }
      res.statusCode = 429;
      if (typeof res.setHeader === 'function') res.setHeader('Content-Type', 'application/json');
      return res.end(JSON.stringify({ error: 'rate_limited', retryAfterMs }));
    }

    function expressRateLimit(req, res, next) {
      const rlKey = String(keyFn(req));
      const decision = limiter.allow(rlKey, cost);
      if (typeof res.setHeader === 'function') {
        res.setHeader('X-RateLimit-Remaining', String(decision.remaining));
      }
      if (!decision.allowed) {
        return send429(res, decision.retryAfterMs);
      }
      if (clusterStore && typeof clusterStore.allow === 'function') {
        Promise.resolve(clusterStore.allow(rlKey, cost))
          .then((cd) => {
            if (cd && cd.allowed === false) {
              return send429(res, cd.retryAfterMs ?? 1000);
            }
            return next();
          })
          .catch(() => next());
        return;
      }
      return next();
    }

    expressRateLimit.close = () => limiter.close();
    return expressRateLimit;
  }

  /**
   * Express / Connect pinned JWT Bearer auth middleware supporting HS256 and RS256/ES256/EdDSA
   * (with PEM, single JWK, or JWKS key matching by `kid`).
   */
  function jwtAuth(options = {}) {
    const alg = options.alg || 'HS256';
    const secret = options.secret || process.env.YAZA_JWT_SECRET;
    const publicKey = options.publicKey || options.jwk || process.env.YAZA_JWT_PUBLIC_KEY;
    const jwks = options.jwks || null;
    if (alg === 'HS256' && !secret) {
      throw new Error('Yaza middleware.jwtAuth (HS256) requires a non-empty `secret`.');
    }
    if (alg !== 'HS256' && !publicKey && !jwks) {
      throw new Error(`Yaza middleware.jwtAuth (${alg}) requires \`publicKey\`, \`jwk\`, or \`jwks\`.`);
    }
    const clockSkewSec = options.clockSkewSec ?? 5;

    function resolveKeyForToken(token) {
      if (!jwks || !Array.isArray(jwks.keys)) return publicKey;
      const dot = token.indexOf('.');
      if (dot <= 0) return null;
      try {
        const hdr = JSON.parse(Buffer.from(token.slice(0, dot), 'base64url').toString('utf8'));
        if (hdr.kid) {
          const found = jwks.keys.find((k) => k.kid === hdr.kid);
          if (found) return found;
        }
        return jwks.keys[0] || null;
      } catch (_) {
        return null;
      }
    }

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
      const token = hdr.slice(7);
      try {
        if (alg === 'HS256') {
          req.yazaClaims = YazaSecurity.jwtVerifyHs256(token, secret, clockSkewSec);
        } else {
          const k = resolveKeyForToken(token);
          if (!k) throw new Error('No matching JWK found');
          req.yazaClaims = YazaSecurity.jwtVerifyAsymmetric(token, k, alg, clockSkewSec);
        }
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
