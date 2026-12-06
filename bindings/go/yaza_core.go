// Package yazabase provides YAZA's native Zero-GC Backend Server Core (Rate Limiter,
// HS256 JWT, Anti-Replay Webhooks, Argon2id, XSS Escaping, Path Guard, SSRF Firewall,
// Persistent YazaBase SQL, and Compiled .yz Module Invocation) over CGo.
package yazabase

/*
#cgo CFLAGS: -I${SRCDIR}/../../runtime/include
#cgo darwin LDFLAGS: -L${SRCDIR}/../../build -lyaza_core -Wl,-rpath,${SRCDIR}/../../build
#cgo linux LDFLAGS: -L${SRCDIR}/../../build -lyaza_core -Wl,-rpath,${SRCDIR}/../../build

#include <stdlib.h>
#include "yaza_core_v1.h"
*/
import "C"

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"unsafe"
)

type RateLimitDecision struct {
	Allowed      bool
	Remaining    int64
	RetryAfterMs int64
}

type RateLimiter struct {
	handle int64
}

func Version() string {
	return C.GoString(C.yaza_core_v1_version())
}

func HasArgon2() bool {
	return C.yaza_core_v1_has_argon2() == 1
}

func HasAsymmetricJwt() bool {
	return C.yaza_core_v1_has_asymmetric_jwt() == 1
}

func ConstantTimeEquals(a, b string) bool {
	var ap, bp *C.uint8_t
	if len(a) > 0 {
		ap = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(a)))
	}
	if len(b) > 0 {
		bp = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(b)))
	}
	return C.yaza_core_v1_constant_time_eq(ap, C.size_t(len(a)), bp, C.size_t(len(b))) == 1
}

func NewRateLimiter(capacity, refillPerSec, maxKeys int64) (*RateLimiter, error) {
	h := int64(C.yaza_core_v1_limiter_create(C.int64_t(capacity), C.int64_t(refillPerSec), C.int64_t(maxKeys)))
	if h <= 0 {
		return nil, errors.New("invalid rate limiter parameters")
	}
	return &RateLimiter{handle: h}, nil
}

// NewSharedRateLimiter creates or attaches to a process-shared mmap 64-shard rate limiter.
func NewSharedRateLimiter(shmName string, capacity, refillPerSec, maxKeys int64) (*RateLimiter, error) {
	if len(shmName) == 0 {
		return nil, errors.New("shmName must not be empty")
	}
	cName := C.CString(shmName)
	defer C.free(unsafe.Pointer(cName))
	h := int64(C.yaza_core_v1_limiter_create_shared(cName, C.int64_t(capacity), C.int64_t(refillPerSec), C.int64_t(maxKeys)))
	if h <= 0 {
		return nil, errors.New("failed to create or attach shared memory rate limiter")
	}
	return &RateLimiter{handle: h}, nil
}

// UnlinkSharedRateLimiter removes the named POSIX shared memory segment.
func UnlinkSharedRateLimiter(shmName string) {
	if len(shmName) == 0 {
		return
	}
	cName := C.CString(shmName)
	defer C.free(unsafe.Pointer(cName))
	C.yaza_core_v1_limiter_unlink_shared(cName)
}

func (l *RateLimiter) Allow(key string, cost int64) (RateLimitDecision, error) {
	if l == nil || l.handle <= 0 {
		return RateLimitDecision{}, errors.New("rate limiter handle is closed")
	}
	var kp *C.char
	if len(key) > 0 {
		kp = (*C.char)(unsafe.Pointer(unsafe.StringData(key)))
	}
	var dec C.YazaCoreRateLimitDecisionV1
	rc := C.yaza_core_v1_limiter_allow(C.int64_t(l.handle), kp, C.size_t(len(key)), C.int64_t(cost), &dec)
	if rc == C.YAZA_CORE_ERR_INVALID_ARG {
		return RateLimitDecision{}, errors.New("invalid key or cost")
	}
	return RateLimitDecision{
		Allowed:      dec.allowed == 1,
		Remaining:    int64(dec.remaining),
		RetryAfterMs: int64(dec.retry_after_ms),
	}, nil
}

func (l *RateLimiter) Close() {
	if l != nil && l.handle > 0 {
		C.yaza_core_v1_limiter_destroy(C.int64_t(l.handle))
		l.handle = 0
	}
}

func Sha256Hex(data string) (string, error) {
	var p *C.uint8_t
	if len(data) > 0 {
		p = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(data)))
	}
	var out [65]C.char
	if C.yaza_core_v1_sha256_hex(p, C.size_t(len(data)), &out[0]) != C.YAZA_CORE_OK {
		return "", errors.New("sha256 failed")
	}
	return C.GoString(&out[0]), nil
}

