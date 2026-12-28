package main

import (
	"encoding/base64"
	"fmt"
	"os"
	"sync"
	"time"
)

// mockBackend implements the full protocol with fake data and no network,
// so the GTK GUI can be developed and tested without pairing a phone.
// Every simulated reply is clearly labeled "(mock)".
type mockBackend struct {
	em *emitter
	st *store

	mu       sync.Mutex
	callJID  string
	callName string
	video    bool
	muted    bool
	active   bool
	counter  int
}

func newMockBackend(em *emitter, st *store) *mockBackend {
	b := &mockBackend{em: em, st: st}
	now := time.Now().Unix()
	seed := []struct {
		chat Chat
		msgs []Message
	}{
		{
			chat: Chat{JID: museJID.String(), Name: "Muse", Bot: true, Pinned: true, TS: now - 60},
			msgs: []Message{
				{ID: "mock-muse-1", SenderName: "Muse", Text: "Hoi Sam! Dit is de mock-modus van LinApp-WS, er is geen echte verbinding.", TS: now - 120, Kind: "text"},
				{ID: "mock-muse-2", FromMe: true, Text: "Testbericht (mock)", TS: now - 60, Kind: "text"},
			},
		},
		{
			chat: Chat{JID: "31612345678@s.whatsapp.net", Name: "Moeder (mock)", Unread: 2, TS: now - 3600},
			msgs: []Message{
				{ID: "mock-m1", SenderName: "Moeder (mock)", Text: "Eet je vanavond mee? (mock)", TS: now - 3700, Kind: "text"},
				{ID: "mock-m2", SenderName: "Moeder (mock)", Text: "Laat even weten! (mock)", TS: now - 3600, Kind: "text"},
			},
		},
		{
			chat: Chat{JID: "120363000000000000@g.us", Name: "Familie (mock)", Group: true, TS: now - 7200},
			msgs: []Message{
				{ID: "mock-g1", SenderName: "Vader (mock)", Text: "Foto's van zondag staan klaar (mock)", TS: now - 7200, Kind: "text"},
			},
		},
	}
	for _, s := range seed {
		b.st.upsertChat(s.chat)
		b.st.setFlags(s.chat.JID, &s.chat.Pinned, &s.chat.Archived, &s.chat.Muted)
		b.st.setUnread(s.chat.JID, s.chat.Unread)
		for _, m := range s.msgs {
			b.st.addMessage(s.chat.JID, m)
		}
	}
	em.status("connected", "Mock mode: no network, fake data", "")
	em.status("wasa-ready", "Mock mode: Muse (mock) ready", "")
	em.chats(b.st.chatList())
	return b
}

func (b *mockBackend) nextID(prefix string) string {
	b.mu.Lock()
	defer b.mu.Unlock()
	b.counter++
	return fmt.Sprintf("mock-%s-%d-%d", prefix, time.Now().Unix(), b.counter)
}

