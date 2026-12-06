# YAZA Backend Server Core — Node.js / Express / Fastify / Next.js (`yazabase`)

Zero-GC native C11 N-API addon (`yaza_node_native.node` + `libyaza_core`) exposing high-throughput backend security, rate limiting, persistent YazaBase SQL, and compiled `.yz` modules directly into Node.js without spawning child processes on the hot path.

## Build & Run
```sh
cd bindings/node
npm run build
npm test
```

## Express / HTTP Middleware Usage
```js
const express = require('express');
const { YazaSecurity, YazaBaseClient, middleware } = require('yazabase');

const app = express();
app.use(middleware.pathGuard());
app.use(middleware.rateLimit({ capacity: 120, refillPerSec: 20 }));

app.get('/me', middleware.jwtAuth({ secret: process.env.JWT_SECRET }), (req, res) => {
  res.json({ claims: req.yazaClaims });
});
```
