package yazabase

import (
	"bytes"
	"context"
	"database/sql"
	"database/sql/driver"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strings"
)

func init() {
	sql.Register("yazabase", &yazaSQLDriver{})
}

type EngineMode string

const (
	ModeAccelerate EngineMode = "accelerate"
	ModeFull       EngineMode = "full"
)

type EngineConfig struct {
	Mode                EngineMode
	DbDir               string
	DbName              string
	CliPath             string
	RateLimitCapacity   int64
	RateLimitRefillSec  int64
	RateLimitMaxKeys    int64
	RateLimitSharedName string
	JwtAlg              string
	JwtKey              string
	JwtSkewSec          int64
}

type Engine struct {
	Mode    EngineMode
	Limiter *RateLimiter
	Native  *DB
	SQLDB   *sql.DB
}

// SetupEngine boots YAZA in either "accelerate" (native client + security/limiter)
// or "full" (adds registered database/sql.DB handle + multi-algorithm JWT middleware).
func SetupEngine(cfg EngineConfig) (*Engine, error) {
	mode := cfg.Mode
	if mode == "" {
		mode = ModeAccelerate
	}
	if cfg.RateLimitCapacity <= 0 {
		cfg.RateLimitCapacity = 120
	}
	if cfg.RateLimitRefillSec <= 0 {
		cfg.RateLimitRefillSec = 20
	}
	if cfg.RateLimitMaxKeys <= 0 {
		cfg.RateLimitMaxKeys = 65536
	}
	var (
		lim *RateLimiter
		err error
	)
	if cfg.RateLimitSharedName != "" {
		lim, err = NewSharedRateLimiter(cfg.RateLimitSharedName, cfg.RateLimitCapacity, cfg.RateLimitRefillSec, cfg.RateLimitMaxKeys)
	} else {
		lim, err = NewRateLimiter(cfg.RateLimitCapacity, cfg.RateLimitRefillSec, cfg.RateLimitMaxKeys)
	}
	if err != nil {
		return nil, err
	}
	eng := &Engine{Mode: mode, Limiter: lim}
	if cfg.DbDir != "" {
		name := cfg.DbName
		if name == "" {
			name = "main"
		}
		nativeDB, err := Open(cfg.DbDir, name, cfg.CliPath)
		if err != nil {
			lim.Close()
			return nil, err
		}
		eng.Native = nativeDB
		if mode == ModeFull {
			q := url.Values{}
			q.Set("db", name)
			if cfg.CliPath != "" {
				q.Set("bin", cfg.CliPath)
			}
			sqlDB, err := sql.Open("yazabase", cfg.DbDir+"?"+q.Encode())
			if err != nil {
				nativeDB.Close()
				lim.Close()
				return nil, err
			}
			eng.SQLDB = sqlDB
		}
	}
	return eng, nil
}

func (e *Engine) WrapHTTP(cfg EngineConfig, next http.Handler) http.Handler {
	h := next
	if cfg.JwtKey != "" {
		alg := cfg.JwtAlg
		if alg == "" {
			alg = "HS256"
		}
		h = HTTPMiddlewareJWTWithAlg(alg, cfg.JwtKey, cfg.JwtSkewSec, h)
	}
	if e.Limiter != nil {
		h = HTTPMiddlewareRateLimit(e.Limiter, h)
	}
	return h
}

func (e *Engine) Close() error {
	if e.SQLDB != nil {
		_ = e.SQLDB.Close()
		e.SQLDB = nil
	}
	if e.Native != nil {
		_ = e.Native.Close()
		e.Native = nil
	}
	if e.Limiter != nil {
		e.Limiter.Close()
		e.Limiter = nil
	}
	return nil
}

type yazaSQLDriver struct{}

func parseDSN(dsn string) (dirPath, dbName, cliPath string) {
	dbName = "main"
	if idx := strings.IndexByte(dsn, '?'); idx >= 0 {
		dirPath = dsn[:idx]
		if q, err := url.ParseQuery(dsn[idx+1:]); err == nil {
			if d := q.Get("db"); d != "" {
				dbName = d
			}
			cliPath = q.Get("bin")
		}
	} else {
		dirPath = dsn
	}
	if dirPath == "" {
		dirPath = "./yazabase_data"
	}
	return dirPath, dbName, cliPath
}

func (d *yazaSQLDriver) Open(dsn string) (driver.Conn, error) {
	dir, name, cli := parseDSN(dsn)
	db, err := Open(dir, name, cli)
	if err != nil {
		return nil, err
	}
	return &yazaSQLConn{db: db}, nil
}

