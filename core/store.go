package main

import (
	"encoding/json"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
)

// chatState is the in-memory + on-disk cached state for one chat.
type chatState struct {
	Chat     Chat      `json:"chat"`
	Messages []Message `json:"messages"`
	seen     map[string]bool
}

// store holds all chats/messages, dedupes by message ID, keeps messages in
// chronological order and persists a JSON cache so a restart is not empty.
type store struct {
	mu        sync.Mutex
	chats     map[string]*chatState
	cachePath string
	dirty     bool
}

const maxMessagesPerChat = 500

func newStore(cachePath string) *store {
	return &store{chats: map[string]*chatState{}, cachePath: cachePath}
}

func (s *store) ensure(jid string) *chatState {
	cs, ok := s.chats[jid]
	if !ok {
		cs = &chatState{Chat: Chat{JID: jid}, seen: map[string]bool{}}
		s.chats[jid] = cs
	}
	if cs.seen == nil {
		cs.seen = map[string]bool{}
		for _, m := range cs.Messages {
			cs.seen[m.ID] = true
		}
	}
	return cs
}

// upsertChat merges chat metadata; empty fields do not overwrite known ones.
func (s *store) upsertChat(c Chat) {
	s.mu.Lock()
	defer s.mu.Unlock()
	cs := s.ensure(c.JID)
	old := cs.Chat
	if c.Name != "" {
		old.Name = c.Name
	}
	if c.Preview != "" {
		old.Preview = c.Preview
	}
	if c.TS > old.TS {
		old.TS = c.TS
	}
	if c.Avatar != "" {
		old.Avatar = c.Avatar
	}
	old.Group = old.Group || c.Group
	old.Bot = old.Bot || c.Bot
	// Booleans/unread are set explicitly via setFlags/setUnread; only adopt
	// them here when the chat is brand new.
	if old.Name == c.Name && cs.Chat.TS == 0 {
		old.Pinned, old.Archived, old.Muted, old.Unread = c.Pinned, c.Archived, c.Muted, c.Unread
	}
	cs.Chat = old
	s.dirty = true
}

func (s *store) setFlags(jid string, pinned, archived, muted *bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	cs := s.ensure(jid)
	if pinned != nil {
		cs.Chat.Pinned = *pinned
	}
	if archived != nil {
		cs.Chat.Archived = *archived
	}
	if muted != nil {
		cs.Chat.Muted = *muted
	}
	s.dirty = true
}

func (s *store) setUnread(jid string, n int) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.ensure(jid).Chat.Unread = n
	s.dirty = true
}