func (b *mockBackend) handle(cmd Command) {
	switch cmd.Cmd {
	case "send":
		jid, err := parseRecipient(cmd.JID)
		if err != nil {
			b.em.errorf("%v", err)
			return
		}
		if cmd.Text == "" {
			b.em.errorf("leeg bericht")
			return
		}
		msg := Message{ID: b.nextID("out"), FromMe: true, Text: cmd.Text, TS: time.Now().Unix(), Kind: "text"}
		b.st.addMessage(jid.String(), msg)
		b.em.message(jid.String(), msg)
		b.em.sent(jid.String(), msg.ID)
		b.em.chats(b.st.chatList())
		go b.simulateReply(jid.String())
	case "send_attachment":
		jid, err := parseRecipient(cmd.JID)
		if err != nil {
			b.em.errorf("%v", err)
			return
		}
		fi, err := os.Stat(cmd.Path)
		if err != nil {
			b.em.errorf("bijlage niet gevonden: %v", err)
			return
		}
		if fi.Size() > maxAttachmentBytes {
			b.em.errorf("bijlage te groot (max 100 MB)")
			return
		}
		kind, _ := attachmentKind(cmd.Path)
		text := cmd.Caption
		if text == "" {
			text = fi.Name()
		}
		msg := Message{ID: b.nextID("att"), FromMe: true, Text: text, TS: time.Now().Unix(), Kind: kind, Media: cmd.Path}
		b.st.addMessage(jid.String(), msg)
		b.em.message(jid.String(), msg)
		b.em.sent(jid.String(), msg.ID)
		b.em.chats(b.st.chatList())
		go b.simulateReply(jid.String())
	case "open_chat":
		jid, err := parseRecipient(cmd.JID)
		if err != nil {
			b.em.errorf("%v", err)
			return
		}
		b.st.setUnread(jid.String(), 0)
		b.em.messages(jid.String(), b.st.messages(jid.String()))
		b.em.chats(b.st.chatList())
	case "refresh":
		b.em.chats(b.st.chatList())
	case "resync":
		b.em.status("connecting", "Mock-resync…", "")
		go func() {
			time.Sleep(300 * time.Millisecond)
			b.em.status("connected", "Mock mode: no network, fake data", "")
			b.em.status("wasa-ready", "Mock mode: Muse (mock) ready", "")
			b.em.chats(b.st.chatList())
		}()
	case "chat_action":
		jid, err := parseRecipient(cmd.JID)
		if err != nil {
			b.em.errorf("%v", err)
			return
		}
		applyChatAction(b.st, jid.String(), cmd.Action, cmd.Value)
		b.em.chats(b.st.chatList())
	case "call_start":
		jid, err := parseRecipient(cmd.JID)
		if err != nil {
			b.em.errorf("%v", err)
			return
		}
		if isBotJID(jid) || isGroupJID(jid) {
			b.em.call("error", jid.String(), "", cmd.Video, false, false, "Bellen kan alleen 1-op-1 met een persoon (mock)")
			return
		}
		b.mu.Lock()
		b.callJID, b.video, b.muted, b.active = jid.String(), cmd.Video, false, false
		b.callName = b.st.name(jid.String())
		if b.callName == "" {
			b.callName = fallbackName(jid)
		}
		name := b.callName
		b.mu.Unlock()
		b.em.call("calling", jid.String(), name, cmd.Video, false, false, "Mock-gesprek…")
		go func() {
			time.Sleep(600 * time.Millisecond)
			b.mu.Lock()
			still := b.callJID == jid.String() && !b.active
			if still {
				b.active = true
			}
			b.mu.Unlock()
			if still {
				b.em.call("active", jid.String(), name, cmd.Video, false, false, "Mock-gesprek actief")
			}
		}()
	case "call_answer":
		b.mu.Lock()
		b.active = true
		jid, name, video, muted := b.callJID, b.callName, b.video, b.muted
		b.mu.Unlock()
		if jid != "" {
			b.em.call("active", jid, name, video, muted, false, "Mock-gesprek actief")
		}
	case "call_reject", "call_hangup":
		b.mu.Lock()
		jid, name, video := b.callJID, b.callName, b.video
		b.callJID, b.active = "", false
		b.mu.Unlock()
		if jid != "" {
			b.em.call("ended", jid, name, video, false, false, "Mock-gesprek beëindigd")
		}
	case "call_mute":
		b.mu.Lock()
		b.muted = cmd.Muted
		jid, name, video, active := b.callJID, b.callName, b.video, b.active
		b.mu.Unlock()
		if jid != "" {
			state := "calling"
			if active {
				state = "active"
			}
			b.em.call(state, jid, name, video, cmd.Muted, false, "")
		}
	case "call_video":
		b.mu.Lock()
		b.video = cmd.On
		jid, name, muted, active := b.callJID, b.callName, b.muted, b.active
		b.mu.Unlock()
		if jid != "" {
			state := "calling"
			if active {
				state = "active"
			}
			b.em.call(state, jid, name, cmd.On, muted, false, "")
		}
	case "audio_in":
		// Echo back so the GUI audio pipeline can be tested end to end.
		if _, err := base64.StdEncoding.DecodeString(cmd.Data); err == nil && b.isActive() {
			b.em.audioOut(cmd.Data)
		}
	case "video_in":
		if _, err := base64.StdEncoding.DecodeString(cmd.Data); err == nil && b.isActive() {
			b.em.videoOut(cmd.Data)
		}
	default:
		b.em.errorf("onbekend commando %q", cmd.Cmd)
	}
}

func (b *mockBackend) isActive() bool {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.active
}

func (b *mockBackend) simulateReply(jid string) {
	name := b.st.name(jid)
	if name == "" {
		name = "Contact"
	}
	time.Sleep(400 * time.Millisecond)
	b.em.typing(jid, true, name+" typt… (mock)")
	time.Sleep(900 * time.Millisecond)
	b.em.typing(jid, false, "")
	msg := Message{
		ID: b.nextID("in"), SenderName: name,
		Text: "Mock-antwoord: bericht ontvangen! (dit is nep, geen echte WhatsApp)",
		TS:   time.Now().Unix(), Kind: "text",
	}
	if b.st.addMessage(jid, msg) {
		b.em.message(jid, msg)
		b.em.chats(b.st.chatList())
	}
}

func (b *mockBackend) close() {}

// applyChatAction updates local flags for pin/archive/mute/read.
func applyChatAction(st *store, jid, action string, value bool) {
	switch action {
	case "pin":
		st.setFlags(jid, &value, nil, nil)
	case "archive":
		st.setFlags(jid, nil, &value, nil)
	case "mute":
		st.setFlags(jid, nil, nil, &value)
	case "read":
		if value {
			st.setUnread(jid, 0)
		} else {
			st.setUnread(jid, 1)
		}
	}
}

const maxAttachmentBytes = 100 * 1024 * 1024
