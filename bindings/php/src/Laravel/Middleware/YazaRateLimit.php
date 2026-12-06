<?php

declare(strict_types=1);

namespace Yaza\Core\Laravel\Middleware;

use Closure;
use Yaza\Core\YazaRateLimiter;

/**
 * Laravel HTTP Middleware backed by YAZA's 64-shard native C rate limiter.
 */
final class YazaRateLimit
{
    private YazaRateLimiter $limiter;

    public function __construct(?YazaRateLimiter $limiter = null)
    {
        $this->limiter = $limiter ?? YazaRateLimiter::create(120, 20, 65536);
    }

    /**
     * @param object $request Laravel Request (must expose ip() or ->attributes)
     * @param Closure $next
     * @return mixed
     */
    public function handle($request, Closure $next, int $cost = 1)
    {
        $ip = method_exists($request, 'ip') ? (string)$request->ip() : ($_SERVER['REMOTE_ADDR'] ?? '127.0.0.1');
        $path = method_exists($request, 'path') ? (string)$request->path() : ($_SERVER['REQUEST_URI'] ?? '/');
        $key = $ip . ':' . $path;
        $decision = $this->limiter->allow($key, $cost);

        if (!$decision['allowed']) {
            $retrySec = max(1, (int)ceil($decision['retry_after_ms'] / 1000));
            if (function_exists('response')) {
                return response()->json([
                    'error' => 'rate_limited',
                    'retry_after_ms' => $decision['retry_after_ms'],
                ], 429, [
                    'Retry-After' => (string)$retrySec,
                    'X-RateLimit-Remaining' => '0',
                ]);
            }
            return [
                'status' => 429,
                'headers' => ['Retry-After' => (string)$retrySec, 'X-RateLimit-Remaining' => '0'],
                'body' => ['error' => 'rate_limited', 'retry_after_ms' => $decision['retry_after_ms']],
            ];
        }

        $response = $next($request);
        if (is_object($response) && isset($response->headers) && method_exists($response->headers, 'set')) {
            $response->headers->set('X-RateLimit-Remaining', (string)$decision['remaining']);
        }
        return $response;
    }
}