func (s *store) setName(jid, name string) {
	if name == "" {
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	s.ensure(jid).Chat.Name = name
	s.dirty = true
}

func (s *store) setAvatar(jid, avatar string) {
	if avatar == "" {
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	s.ensure(jid).Chat.Avatar = avatar
	s.dirty = true
}

func (s *store) name(jid string) string {
	s.mu.Lock()
	defer s.mu.Unlock()
	if cs, ok := s.chats[jid]; ok {
		return cs.Chat.Name
	}
	return ""
}

// addMessage inserts msg keeping chronological order. It returns false when
// the message ID was already present (dedupe: history sync and live delivery
// overlap, and edits/retries can redeliver).
func (s *store) addMessage(jid string, msg Message) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	cs := s.ensure(jid)
	if msg.ID != "" && cs.seen[msg.ID] {
		return false
	}
	if msg.ID != "" {
		cs.seen[msg.ID] = true
	}
	// Insert sorted by (TS, ID) so out-of-order history stays chronological.
	i := sort.Search(len(cs.Messages), func(i int) bool {
		m := cs.Messages[i]
		return m.TS > msg.TS || (m.TS == msg.TS && m.ID > msg.ID)
	})
	cs.Messages = append(cs.Messages, Message{})
	copy(cs.Messages[i+1:], cs.Messages[i:])
	cs.Messages[i] = msg
	if len(cs.Messages) > maxMessagesPerChat {
		drop := len(cs.Messages) - maxMessagesPerChat
		for _, m := range cs.Messages[:drop] {
			delete(cs.seen, m.ID)
		}
		cs.Messages = cs.Messages[drop:]
	}
	if msg.TS >= cs.Chat.TS {
		cs.Chat.TS = msg.TS
		cs.Chat.Preview = previewText(msg)
	}
	s.dirty = true
	return true
}

// attachReaction appends a reaction emoji to an existing message. Returns the
// updated message and true, or false when the target is unknown.
func (s *store) attachReaction(jid, targetID, emoji string) (Message, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	cs, ok := s.chats[jid]
	if !ok || emoji == "" {
		return Message{}, false
	}
	for i := range cs.Messages {
		if cs.Messages[i].ID == targetID {
			if !strings.Contains(cs.Messages[i].Reactions, emoji) {
				cs.Messages[i].Reactions += emoji
			}
			s.dirty = true
			return cs.Messages[i], true
		}
	}
	return Message{}, false
}

func (s *store) messages(jid string) []Message {
	s.mu.Lock()
	defer s.mu.Unlock()
	cs, ok := s.chats[jid]
	if !ok {
		return []Message{}
	}
	out := make([]Message, len(cs.Messages))
	copy(out, cs.Messages)
	return out
}

func (s *store) lastMessage(jid string) (Message, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	cs, ok := s.chats[jid]
	if !ok || len(cs.Messages) == 0 {
		return Message{}, false
	}
	return cs.Messages[len(cs.Messages)-1], true
}

// chatList returns chats sorted pinned-first, then most recent first.
func (s *store) chatList() []Chat {
	s.mu.Lock()
	defer s.mu.Unlock()
	out := make([]Chat, 0, len(s.chats))
	for _, cs := range s.chats {
		out = append(out, cs.Chat)
	}
	sortChats(out)
	return out
}

func sortChats(chats []Chat) {
	sort.SliceStable(chats, func(i, j int) bool {
		if chats[i].Pinned != chats[j].Pinned {
			return chats[i].Pinned
		}
		if chats[i].TS != chats[j].TS {
			return chats[i].TS > chats[j].TS
		}
		return chats[i].JID < chats[j].JID
	})
}

func previewText(m Message) string {
	t := strings.TrimSpace(m.Text)
	if t == "" {
		switch m.Kind {
		case "image":
			t = "📷 Foto"
		case "video":
			t = "🎥 Video"
		case "audio":
			t = "🎤 Audio"
		case "document":
			t = "📄 Document"
		case "sticker":
			t = "Sticker"
		default:
			t = m.Kind
		}
	}
	if m.FromMe {
		t = "Jij: " + t
	} else if m.SenderName != "" && m.Kind != "" {
		// Sender prefix is added by callers for groups via preview override;
		// keep the plain text here to avoid double prefixes.
	}
	if r := []rune(t); len(r) > 120 {
		t = string(r[:120]) + "…"
	}
	return t
}

func (s *store) clear() {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.chats = map[string]*chatState{}
	s.dirty = true
}

// --- disk cache -----------------------------------------------------------

type cacheFile struct {
	Chats []*chatState `json:"chats"`
}

func (s *store) load() {
	if s.cachePath == "" {
		return
	}
	data, err := os.ReadFile(s.cachePath)
	if err != nil {
		return
	}
	var cf cacheFile
	if err := json.Unmarshal(data, &cf); err != nil {
		logf("cache unreadable, starting empty: %v", err)
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, cs := range cf.Chats {
		if cs == nil || cs.Chat.JID == "" {
			continue
		}
		cs.seen = map[string]bool{}
		for _, m := range cs.Messages {
			cs.seen[m.ID] = true
		}
		s.chats[cs.Chat.JID] = cs
	}
	logf("loaded cache: %d chats", len(s.chats))
}

func (s *store) save() {
	if s.cachePath == "" {
		return
	}
	s.mu.Lock()
	if !s.dirty {
		s.mu.Unlock()
		return
	}
	cf := cacheFile{}
	for _, cs := range s.chats {
		cp := &chatState{Chat: cs.Chat, Messages: append([]Message(nil), cs.Messages...)}
		cf.Chats = append(cf.Chats, cp)
	}
	s.dirty = false
	s.mu.Unlock()

	data, err := json.Marshal(cf)
	if err != nil {
		return
	}
	tmp := s.cachePath + ".tmp"
	if err := os.MkdirAll(filepath.Dir(s.cachePath), 0o700); err != nil {
		return
	}
	if err := os.WriteFile(tmp, data, 0o600); err != nil {
		logf("cache write failed: %v", err)
		return
	}
	_ = os.Rename(tmp, s.cachePath)
	_ = os.Chmod(s.cachePath, 0o600)
}
