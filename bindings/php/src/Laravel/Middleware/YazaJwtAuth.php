<?php

declare(strict_types=1);

namespace Yaza\Core\Laravel\Middleware;

use Closure;
use Throwable;
use Yaza\Core\YazaSecurity;

/**
 * Laravel HTTP Middleware enforcing algorithm-pinned HS256 JWT verification via YAZA C core.
 */
final class YazaJwtAuth
{
    private string $secret;
    private int $clockSkewSec;

    public function __construct(?string $secret = null, int $clockSkewSec = 5)
    {
        $this->secret = $secret ?? (string)(getenv('YAZA_JWT_SECRET') ?: '');
        $this->clockSkewSec = $clockSkewSec;
    }

    /**
     * @param object $request
     * @param Closure $next
     * @return mixed
     */
    public function handle($request, Closure $next)
    {
        $authHeader = '';
        if (method_exists($request, 'header')) {
            $authHeader = (string)$request->header('Authorization', '');
        } elseif (isset($_SERVER['HTTP_AUTHORIZATION'])) {
            $authHeader = (string)$_SERVER['HTTP_AUTHORIZATION'];
        }

        if ($this->secret === '' || !str_starts_with($authHeader, 'Bearer ')) {
            return $this->unauthorized('Missing Bearer token or JWT secret.');
        }

        $token = substr($authHeader, 7);
        try {
            $claims = YazaSecurity::jwtVerifyHs256($token, $this->secret, $this->clockSkewSec);
        } catch (Throwable $e) {
            return $this->unauthorized('Invalid or expired JWT token.');
        }

        if (is_object($request) && property_exists($request, 'attributes') && is_object($request->attributes) && method_exists($request->attributes, 'set')) {
            $request->attributes->set('yaza_jwt_claims', $claims);
        } elseif (is_object($request)) {
            $request->yazaClaims = $claims;
        }

        return $next($request);
    }

    private function unauthorized(string $message)
    {
        if (function_exists('response')) {
            return response()->json(['error' => 'unauthorized', 'message' => $message], 401);
        }
        return ['status' => 401, 'body' => ['error' => 'unauthorized', 'message' => $message]];
    }
}