func HmacSha256Hex(key, msg string) (string, error) {
	var kp, mp *C.uint8_t
	if len(key) > 0 {
		kp = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(key)))
	}
	if len(msg) > 0 {
		mp = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(msg)))
	}
	var out [65]C.char
	if C.yaza_core_v1_hmac_sha256_hex(kp, C.size_t(len(key)), mp, C.size_t(len(msg)), &out[0]) != C.YAZA_CORE_OK {
		return "", errors.New("hmac-sha256 failed")
	}
	return C.GoString(&out[0]), nil
}

func JwtSignHS256(claims map[string]any, secret string) (string, error) {
	if len(secret) == 0 {
		return "", errors.New("jwt secret must not be empty")
	}
	raw, err := json.Marshal(claims)
	if err != nil {
		return "", err
	}
	if len(raw) == 0 {
		return "", errors.New("jwt claims must not be empty")
	}
	var outTok *C.char
	var outLen C.size_t
	rc := C.yaza_core_v1_jwt_sign_hs256(
		(*C.char)(unsafe.Pointer(&raw[0])), C.size_t(len(raw)),
		(*C.uint8_t)(unsafe.Pointer(unsafe.StringData(secret))), C.size_t(len(secret)),
		&outTok, &outLen,
	)
	if rc != C.YAZA_CORE_OK || outTok == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outTok))
		return "", errors.New("jwt sign failed")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outTok))
	return C.GoStringN(outTok, C.int(outLen)), nil
}

func JwtVerifyHS256(token, secret string, nowSec, clockSkewSec int64) (map[string]any, error) {
	if len(token) == 0 || len(secret) == 0 {
		return nil, errors.New("token and secret must not be empty")
	}
	var outClaims *C.char
	var outLen C.size_t
	rc := C.yaza_core_v1_jwt_verify_hs256(
		(*C.char)(unsafe.Pointer(unsafe.StringData(token))), C.size_t(len(token)),
		(*C.uint8_t)(unsafe.Pointer(unsafe.StringData(secret))), C.size_t(len(secret)),
		C.int64_t(nowSec), C.int64_t(clockSkewSec),
		&outClaims, &outLen,
	)
	if rc != C.YAZA_CORE_OK || outClaims == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outClaims))
		return nil, errors.New("invalid, tampered, or expired JWT")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outClaims))
	var claims map[string]any
	if err := json.Unmarshal([]byte(C.GoStringN(outClaims, C.int(outLen))), &claims); err != nil {
		return nil, err
	}
	return claims, nil
}

// JwtVerifyAsymmetric verifies RS256, ES256, or EdDSA JWTs against a PEM public key or JWK JSON string.
func JwtVerifyAsymmetric(token, publicKeyOrJwk, expectedAlg string, nowSec, clockSkewSec int64) (map[string]any, error) {
	if len(token) == 0 || len(publicKeyOrJwk) == 0 || len(expectedAlg) == 0 {
		return nil, errors.New("token, public key/JWK, and expectedAlg must not be empty")
	}
	cAlg := C.CString(expectedAlg)
	defer C.free(unsafe.Pointer(cAlg))
	var outClaims *C.char
	var outLen C.size_t
	rc := C.yaza_core_v1_jwt_verify_asymmetric(
		(*C.char)(unsafe.Pointer(unsafe.StringData(token))), C.size_t(len(token)),
		(*C.char)(unsafe.Pointer(unsafe.StringData(publicKeyOrJwk))), C.size_t(len(publicKeyOrJwk)),
		cAlg, C.int64_t(nowSec), C.int64_t(clockSkewSec),
		&outClaims, &outLen,
	)
	if rc != C.YAZA_CORE_OK || outClaims == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outClaims))
		return nil, errors.New("invalid, tampered, or expired asymmetric JWT")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outClaims))
	var claims map[string]any
	if err := json.Unmarshal([]byte(C.GoStringN(outClaims, C.int(outLen))), &claims); err != nil {
		return nil, err
	}
	return claims, nil
}

func WebhookSignV1(timestampSec int64, payload, secret string) (string, error) {
	if len(secret) == 0 {
		return "", errors.New("webhook secret must not be empty")
	}
	var pp *C.uint8_t
	if len(payload) > 0 {
		pp = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(payload)))
	}
	var outHdr *C.char
	var outLen C.size_t
	rc := C.yaza_core_v1_webhook_sign_v1(
		C.int64_t(timestampSec), pp, C.size_t(len(payload)),
		(*C.uint8_t)(unsafe.Pointer(unsafe.StringData(secret))), C.size_t(len(secret)),
		&outHdr, &outLen,
	)
	if rc != C.YAZA_CORE_OK || outHdr == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outHdr))
		return "", errors.New("webhook sign failed")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outHdr))
	return C.GoStringN(outHdr, C.int(outLen)), nil
}

