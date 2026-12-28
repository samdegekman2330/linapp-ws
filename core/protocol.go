// LinApp-WS core: native WhatsApp client core speaking JSON lines.
//
// stdin:  one JSON command per line (see Command).
// stdout: one JSON event per line (see the emit* helpers / Event structs).
// stderr: human logs only; never secrets, never the QR payload.
package main

import (
	"encoding/json"
	"fmt"
	"os"
	"sync"
)

// Command is a single stdin line from the GUI.
type Command struct {
	Cmd     string `json:"cmd"`
	JID     string `json:"jid,omitempty"`
	Text    string `json:"text,omitempty"`
	Path    string `json:"path,omitempty"`
	Caption string `json:"caption,omitempty"`
	Action  string `json:"action,omitempty"`
	Value   bool   `json:"value,omitempty"`
	Video   bool   `json:"video,omitempty"`
	Muted   bool   `json:"muted,omitempty"`
	On      bool   `json:"on,omitempty"`
	Data    string `json:"data,omitempty"` // base64 payload for audio_in / video_in
}

// Chat is the chat-list entry sent to the GUI.
type Chat struct {
	JID      string `json:"jid"`
	Name     string `json:"name"`
	Preview  string `json:"preview"`
	TS       int64  `json:"ts"` // unix seconds of last message
	Unread   int    `json:"unread"`
	Pinned   bool   `json:"pinned"`
	Archived bool   `json:"archived"`
	Muted    bool   `json:"muted"`
	Group    bool   `json:"group"`
	Bot      bool   `json:"bot"`
	Avatar   string `json:"avatar"` // URL or local path, "" if unknown
}

// Message is a single chat message sent to the GUI.
type Message struct {
	ID         string `json:"id"`
	FromMe     bool   `json:"fromMe"`
	SenderName string `json:"senderName"`
	Text       string `json:"text"`
	TS         int64  `json:"ts"` // unix seconds
	Kind       string `json:"kind"`
	Media      string `json:"media"` // local cache path for downloaded media, "" otherwise
	Reactions  string `json:"reactions,omitempty"`
}

// emitter serializes JSON-line events onto stdout.
type emitter struct {
	mu  sync.Mutex
	enc *json.Encoder
}

func newEmitter() *emitter {
	enc := json.NewEncoder(os.Stdout)
	enc.SetEscapeHTML(false)
	return &emitter{enc: enc}
}

func (e *emitter) emit(v any) {
	e.mu.Lock()
	defer e.mu.Unlock()
	if err := e.enc.Encode(v); err != nil {
		fmt.Fprintf(os.Stderr, "wacore: emit failed: %v\n", err)
	}
}

func (e *emitter) status(state, text, qrPNGB64 string) {
	e.emit(map[string]any{
		"type": "status", "state": state, "text": text, "qr_png_base64": qrPNGB64,
	})
}

func (e *emitter) chats(chats []Chat) {
	if chats == nil {
		chats = []Chat{}
	}
	e.emit(map[string]any{"type": "chats", "chats": chats})
}

func (e *emitter) messages(jid string, msgs []Message) {
	if msgs == nil {
		msgs = []Message{}
	}
	e.emit(map[string]any{"type": "messages", "jid": jid, "messages": msgs})
}

func (e *emitter) message(jid string, msg Message) {
	e.emit(map[string]any{"type": "message", "jid": jid, "message": msg})
}

func (e *emitter) typing(jid string, on bool, text string) {
	e.emit(map[string]any{"type": "typing", "jid": jid, "on": on, "text": text})
}

func (e *emitter) call(state, jid, name string, video, muted, peerMuted bool, text string) {
	e.emit(map[string]any{
		"type": "call", "state": state, "jid": jid, "name": name,
		"video": video, "muted": muted, "peerMuted": peerMuted, "text": text,
	})
}

func (e *emitter) audioOut(b64 string) {
	e.emit(map[string]any{"type": "audio_out", "data": b64})
}

func (e *emitter) videoOut(b64 string) {
	e.emit(map[string]any{"type": "video_out", "data": b64})
}

func (e *emitter) errorf(format string, args ...any) {
	e.emit(map[string]any{"type": "error", "text": fmt.Sprintf(format, args...)})
}

func (e *emitter) sent(jid, id string) {
	e.emit(map[string]any{"type": "sent", "jid": jid, "id": id})
}

func logf(format string, args ...any) {
	fmt.Fprintf(os.Stderr, "wacore: "+format+"\n", args...)
}
