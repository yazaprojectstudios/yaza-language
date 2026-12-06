package yazabase

import (
	"crypto/ecdsa"
	"crypto/ed25519"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/rsa"
	"crypto/sha256"
	"crypto/x509"
	"database/sql"
	"encoding/base64"
	"encoding/json"
	"encoding/pem"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestYazaCoreAndYazaBase(t *testing.T) {
	if v := Version(); v == "" {
		t.Fatal("expected non-empty YAZA core version")
	}

	lim, err := NewRateLimiter(2, 1, 256)
	if err != nil {
		t.Fatal(err)
	}
	defer lim.Close()

	d1, err := lim.Allow("user:1", 1)
	if err != nil || !d1.Allowed {
		t.Fatalf("expected 1st request allowed, got %+v err=%v", d1, err)
	}
	d2, err := lim.Allow("user:1", 1)
	if err != nil || !d2.Allowed {
		t.Fatalf("expected 2nd request allowed, got %+v err=%v", d2, err)
	}
	d3, err := lim.Allow("user:1", 1)
	if err != nil || d3.Allowed {
		t.Fatalf("expected 3rd request blocked, got %+v err=%v", d3, err)
	}

	now := time.Now().Unix()
	tok, err := JwtSignHS256(map[string]any{"sub": "go-1", "exp": now + 60}, "go-secret")
	if err != nil {
		t.Fatal(err)
	}
	claims, err := JwtVerifyHS256(tok, "go-secret", now, 5)
	if err != nil || claims["sub"] != "go-1" {
		t.Fatalf("unexpected jwt claims: %+v err=%v", claims, err)
	}
	if _, err := JwtVerifyHS256("eyJhbGciOiJub25lIn0.eyJzdWIiOiIxIn0.abc", "go-secret", now, 5); err == nil {
		t.Fatal("expected alg=none JWT rejection")
	}

	// Verify HTTP middlewares + ClaimsFromContext
	var seenSub any
	okHandler := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if c, ok := ClaimsFromContext(r.Context()); ok {
			seenSub = c["sub"]
		}
		w.WriteHeader(200)
	})
	mwLim, _ := NewRateLimiter(1, 1, 128)
	defer mwLim.Close()
	mw := HTTPMiddlewareRateLimit(mwLim, HTTPMiddlewareJWT("go-secret", 5, okHandler))

	req1 := httptest.NewRequest("GET", "/items", nil)
	req1.RemoteAddr = "1.2.3.4:1000"
	req1.Header.Set("Authorization", "Bearer "+tok)
	rec1 := httptest.NewRecorder()
	mw.ServeHTTP(rec1, req1)
	if rec1.Code != 200 || seenSub != "go-1" {
		t.Fatalf("expected 200 with context claims on first request, got code=%d sub=%v", rec1.Code, seenSub)
	}
	rec2 := httptest.NewRecorder()
	mw.ServeHTTP(rec2, req1)
	if rec2.Code != 429 {
		t.Fatalf("expected 429 on second request, got %d", rec2.Code)
	}

	esc, err := HtmlEscape("<script>x</script>")
	if err != nil || esc != "&lt;script&gt;x&lt;&#x2F;script&gt;" {
		t.Fatalf("unexpected html escape: %q err=%v", esc, err)
	}
	if _, err := CanonicalizePath("/../../etc/passwd"); err == nil {
		t.Fatal("expected traversal rejection")
	}
	res, err := IsReservedIP("169.254.169.254")
	if err != nil || !res {
		t.Fatalf("expected metadata IP blocked, res=%v err=%v", res, err)
	}

	dbDir := filepath.Join(os.TempDir(), "yazabase_go_test")
	_ = os.RemoveAll(dbDir)
	binPath, _ := filepath.Abs("../../build/yazabase-cli")
	db, err := Open(dbDir, "main", binPath)
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()

	if _, err := db.Query("CREATE TABLE notes (id integer primary key, body text);"); err != nil {
		t.Fatal(err)
	}
	if _, err := db.Query("INSERT INTO notes VALUES (?, ?);", 1, "https://go.yaza:8080/ok"); err != nil {
		t.Fatal(err)
	}
	rows, err := db.Query("SELECT * FROM notes WHERE id = ?;", 1)
	if err != nil || len(rows) != 1 || rows[0]["body"] != "https://go.yaza:8080/ok" {
		t.Fatalf("unexpected rows: %+v err=%v", rows, err)
	}
	if idVal, ok := rows[0]["id"].(float64); !ok || idVal != 1 {
		t.Fatalf("expected typed numeric id=1, got %T %v", rows[0]["id"], rows[0]["id"])
	}
	if _, err := db.Query("CREATE TABLE metrics (id integer primary key, ratio double, active boolean, note text);"); err != nil {
		t.Fatal(err)
	}
	if _, err := db.Query("INSERT INTO metrics VALUES (?, ?, ?, ?);", 3, 4.5, true, nil); err != nil {
		t.Fatal(err)
	}
	mRows, err := db.Query("SELECT * FROM metrics WHERE id = ?;", 3)
	if err != nil || len(mRows) != 1 || mRows[0]["active"] != true || mRows[0]["ratio"] != 4.5 || mRows[0]["note"] != nil {
		t.Fatalf("unexpected typed metric rows: %+v err=%v", mRows, err)
	}

	// Mode 2 Full Engine: database/sql driver + RS256 / ES256 / EdDSA asymmetric JWTs
	sqlDir := filepath.Join(os.TempDir(), "yazabase_go_sql_test")
	_ = os.RemoveAll(sqlDir)
	eng, err := SetupEngine(EngineConfig{
		Mode:    ModeFull,
		DbDir:   sqlDir,
		DbName:  "app",
		CliPath: binPath,
	})
	if err != nil {
		t.Fatal(err)
	}
	defer eng.Close()

	if _, err := eng.SQLDB.Exec("CREATE TABLE invoices (id integer primary key, title text, amount double, paid boolean);"); err != nil {
		t.Fatal(err)
	}
	tx, err := eng.SQLDB.Begin()
	if err != nil {
		t.Fatal(err)
	}
	if _, err := tx.Exec("INSERT INTO invoices VALUES (?, ?, ?, ?);", 50, "Go SQL Driver", 19.25, true); err != nil {
		t.Fatal(err)
	}
	if err := tx.Commit(); err != nil {
		t.Fatal(err)
	}
	var invID int64
	var invTitle string
	var invAmt float64
	var invPaid bool
	if err := eng.SQLDB.QueryRow("SELECT id, title, amount, paid FROM invoices WHERE id = ?;", 50).Scan(&invID, &invTitle, &invAmt, &invPaid); err != nil {
		t.Fatal(err)
	}
	if invID != 50 || invTitle != "Go SQL Driver" || invAmt != 19.25 || !invPaid {
		t.Fatalf("unexpected database/sql scan values: %d %q %f %v", invID, invTitle, invAmt, invPaid)
	}

	if HasAsymmetricJwt() {
		testAsymmetricJWTs(t, now)
	}

	shmName := "go_shm_test"
	UnlinkSharedRateLimiter(shmName)
	defer UnlinkSharedRateLimiter(shmName)
	sh1, err := NewSharedRateLimiter(shmName, 2, 1, 256)
	if err != nil {
		t.Fatal(err)
	}
	defer sh1.Close()
	sh2, err := NewSharedRateLimiter(shmName, 2, 1, 256)
	if err != nil {
		t.Fatal(err)
	}
	defer sh2.Close()
	if d, err := sh1.Allow("go:shm", 1); err != nil || !d.Allowed {
		t.Fatalf("expected 1st SHM allow, got %+v err=%v", d, err)
	}
	if d, err := sh2.Allow("go:shm", 1); err != nil || !d.Allowed {
		t.Fatalf("expected 2nd SHM allow, got %+v err=%v", d, err)
	}
	if d, err := sh1.Allow("go:shm", 1); err != nil || d.Allowed {
		t.Fatalf("expected 3rd SHM deny, got %+v err=%v", d, err)
	}
}

