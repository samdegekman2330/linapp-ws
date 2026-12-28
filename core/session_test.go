package main

import (
	"context"
	"os"
	"path/filepath"
	"testing"

	"github.com/polymorfa/hypermeow/store/sqlstore"
	waLog "github.com/polymorfa/hypermeow/util/log"
	_ "modernc.org/sqlite"
)

// TestSessionStoreOpens verifies the pure-Go SQLite driver + hypermeow
// sqlstore wiring (dialect, foreign_keys pragma, schema upgrade) without
// any network or pairing.
func TestSessionStoreOpens(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "session.db")
	dsn := "file:" + path + "?_pragma=foreign_keys(1)&_pragma=busy_timeout(5000)"
	container, err := sqlstore.New(context.Background(), "sqlite", dsn, waLog.Noop)
	if err != nil {
		t.Fatalf("sqlstore.New: %v", err)
	}
	defer container.Close()
	device, err := container.GetFirstDevice(context.Background())
	if err != nil {
		t.Fatalf("GetFirstDevice: %v", err)
	}
	if device == nil || device.ID != nil {
		t.Fatalf("fresh device should be unpaired, got %+v", device)
	}
	// Sub-stores are initialized by hypermeow after pairing (PutDevice);
	// before that they are nil and the backend guards every access.
	if _, err := os.Stat(path); err != nil {
		t.Fatalf("session db not created: %v", err)
	}
}