type yazaSQLConn struct {
	db *DB
}

func namedValuesToAny(args []driver.NamedValue) []any {
	out := make([]any, len(args))
	for i, a := range args {
		out[i] = a.Value
	}
	return out
}

func valuesToAny(args []driver.Value) []any {
	out := make([]any, len(args))
	for i, a := range args {
		out[i] = a
	}
	return out
}

func rowsToValues(cols []string, rows []map[string]any) [][]driver.Value {
	out := make([][]driver.Value, len(rows))
	for rIdx, row := range rows {
		vals := make([]driver.Value, len(cols))
		for cIdx, col := range cols {
			v := row[col]
			switch tv := v.(type) {
			case nil:
				vals[cIdx] = nil
			case json.Number:
				if iv, err := tv.Int64(); err == nil {
					vals[cIdx] = iv
				} else if fv, err := tv.Float64(); err == nil {
					vals[cIdx] = fv
				} else {
					vals[cIdx] = tv.String()
				}
			case bool:
				vals[cIdx] = tv
			case string:
				vals[cIdx] = tv
			default:
				vals[cIdx] = fmt.Sprintf("%v", tv)
			}
		}
		out[rIdx] = vals
	}
	return out
}

func (c *yazaSQLConn) Prepare(query string) (driver.Stmt, error) {
	return &yazaSQLStmt{conn: c, query: query}, nil
}

func (c *yazaSQLConn) Close() error {
	if c.db != nil {
		return c.db.Close()
	}
	return nil
}

func (c *yazaSQLConn) Begin() (driver.Tx, error) {
	if _, err := c.db.Query("BEGIN TRANSACTION;"); err != nil {
		return nil, err
	}
	return &yazaSQLTx{conn: c}, nil
}

func (c *yazaSQLConn) BeginTx(_ context.Context, _ driver.TxOptions) (driver.Tx, error) {
	return c.Begin()
}

func (c *yazaSQLConn) ExecContext(_ context.Context, query string, args []driver.NamedValue) (driver.Result, error) {
	if _, err := c.db.Query(query, namedValuesToAny(args)...); err != nil {
		return nil, err
	}
	return driver.RowsAffected(1), nil
}

func (c *yazaSQLConn) QueryContext(_ context.Context, query string, args []driver.NamedValue) (driver.Rows, error) {
	cols, vals, err := c.queryOrderedColumns(query, namedValuesToAny(args))
	if err != nil {
		return nil, err
	}
	return &yazaSQLRows{cols: cols, rows: vals}, nil
}

func (c *yazaSQLConn) queryOrderedColumns(query string, args []any) ([]string, [][]driver.Value, error) {
	cols, rows, err := c.db.queryOrderedUseNumber(query, args...)
	if err != nil {
		return nil, nil, err
	}
	return cols, rowsToValues(cols, rows), nil
}

// Unused ref cleanup if any
var _ = bytes.NewReader
var _ = errors.New

type yazaSQLTx struct {
	conn *yazaSQLConn
}

func (tx *yazaSQLTx) Commit() error {
	_, err := tx.conn.db.Query("COMMIT;")
	return err
}

func (tx *yazaSQLTx) Rollback() error {
	_, err := tx.conn.db.Query("ROLLBACK;")
	return err
}

type yazaSQLStmt struct {
	conn  *yazaSQLConn
	query string
}

func (s *yazaSQLStmt) Close() error { return nil }
func (s *yazaSQLStmt) NumInput() int { return -1 }

func (s *yazaSQLStmt) Exec(args []driver.Value) (driver.Result, error) {
	if _, err := s.conn.db.Query(s.query, valuesToAny(args)...); err != nil {
		return nil, err
	}
	return driver.RowsAffected(1), nil
}

func (s *yazaSQLStmt) Query(args []driver.Value) (driver.Rows, error) {
	cols, vals, err := s.conn.queryOrderedColumns(s.query, valuesToAny(args))
	if err != nil {
		return nil, err
	}
	return &yazaSQLRows{cols: cols, rows: vals}, nil
}

type yazaSQLRows struct {
	cols []string
	rows [][]driver.Value
	idx  int
}

func (r *yazaSQLRows) Columns() []string { return r.cols }
func (r *yazaSQLRows) Close() error      { return nil }

func (r *yazaSQLRows) Next(dest []driver.Value) error {
	if r.idx >= len(r.rows) {
		return io.EOF
	}
	copy(dest, r.rows[r.idx])
	r.idx++
	return nil
}
