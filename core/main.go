package main

import (
	"bufio"
	"encoding/json"
	"flag"
	"os"
	"path/filepath"
	"time"
)

type backend interface {
	handle(cmd Command)
	close()
}

// dataDir resolves $XDG_DATA_HOME/linapp-ws or ~/.local/share/linapp-ws.
func dataDir(override string) string {
	if override != "" {
		return override
	}
	if x := os.Getenv("XDG_DATA_HOME"); x != "" {
		return filepath.Join(x, "linapp-ws")
	}
	home, err := os.UserHomeDir()
	if err != nil {
		home = "."
	}
	return filepath.Join(home, ".local", "share", "linapp-ws")
}

func main() {
	mock := flag.Bool("mock", false, "run with fake data, no network")
	dirFlag := flag.String("data-dir", "", "override data directory (default $XDG_DATA_HOME/linapp-ws)")
	flag.Parse()

	dir := dataDir(*dirFlag)
	if err := os.MkdirAll(dir, 0o700); err != nil {
		logf("cannot create data dir: %v", err)
		os.Exit(1)
	}
	_ = os.Chmod(dir, 0o700)
	mediaDir := filepath.Join(dir, "media")
	_ = os.MkdirAll(mediaDir, 0o700)

	em := newEmitter()
	st := newStore(filepath.Join(dir, "cache.json"))
	if !*mock {
		st.load()
	}

	var be backend
	if *mock {
		be = newMockBackend(em, st)
	} else {
		be = newRealBackend(em, st, dir, mediaDir)
	}

	// Persist the chat/message cache periodically and on exit.
	stopSave := make(chan struct{})
	go func() {
		t := time.NewTicker(5 * time.Second)
		defer t.Stop()
		for {
			select {
			case <-t.C:
				st.save()
			case <-stopSave:
				return
			}
		}
	}()

	scanner := bufio.NewScanner(os.Stdin)
	// Audio/video frames arrive base64-encoded on one line; allow big lines.
	scanner.Buffer(make([]byte, 64*1024), 32*1024*1024)
	for scanner.Scan() {
		line := scanner.Bytes()
		if len(line) == 0 {
			continue
		}
		var cmd Command
		if err := json.Unmarshal(line, &cmd); err != nil {
			em.errorf("invalid command JSON: %v", err)
			continue
		}
		if cmd.Cmd == "quit" {
			break
		}
		be.handle(cmd)
	}
	close(stopSave)
	be.close()
	st.save()
	logf("bye")
}
