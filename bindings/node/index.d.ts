export interface RateLimitDecision {
  allowed: boolean;
  remaining: number;
  retryAfterMs: number;
}

export class YazaRateLimiter {
  constructor(capacity?: number, refillPerSec?: number, maxKeys?: number);
  allow(key: string, cost?: number): RateLimitDecision;
  close(): void;
}

export const YazaSecurity: {
  version(): string;
  hasArgon2(): boolean;
  constantTimeEquals(a: string, b: string): boolean;
  sha256Hex(data: string): string;
  hmacSha256Hex(key: string, msg: string): string;
  jwtSignHs256(claims: Record<string, unknown> | string, secret: string): string;
  jwtVerifyHs256(token: string, secret: string, clockSkewSec?: number, nowSec?: number): Record<string, unknown>;
  webhookSignV1(payload: string | Record<string, unknown>, secret: string, timestampSec?: number): string;
  webhookVerifyV1(header: string, payload: string | Record<string, unknown>, secret: string, toleranceSec?: number, nowSec?: number): boolean;
  passwordHash(password: string): string;
  passwordVerify(password: string, encodedHash: string): boolean;
  htmlEscape(input: string): string;
  canonicalizePath(rawPath: string): string;
  isReservedIp(ip: string): boolean;
};

export type YazaParam = string | number | bigint | boolean | null | undefined;
export type YazaCellValue = string | number | boolean | null;

export class YazaBaseClient {
  constructor(dirPath: string, dbName?: string, cliPath?: string | null);
  query(sql: string, params?: YazaParam[]): Array<Record<string, YazaCellValue>>;
  close(): void;
}

export class YazaModule {
  constructor(sharedLibPath: string);
  callRequest(fnName: string, ...inputs: string[]): string;
  callNumber(fnName: string, ...args: number[]): number;
  close(): void;
}

export function connect(dirPath: string, dbName?: string, cliPath?: string | null): YazaBaseClient;

export const middleware: {
  rateLimit(options?: { capacity?: number; refillPerSec?: number; maxKeys?: number; cost?: number; keyFn?: (req: any) => string }): any;
  jwtAuth(options?: { secret?: string; clockSkewSec?: number }): any;
  pathGuard(): any;
};
