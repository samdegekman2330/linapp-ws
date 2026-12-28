package main

import (
	"bufio"
	"encoding/json"
	"io"
	"os"
	"strings"
	"testing"
	"time"

	"github.com/polymorfa/hypermeow/proto/waCommon"
	"github.com/polymorfa/hypermeow/proto/waE2E"
	"google.golang.org/protobuf/proto"
)

func TestParseRecipient(t *testing.T) {
	ok := map[string]string{
		"31612345678@s.whatsapp.net":  "31612345678@s.whatsapp.net",
		"31612345678@c.us":            "31612345678@s.whatsapp.net",
		"+31612345678":                "31612345678@s.whatsapp.net",
		"31612345678":                 "31612345678@s.whatsapp.net",
		"123456789012345@lid":         "123456789012345@lid",
		"120363012345678901@g.us":     "120363012345678901@g.us",
		"31612345678-1234567890@g.us": "31612345678-1234567890@g.us",
		"1807055946647697@bot":        "1807055946647697@bot",
		"muse":                        museJID.String(),
		"Muse":                        museJID.String(),
		"  +31612345678  ":            "31612345678@s.whatsapp.net",
	}
	for in, want := range ok {
		jid, err := parseRecipient(in)
		if err != nil {
			t.Errorf("parseRecipient(%q): unexpected error %v", in, err)
		} else if jid.String() != want {
			t.Errorf("parseRecipient(%q) = %s, want %s", in, jid, want)
		}
	}
	bad := []string{
		"", "   ", "abc", "+31", "12345", "status@broadcast",
		"123@broadcast", "123@newsletter", "@s.whatsapp.net",
		"abc@s.whatsapp.net", "abc@lid", "abc@g.us", "abc@bot",
		"31612345678@evil.example", "31612345678@",
	}
	for _, in := range bad {
		if jid, err := parseRecipient(in); err == nil {
			t.Errorf("parseRecipient(%q) = %s, want error", in, jid)
		}
	}
	// Muse must be recognized as bot, group as group.
	if jid, _ := parseRecipient("muse"); !isBotJID(jid) {
		t.Error("muse JID not recognized as bot")
	}
	if jid, _ := parseRecipient("120363012345678901@g.us"); !isGroupJID(jid) {
		t.Error("group JID not recognized as group")
	}
}

func TestExtractMessage(t *testing.T) {
	cases := []struct {
		name string
		msg  *waE2E.Message
		kind string
		text string
	}{
		{"conversation", &waE2E.Message{Conversation: proto.String("hoi")}, "text", "hoi"},
		{"extended", &waE2E.Message{ExtendedTextMessage: &waE2E.ExtendedTextMessage{Text: proto.String("link https://example.com")}}, "text", "link https://example.com"},
		{"image caption", &waE2E.Message{ImageMessage: &waE2E.ImageMessage{Caption: proto.String("kijk"), Mimetype: proto.String("image/jpeg")}}, "image", "kijk"},
		{"video", &waE2E.Message{VideoMessage: &waE2E.VideoMessage{Mimetype: proto.String("video/mp4")}}, "video", ""},
		{"document name", &waE2E.Message{DocumentMessage: &waE2E.DocumentMessage{FileName: proto.String("rapport.pdf"), Mimetype: proto.String("application/pdf")}}, "document", "rapport.pdf"},
		{"audio ptt", &waE2E.Message{AudioMessage: &waE2E.AudioMessage{PTT: proto.Bool(true)}}, "audio", "🎤 Spraakbericht"},
		{"sticker", &waE2E.Message{StickerMessage: &waE2E.StickerMessage{Mimetype: proto.String("image/webp")}}, "sticker", "Sticker"},
		{"ephemeral wrapped", &waE2E.Message{EphemeralMessage: &waE2E.FutureProofMessage{Message: &waE2E.Message{Conversation: proto.String("verdwijnend")}}}, "text", "verdwijnend"},
		{"device sent", &waE2E.Message{DeviceSentMessage: &waE2E.DeviceSentMessage{Message: &waE2E.Message{Conversation: proto.String("van telefoon")}}}, "text", "van telefoon"},
		{"nil", nil, "other", "[leeg bericht]"},
		{"empty", &waE2E.Message{}, "other", "[bericht]"},
	}
	for _, c := range cases {
		ex := extractMessage(c.msg)
		if ex.Kind != c.kind || ex.Text != c.text {
			t.Errorf("%s: got (%q,%q), want (%q,%q)", c.name, ex.Kind, ex.Text, c.kind, c.text)
		}
	}
	// Reaction carries target + emoji.
	ex := extractMessage(&waE2E.Message{ReactionMessage: &waE2E.ReactionMessage{
		Text: proto.String("❤️"),
		Key:  &waCommon.MessageKey{ID: proto.String("ABC123")},
	}})
	if ex.Kind != "reaction" || ex.ReactionTarget != "ABC123" || ex.ReactionEmoji != "❤️" {
		t.Errorf("reaction: got %+v", ex)
	}
	// Image is downloadable with a sane extension.
	ex = extractMessage(&waE2E.Message{ImageMessage: &waE2E.ImageMessage{Mimetype: proto.String("image/png")}})
	if ex.Download == nil || ex.Ext != ".png" {
		t.Errorf("image download/ext: %+v", ex)
	}
}

