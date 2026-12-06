// Package yazabase provides a native CGo client for YazaBase embedded database.
package yazabase

/*
#include <stdlib.h>
#include "yaza_core_v1.h"
*/
import "C"

import (
	"bytes"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"unsafe"
)

var explicitTypeRe = regexp.MustCompile(`^(boolean|smallint|integer|bigint|double|text|date|uuid|time|timestamp|timestamptz|null|decimal\(\d+,\d+\)):`)

func encodeParam(v any) string {
	switch val := v.(type) {
	case nil:
		return "null:text"
	case bool:
		if val {
			return "boolean:true"
		}
		return "boolean:false"
	case int:
		if val >= -2147483648 && val <= 2147483647 {
			return "integer:" + strconv.Itoa(val)
		}
		return "bigint:" + strconv.Itoa(val)
	case int32:
		return "integer:" + strconv.FormatInt(int64(val), 10)
	case int64:
		if val >= -2147483648 && val <= 2147483647 {
			return "integer:" + strconv.FormatInt(val, 10)
		}
		return "bigint:" + strconv.FormatInt(val, 10)
	case float64:
		return "double:" + strconv.FormatFloat(val, 'g', -1, 64)
	case string:
		if explicitTypeRe.MatchString(val) {
			return val
		}
		return "text:" + val
	default:
		return fmt.Sprintf("text:%v", val)
	}
}

type DB struct {
	handle *C.YazaCoreDbV1
}

func resolveCliBin(cliPath string) string {
	if cliPath != "" {
		return cliPath
	}
	if env := os.Getenv("YAZA_YAZABASE_BIN"); env != "" {
		return env
	}
	return ""
}

// Open initializes a persistent YazaBase core handle backed by YAZA's session pool.
func Open(dirPath, dbName string, optionalCliBin ...string) (*DB, error) {
	absDir, err := filepath.Abs(dirPath)
	if err != nil {
		return nil, err
	}
	if err := os.MkdirAll(absDir, 0755); err != nil {
		return nil, err
	}

	hint := ""
	if len(optionalCliBin) > 0 {
		hint = optionalCliBin[0]
	}
	bin := resolveCliBin(hint)

	var cBin *C.char
	if bin != "" {
		cBin = C.CString(bin)
		defer C.free(unsafe.Pointer(cBin))
	}
	cDir := C.CString(absDir)
	defer C.free(unsafe.Pointer(cDir))
	cName := C.CString(dbName)
	defer C.free(unsafe.Pointer(cName))

	h := C.yaza_core_v1_db_open(cBin, cDir, cName)
	if h == nil {
		return nil, errors.New("failed to open native YazaBase handle")
	}
	return &DB{handle: h}, nil
}

// Query executes SQL against the persistent YazaBase session and returns decoded row maps.
// Native Go parameters (int, int64, float64, bool, nil, string) are auto-boxed cleanly,
// while explicit typed strings ("bigint:42", "text:foo") are preserved verbatim.
func (db *DB) Query(sql string, params ...any) ([]map[string]interface{}, error) {
	_, rows, err := db.queryOrderedDecoded(sql, false, params...)
	return rows, err
}

func (db *DB) queryOrderedUseNumber(sql string, params ...any) ([]string, []map[string]interface{}, error) {
	return db.queryOrderedDecoded(sql, true, params...)
}

func (db *DB) queryOrderedDecoded(sql string, useNumber bool, params ...any) ([]string, []map[string]interface{}, error) {
	if db == nil || db.handle == nil {
		return nil, nil, errors.New("database handle is closed")
	}
	if len(sql) == 0 {
		return nil, nil, errors.New("sql query must not be empty")
	}
	var ptrs **C.char
	var cParams []*C.char
	if len(params) > 0 {
		cParams = make([]*C.char, len(params))
		for i, p := range params {
			cParams[i] = C.CString(encodeParam(p))
		}
		defer func() {
			for _, p := range cParams {
				C.free(unsafe.Pointer(p))
			}
		}()
		ptrs = &cParams[0]
	}

	var outJSON *C.char
	var outLen C.size_t
	rc := C.yaza_core_v1_db_query_json(
		db.handle,
		(*C.char)(unsafe.Pointer(unsafe.StringData(sql))), C.size_t(len(sql)),
		ptrs, C.size_t(len(params)),
		&outJSON, &outLen,
	)
	if rc != C.YAZA_CORE_OK || outJSON == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outJSON))
		return nil, nil, fmt.Errorf("yazabase query error: %s", C.GoString(C.yaza_core_v1_db_last_error(db.handle)))
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outJSON))

	raw := C.GoBytes(unsafe.Pointer(outJSON), C.int(outLen))
	return parseOrderedRowsJSON(raw, useNumber)
}

func parseOrderedRowsJSON(raw []byte, useNumber bool) ([]string, []map[string]interface{}, error) {
	dec := json.NewDecoder(bytes.NewReader(raw))
	if useNumber {
		dec.UseNumber()
	}
	// Expect outer object {"ok":true,"rows":[...]}
	tok, err := dec.Token()
	if err != nil {
		return nil, nil, err
	}
	if delim, ok := tok.(json.Delim); !ok || delim != '{' {
		return nil, nil, errors.New("unexpected JSON response root")
	}
	var cols []string
	var rows []map[string]interface{}
	for dec.More() {
		kTok, err := dec.Token()
		if err != nil {
			return nil, nil, err
		}
		key, _ := kTok.(string)
		if key != "rows" {
			var skip any
			if err := dec.Decode(&skip); err != nil {
				return nil, nil, err
			}
			continue
		}
		arrTok, err := dec.Token()
		if err != nil {
			return nil, nil, err
		}
		if delim, ok := arrTok.(json.Delim); !ok || delim != '[' {
			return nil, nil, errors.New("unexpected rows JSON field")
		}
		for dec.More() {
			rowTok, err := dec.Token()
			if err != nil {
				return nil, nil, err
			}
			if delim, ok := rowTok.(json.Delim); !ok || delim != '{' {
				return nil, nil, errors.New("unexpected row object")
			}
			rowMap := make(map[string]interface{})
			captureCols := (len(rows) == 0)
			for dec.More() {
				ckTok, err := dec.Token()
				if err != nil {
					return nil, nil, err
				}
				ck, _ := ckTok.(string)
				if captureCols {
					cols = append(cols, ck)
				}
				var val any
				if err := dec.Decode(&val); err != nil {
					return nil, nil, err
				}
				rowMap[ck] = val
			}
			if _, err := dec.Token(); err != nil && err != io.EOF {
				return nil, nil, err
			}
			rows = append(rows, rowMap)
		}
		if _, err := dec.Token(); err != nil && err != io.EOF {
			return nil, nil, err
		}
	}
	return cols, rows, nil
}

// Close terminates the persistent session for this database handle.
func (db *DB) Close() error {
	if db != nil && db.handle != nil {
		C.yaza_core_v1_db_close(db.handle)
		db.handle = nil
	}
	return nil
}