func makeSignedJWT(header any, claims any, sign func([]byte) ([]byte, error)) string {
	hb, _ := json.Marshal(header)
	pb, _ := json.Marshal(claims)
	input := base64.RawURLEncoding.EncodeToString(hb) + "." + base64.RawURLEncoding.EncodeToString(pb)
	sig, err := sign([]byte(input))
	if err != nil {
		panic(err)
	}
	return input + "." + base64.RawURLEncoding.EncodeToString(sig)
}

func testAsymmetricJWTs(t *testing.T, now int64) {
	t.Helper()
	claims := map[string]any{"sub": "asym-user", "iat": float64(now) - 1.5, "exp": float64(now) + 60.5}

	// RS256
	rsaPriv, _ := rsa.GenerateKey(rand.Reader, 2048)
	rsaPubDer, _ := x509.MarshalPKIXPublicKey(&rsaPriv.PublicKey)
	rsaPem := string(pem.EncodeToMemory(&pem.Block{Type: "PUBLIC KEY", Bytes: rsaPubDer}))
	rsTok := makeSignedJWT(map[string]string{"alg": "RS256", "typ": "JWT"}, claims, func(msg []byte) ([]byte, error) {
		h := sha256.Sum256(msg)
		return rsa.SignPKCS1v15(rand.Reader, rsaPriv, 5 /* crypto.SHA256 */, h[:])
	})
	c1, err := JwtVerifyAsymmetric(rsTok, rsaPem, "RS256", now, 5)
	if err != nil || c1["sub"] != "asym-user" {
		t.Fatalf("RS256 verify failed: %+v err=%v", c1, err)
	}
	if _, err := JwtVerifyAsymmetric(rsTok, rsaPem, "ES256", now, 5); err == nil {
		t.Fatal("expected ES256 alg pinning failure against RS256 token")
	}

	// ES256 (P-256 IEEE P1363 64-byte signature)
	ecPriv, _ := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	ecPubDer, _ := x509.MarshalPKIXPublicKey(&ecPriv.PublicKey)
	ecPem := string(pem.EncodeToMemory(&pem.Block{Type: "PUBLIC KEY", Bytes: ecPubDer}))
	esTok := makeSignedJWT(map[string]string{"alg": "ES256", "typ": "JWT"}, claims, func(msg []byte) ([]byte, error) {
		h := sha256.Sum256(msg)
		r, s, err := ecdsa.Sign(rand.Reader, ecPriv, h[:])
		if err != nil {
			return nil, err
		}
		sig := make([]byte, 64)
		r.FillBytes(sig[:32])
		s.FillBytes(sig[32:])
		return sig, nil
	})
	c2, err := JwtVerifyAsymmetric(esTok, ecPem, "ES256", now, 5)
	if err != nil || c2["sub"] != "asym-user" {
		t.Fatalf("ES256 verify failed: %+v err=%v", c2, err)
	}

	// EdDSA (Ed25519)
	edPub, edPriv, _ := ed25519.GenerateKey(rand.Reader)
	edPubDer, _ := x509.MarshalPKIXPublicKey(edPub)
	edPem := string(pem.EncodeToMemory(&pem.Block{Type: "PUBLIC KEY", Bytes: edPubDer}))
	edTok := makeSignedJWT(map[string]string{"alg": "EdDSA", "typ": "JWT"}, claims, func(msg []byte) ([]byte, error) {
		return ed25519.Sign(edPriv, msg), nil
	})
	c3, err := JwtVerifyAsymmetric(edTok, edPem, "EdDSA", now, 5)
	if err != nil || c3["sub"] != "asym-user" {
		t.Fatalf("EdDSA verify failed: %+v err=%v", c3, err)
	}

	// Unused sql import check cleanly
	_ = sql.ErrNoRows
}