func TestStoreDedupeOrderAndSort(t *testing.T) {
	st := newStore("")
	jid := "31612345678@s.whatsapp.net"
	st.upsertChat(Chat{JID: jid, Name: "Test"})
	// Out of order + duplicate.
	if !st.addMessage(jid, Message{ID: "b", Text: "tweede", TS: 200, Kind: "text"}) {
		t.Fatal("add b failed")
	}
	if !st.addMessage(jid, Message{ID: "a", Text: "eerste", TS: 100, Kind: "text"}) {
		t.Fatal("add a failed")
	}
	if st.addMessage(jid, Message{ID: "a", Text: "duplicaat", TS: 100, Kind: "text"}) {
		t.Fatal("duplicate ID was not deduped")
	}
	msgs := st.messages(jid)
	if len(msgs) != 2 || msgs[0].ID != "a" || msgs[1].ID != "b" {
		t.Fatalf("order/dedupe wrong: %+v", msgs)
	}
	// Reaction attaches to existing message, unknown target reports false.
	updated, ok := st.attachReaction(jid, "a", "👍")
	if !ok || updated.Reactions != "👍" {
		t.Fatalf("attachReaction: %+v %v", updated, ok)
	}
	if _, ok := st.attachReaction(jid, "onbekend", "👍"); ok {
		t.Fatal("attachReaction to unknown target should fail")
	}
	// Chat list: pinned first, then recent.
	st.upsertChat(Chat{JID: "1@s.whatsapp.net", Name: "Oud vastgepind", TS: 10})
	yes := true
	st.setFlags("1@s.whatsapp.net", &yes, nil, nil)
	st.upsertChat(Chat{JID: "2@s.whatsapp.net", Name: "Nieuw", TS: 999})
	list := st.chatList()
	if list[0].JID != "1@s.whatsapp.net" {
		t.Fatalf("pinned chat not first: %+v", list)
	}
}

func TestStoreCacheRoundTrip(t *testing.T) {
	dir := t.TempDir()
	path := dir + "/cache.json"
	st := newStore(path)
	st.upsertChat(Chat{JID: museJID.String(), Name: "Muse", Bot: true})
	st.addMessage(museJID.String(), Message{ID: "x1", Text: "hoi", TS: 42, Kind: "text"})
	st.save()
	if fi, err := os.Stat(path); err != nil || fi.Mode().Perm() != 0o600 {
		t.Fatalf("cache perms: %v %v", fi, err)
	}
	st2 := newStore(path)
	st2.load()
	if got := st2.messages(museJID.String()); len(got) != 1 || got[0].Text != "hoi" {
		t.Fatalf("cache round trip: %+v", got)
	}
	// Dedupe survives reload.
	if st2.addMessage(museJID.String(), Message{ID: "x1", Text: "dup", TS: 42, Kind: "text"}) {
		t.Fatal("dedupe lost after cache reload")
	}
}

// TestMockProtocol drives the mock backend through the JSON-lines protocol
// by capturing stdout.
func TestMockProtocol(t *testing.T) {
	r, w, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	old := os.Stdout
	os.Stdout = w
	em := newEmitter()
	st := newStore("")
	be := newMockBackend(em, st)

	events := make(chan map[string]any, 100)
	go func() {
		sc := bufio.NewScanner(r)
		sc.Buffer(make([]byte, 64*1024), 1024*1024)
		for sc.Scan() {
			var ev map[string]any
			if json.Unmarshal(sc.Bytes(), &ev) == nil {
				events <- ev
			}
		}
	}()
	collect := func(wantType string, timeout time.Duration) map[string]any {
		deadline := time.After(timeout)
		for {
			select {
			case ev := <-events:
				if ev["type"] == wantType {
					return ev
				}
			case <-deadline:
				t.Fatalf("timeout waiting for %q event", wantType)
				return nil
			}
		}
	}

	// Initial: connected + wasa-ready + chats incl. Muse.
	if ev := collect("status", 2*time.Second); ev["state"] != "connected" {
		t.Fatalf("first status: %v", ev)
	}
	chatsEv := collect("chats", 2*time.Second)
	chats, _ := chatsEv["chats"].([]any)
	foundMuse := false
	for _, c := range chats {
		if m, _ := c.(map[string]any); m["bot"] == true && m["name"] == "Muse" {
			foundMuse = true
		}
	}
	if !foundMuse {
		t.Fatalf("Muse chat missing in mock chats: %v", chatsEv)
	}

	// Send to Muse: sent + typing + mock reply.
	be.handle(Command{Cmd: "send", JID: museJID.String(), Text: "hoi mock"})
	if ev := collect("sent", 2*time.Second); ev["jid"] != museJID.String() {
		t.Fatalf("sent event: %v", ev)
	}
	if ev := collect("typing", 3*time.Second); ev["on"] != true {
		t.Fatalf("typing event: %v", ev)
	}
	reply := collect("message", 5*time.Second)
	// First message event may be our own echo; keep reading until the reply.
	for {
		m, _ := reply["message"].(map[string]any)
		if m != nil && m["fromMe"] == false {
			if !strings.Contains(m["text"].(string), "mock") && !strings.Contains(m["text"].(string), "Mock") {
				t.Fatalf("reply not labeled mock: %v", m)
			}
			break
		}
		reply = collect("message", 5*time.Second)
	}

	// Invalid recipient errors, does not crash.
	be.handle(Command{Cmd: "send", JID: "status@broadcast", Text: "x"})
	collect("error", 2*time.Second)

	// Mock call: calling -> active -> hangup -> ended.
	be.handle(Command{Cmd: "call_start", JID: "31612345678@s.whatsapp.net"})
	if ev := collect("call", 2*time.Second); ev["state"] != "calling" {
		t.Fatalf("call event: %v", ev)
	}
	if ev := collect("call", 3*time.Second); ev["state"] != "active" {
		t.Fatalf("call active event: %v", ev)
	}
	be.handle(Command{Cmd: "call_hangup"})
	if ev := collect("call", 2*time.Second); ev["state"] != "ended" {
		t.Fatalf("call ended event: %v", ev)
	}

	os.Stdout = old
	_ = w.Close()
	_, _ = io.Copy(io.Discard, r)
}
