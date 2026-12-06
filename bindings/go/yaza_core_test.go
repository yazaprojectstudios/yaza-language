package yazabase

import (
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
}
