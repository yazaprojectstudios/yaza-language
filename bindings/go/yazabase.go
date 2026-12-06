// Package yazabase provides a native CGo client for YazaBase embedded database.
package yazabase

/*
#include <stdlib.h>
#include "yaza_core_v1.h"
*/
import "C"

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"unsafe"
)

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
func (db *DB) Query(sql string, typedParams ...string) ([]map[string]interface{}, error) {
	if db == nil || db.handle == nil {
		return nil, errors.New("database handle is closed")
	}
	var ptrs **C.char
	var cParams []*C.char
	if len(typedParams) > 0 {
		cParams = make([]*C.char, len(typedParams))
		for i, p := range typedParams {
			cParams[i] = C.CString(p)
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
		ptrs, C.size_t(len(typedParams)),
		&outJSON, &outLen,
	)
	if rc != C.YAZA_CORE_OK || outJSON == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outJSON))
		return nil, fmt.Errorf("yazabase query error: %s", C.GoString(C.yaza_core_v1_db_last_error(db.handle)))
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outJSON))

	var payload struct {
		Rows []map[string]interface{} `json:"rows"`
	}
	if err := json.Unmarshal([]byte(C.GoStringN(outJSON, C.int(outLen))), &payload); err != nil {
		return nil, err
	}
	return payload.Rows, nil
}

// Close terminates the persistent session for this database handle.
func (db *DB) Close() error {
	if db != nil && db.handle != nil {
		C.yaza_core_v1_db_close(db.handle)
		db.handle = nil
	}
	return nil
}