func WebhookVerifyV1(header, payload, secret string, nowSec, toleranceSec int64) bool {
	if len(header) == 0 || len(secret) == 0 {
		return false
	}
	var pp *C.uint8_t
	if len(payload) > 0 {
		pp = (*C.uint8_t)(unsafe.Pointer(unsafe.StringData(payload)))
	}
	return C.yaza_core_v1_webhook_verify_v1(
		(*C.char)(unsafe.Pointer(unsafe.StringData(header))), C.size_t(len(header)),
		pp, C.size_t(len(payload)),
		(*C.uint8_t)(unsafe.Pointer(unsafe.StringData(secret))), C.size_t(len(secret)),
		C.int64_t(nowSec), C.int64_t(toleranceSec),
	) == C.YAZA_CORE_OK
}

func PasswordHash(password string) (string, error) {
	var pp *C.char
	if len(password) > 0 {
		pp = (*C.char)(unsafe.Pointer(unsafe.StringData(password)))
	}
	var outEnc *C.char
	var outLen C.size_t
	rc := C.yaza_core_v1_password_hash(pp, C.size_t(len(password)), &outEnc, &outLen)
	if rc != C.YAZA_CORE_OK || outEnc == nil {
		C.yaza_core_v1_free(unsafe.Pointer(outEnc))
		return "", errors.New("password hash failed")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(outEnc))
	return C.GoStringN(outEnc, C.int(outLen)), nil
}

func PasswordVerify(password, encoded string) bool {
	var pp, ep *C.char
	if len(password) > 0 {
		pp = (*C.char)(unsafe.Pointer(unsafe.StringData(password)))
	}
	if len(encoded) > 0 {
		ep = (*C.char)(unsafe.Pointer(unsafe.StringData(encoded)))
	}
	return C.yaza_core_v1_password_verify(pp, C.size_t(len(password)), ep, C.size_t(len(encoded))) == C.YAZA_CORE_OK
}

func HtmlEscape(input string) (string, error) {
	var ip *C.char
	if len(input) > 0 {
		ip = (*C.char)(unsafe.Pointer(unsafe.StringData(input)))
	}
	var out *C.char
	var outLen C.size_t
	if C.yaza_core_v1_html_escape(ip, C.size_t(len(input)), &out, &outLen) != C.YAZA_CORE_OK || out == nil {
		C.yaza_core_v1_free(unsafe.Pointer(out))
		return "", errors.New("html escape failed")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(out))
	return C.GoStringN(out, C.int(outLen)), nil
}

func CanonicalizePath(rawPath string) (string, error) {
	var rp *C.char
	if len(rawPath) > 0 {
		rp = (*C.char)(unsafe.Pointer(unsafe.StringData(rawPath)))
	}
	var out *C.char
	var outLen C.size_t
	if C.yaza_core_v1_canonicalize_path(rp, C.size_t(len(rawPath)), &out, &outLen) != C.YAZA_CORE_OK || out == nil {
		C.yaza_core_v1_free(unsafe.Pointer(out))
		return "", errors.New("path traversal or invalid escape rejected")
	}
	defer C.yaza_core_v1_free(unsafe.Pointer(out))
	return C.GoStringN(out, C.int(outLen)), nil
}

func IsReservedIP(ip string) (bool, error) {
	var ipPtr *C.char
	if len(ip) > 0 {
		ipPtr = (*C.char)(unsafe.Pointer(unsafe.StringData(ip)))
	}
	rc := C.yaza_core_v1_ssrf_is_reserved_ip(ipPtr, C.size_t(len(ip)))
	if rc < 0 {
		return false, fmt.Errorf("invalid IP address: %s", ip)
	}
	return rc == 1, nil
}

type Module struct {
	mod *C.YazaCoreModuleV1
}

func OpenModule(sharedLibPath string) (*Module, error) {
	cPath := C.CString(sharedLibPath)
	defer C.free(unsafe.Pointer(cPath))
	m := C.yaza_core_v1_module_open(cPath)
	if m == nil {
		return nil, fmt.Errorf("failed to open compiled YAZA module: %s", sharedLibPath)
	}
	return &Module{mod: m}, nil
}

