export interface RateLimitDecision {
  allowed: boolean;
  remaining: number;
  retryAfterMs: number;
}

export class YazaRateLimiter {
  constructor(capacity?: number, refillPerSec?: number, maxKeys?: number, options?: { sharedName?: string });
  static unlinkShared(sharedName: string): void;
  allow(key: string, cost?: number): RateLimitDecision;
  close(): void;
}

export const YazaSecurity: {
  version(): string;
  hasArgon2(): boolean;
  hasAsymmetricJwt(): boolean;
  constantTimeEquals(a: string, b: string): boolean;
  sha256Hex(data: string): string;
  hmacSha256Hex(key: string, msg: string): string;
  jwtSignHs256(claims: Record<string, unknown> | string, secret: string): string;
  jwtVerifyHs256(token: string, secret: string, clockSkewSec?: number, nowSec?: number): Record<string, unknown>;
  jwtVerifyAsymmetric(token: string, publicKeyOrJwk: string | Record<string, unknown>, expectedAlg?: 'RS256' | 'ES256' | 'EdDSA', clockSkewSec?: number, nowSec?: number): Record<string, unknown>;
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

export class PgCompatPool {
  constructor(client: YazaBaseClient);
  query(sqlOrConfig: string | { text: string; values?: YazaParam[] }, values?: YazaParam[]): Promise<{ rows: Array<Record<string, YazaCellValue>>; rowCount: number }>;
  connect(): Promise<{ query: PgCompatPool['query']; release(): void }>;
  end(): Promise<void>;
}

export class SqliteCompatDatabase {
  constructor(client: YazaBaseClient);
  prepare(sql: string): {
    run(...params: YazaParam[]): { changes: number };
    get(...params: YazaParam[]): Record<string, YazaCellValue> | undefined;
    all(...params: YazaParam[]): Array<Record<string, YazaCellValue>>;
  };
  exec(sql: string): this;
  close(): void;
}

export function createEngine(options?: {
  mode?: 'accelerate' | 'full';
  dbDir?: string;
  dbName?: string;
  cliPath?: string | null;
  rateLimitCapacity?: number;
  rateLimitRefillPerSec?: number;
  rateLimitMaxKeys?: number;
}): {
  mode: 'accelerate' | 'full';
  limiter: YazaRateLimiter;
  security: typeof YazaSecurity;
  db: YazaBaseClient | null;
  pg: PgCompatPool | null;
  sqlite: SqliteCompatDatabase | null;
  middleware: typeof middleware;
  close(): void;
};

export function connect(dirPath: string, dbName?: string, cliPath?: string | null): YazaBaseClient;

export const middleware: {
  rateLimit(options?: {
    capacity?: number;
    refillPerSec?: number;
    maxKeys?: number;
    cost?: number;
    sharedName?: string;
    clusterStore?: { allow(key: string, cost: number): Promise<{ allowed: boolean; retryAfterMs?: number }> | { allowed: boolean; retryAfterMs?: number } };
    keyFn?: (req: any) => string;
  }): any;
  jwtAuth(options?: {
    alg?: 'HS256' | 'RS256' | 'ES256' | 'EdDSA';
    secret?: string;
    publicKey?: string | Record<string, unknown>;
    jwk?: Record<string, unknown>;
    jwks?: { keys: Array<Record<string, unknown>> };
    clockSkewSec?: number;
  }): any;
  pathGuard(): any;
};