func (m *Module) CallRequest(fnName string, inputs ...string) (string, error) {
	if m == nil || m.mod == nil {
		return "", errors.New("module handle is closed")
	}
	cFn := C.CString(fnName)
	defer C.free(unsafe.Pointer(cFn))

	var cInputs []*C.char
	var lens []C.size_t
	var ptrs **C.char
	var lenPtr *C.size_t
	if len(inputs) > 0 {
		cInputs = make([]*C.char, len(inputs))
		lens = make([]C.size_t, len(inputs))
		for i, s := range inputs {
			cInputs[i] = C.CString(s)
			lens[i] = C.size_t(len(s))
		}
		defer func() {
			for _, p := range cInputs {
				C.free(unsafe.Pointer(p))
			}
		}()
		ptrs = &cInputs[0]
		lenPtr = &lens[0]
	}

	var outData *C.char
	var outLen C.size_t
	var appStatus C.int32_t
	rc := C.yaza_core_v1_module_call_request(m.mod, cFn, ptrs, lenPtr, C.size_t(len(inputs)), &outData, &outLen, &appStatus)
	resStr := ""
	if outData != nil {
		resStr = C.GoStringN(outData, C.int(outLen))
		C.yaza_core_v1_free(unsafe.Pointer(outData))
	}
	if rc != C.YAZA_CORE_OK {
		if resStr != "" {
			return "", errors.New(resStr)
		}
		return "", errors.New(C.GoString(C.yaza_core_v1_module_last_error(m.mod)))
	}
	return resStr, nil
}

func (m *Module) CallNumber(fnName string, args ...int64) (int64, error) {
	if m == nil || m.mod == nil {
		return 0, errors.New("module handle is closed")
	}
	cFn := C.CString(fnName)
	defer C.free(unsafe.Pointer(cFn))
	var cArgs *C.int64_t
	if len(args) > 0 {
		cArgs = (*C.int64_t)(unsafe.Pointer(&args[0]))
	}
	var outVal C.int64_t
	if C.yaza_core_v1_module_call_number(m.mod, cFn, cArgs, C.size_t(len(args)), &outVal) != C.YAZA_CORE_OK {
		return 0, errors.New(C.GoString(C.yaza_core_v1_module_last_error(m.mod)))
	}
	return int64(outVal), nil
}

func (m *Module) Close() {
	if m != nil && m.mod != nil {
		C.yaza_core_v1_module_close(m.mod)
		m.mod = nil
	}
}

// HTTPMiddlewareRateLimit wraps an http.Handler with YAZA's native 64-shard rate limiter.
func HTTPMiddlewareRateLimit(limiter *RateLimiter, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		key := r.RemoteAddr + ":" + r.URL.Path
		dec, err := limiter.Allow(key, 1)
		if err != nil {
			http.Error(w, "rate limiter error", http.StatusInternalServerError)
			return
		}
		w.Header().Set("X-RateLimit-Remaining", strconv.FormatInt(dec.Remaining, 10))
		if !dec.Allowed {
			retrySec := (dec.RetryAfterMs + 999) / 1000
			if retrySec < 1 {
				retrySec = 1
			}
			w.Header().Set("Retry-After", strconv.FormatInt(retrySec, 10))
			http.Error(w, `{"error":"rate_limited"}`, http.StatusTooManyRequests)
			return
		}
		next.ServeHTTP(w, r)
	})
}

type jwtClaimsCtxKey struct{}

// ClaimsFromContext retrieves verified JWT claims attached by HTTPMiddlewareJWT.
func ClaimsFromContext(ctx context.Context) (map[string]any, bool) {
	claims, ok := ctx.Value(jwtClaimsCtxKey{}).(map[string]any)
	return claims, ok
}

// HTTPMiddlewareJWT enforces pinned HS256 JWT Bearer verification via YAZA C core
// and attaches parsed claims to the request context.
func HTTPMiddlewareJWT(secret string, skewSec int64, next http.Handler) http.Handler {
	return HTTPMiddlewareJWTWithAlg("HS256", secret, skewSec, next)
}

// HTTPMiddlewareJWTWithAlg enforces HS256, RS256, ES256, or EdDSA JWT verification.
func HTTPMiddlewareJWTWithAlg(alg, secretOrPublicKey string, skewSec int64, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		auth := r.Header.Get("Authorization")
		if !strings.HasPrefix(auth, "Bearer ") {
			http.Error(w, `{"error":"unauthorized"}`, http.StatusUnauthorized)
			return
		}
		tok := strings.TrimPrefix(auth, "Bearer ")
		var claims map[string]any
		var err error
		if alg == "" || alg == "HS256" {
			claims, err = JwtVerifyHS256(tok, secretOrPublicKey, 0, skewSec)
		} else {
			claims, err = JwtVerifyAsymmetric(tok, secretOrPublicKey, alg, 0, skewSec)
		}
		if err != nil {
			http.Error(w, `{"error":"unauthorized"}`, http.StatusUnauthorized)
			return
		}
		ctx := context.WithValue(r.Context(), jwtClaimsCtxKey{}, claims)
		next.ServeHTTP(w, r.WithContext(ctx))
	})
}
