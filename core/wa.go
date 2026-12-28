package main

import (
	"context"
	"encoding/base64"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	whatsmeow "github.com/polymorfa/hypermeow"
	"github.com/polymorfa/hypermeow/appstate"
	"github.com/polymorfa/hypermeow/proto/waCommon"
	"github.com/polymorfa/hypermeow/proto/waE2E"
	"github.com/polymorfa/hypermeow/store/sqlstore"
	"github.com/polymorfa/hypermeow/types"
	"github.com/polymorfa/hypermeow/types/events"
	waLog "github.com/polymorfa/hypermeow/util/log"
	"github.com/purpshell/meowcaller"
	"github.com/skip2/go-qrcode"
	"google.golang.org/protobuf/proto"
	_ "modernc.org/sqlite"
)

// realBackend drives hypermeow (messaging) + meowcaller (calls).
type realBackend struct {
	em       *emitter
	st       *store
	dir      string
	mediaDir string

	mu         sync.Mutex
	cli        *whatsmeow.Client
	container  *sqlstore.Container
	caller     *meowcaller.Client
	call       *callState
	connected  bool
	wasaReady  bool
	fullSynced bool
	restarting bool
	closed     bool

	// bot typing fallback: if Muse sends no presence, show activity anyway
	botTimer *time.Timer
}

func newRealBackend(em *emitter, st *store, dir, mediaDir string) *realBackend {
	b := &realBackend{em: em, st: st, dir: dir, mediaDir: mediaDir}
	b.ensureMuseChat()
	em.chats(st.chatList()) // cached chats first, so restart is not empty
	go b.start()
	return b
}

func (b *realBackend) ensureMuseChat() {
	jid := museJID.String()
	b.st.upsertChat(Chat{JID: jid, Name: "Muse", Bot: true})
	if b.st.name(jid) == "" {
		b.st.setName(jid, "Muse")
	}
}

func (b *realBackend) sessionPath() string { return filepath.Join(b.dir, "session.db") }

// start (re)creates the hypermeow client from the on-disk session and
// connects. With no paired device it emits QR codes for linked-device pairing.
func (b *realBackend) start() {
	ctx := context.Background()
	dsn := "file:" + b.sessionPath() + "?_pragma=foreign_keys(1)&_pragma=busy_timeout(5000)"
	container, err := sqlstore.New(ctx, "sqlite", dsn, waLog.Noop)
	if err != nil {
		b.em.status("disconnected", "Failed to open session database", "")
		b.em.errorf("session db: %v", err)
		return
	}
	_ = os.Chmod(b.sessionPath(), 0o600)
	device, err := container.GetFirstDevice(ctx)
	if err != nil {
		b.em.errorf("device laden: %v", err)
		_ = container.Close()
		return
	}
	cli := whatsmeow.NewClient(device, waLog.Noop)
	cli.AddEventHandler(b.onEvent)
	// meowcaller must be constructed before connecting so its call-stanza
	// interception is installed before the receive loop starts.
	caller := meowcaller.NewClient(cli)
	caller.OnIncomingCall(b.onIncomingCall)

	b.mu.Lock()
	b.container, b.cli, b.caller = container, cli, caller
	b.connected, b.wasaReady, b.fullSynced = false, false, false
	b.mu.Unlock()

	if cli.Store.ID == nil {
		// Not paired yet: QR flow. The raw QR payload is never logged.
		qrChan, err := cli.GetQRChannel(ctx)
		if err != nil {
			b.em.errorf("QR-kanaal: %v", err)
			return
		}
		go func() {
			for item := range qrChan {
				switch item.Event {
				case whatsmeow.QRChannelEventCode:
					png, err := qrcode.Encode(item.Code, qrcode.Medium, 512)
					if err != nil {
						b.em.errorf("Failed to generate QR code")
						continue
					}
					b.em.status("qr", "Scan the QR code with WhatsApp on your phone (Linked devices)", base64.StdEncoding.EncodeToString(png))
				case "success":
					b.em.status("connecting", "Gekoppeld, verbinden…", "")
				case whatsmeow.QRChannelEventError:
					b.em.errorf("Pairing failed")
				case "timeout":
					b.em.status("disconnected", "QR verlopen, herstart om opnieuw te koppelen", "")
				}
			}
		}()
	}

	b.em.status("connecting", "Connecting to WhatsApp…", "")
	if err := cli.Connect(); err != nil {
		b.em.status("disconnected", "Connection failed", "")
		b.em.errorf("connect: %v", err)
	}
}

func (b *realBackend) client() *whatsmeow.Client {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.cli
}

func (b *realBackend) close() {
	b.mu.Lock()
	b.closed = true
	cli, container := b.cli, b.container
	b.mu.Unlock()
	if cli != nil {
		cli.Disconnect()
	}
	if container != nil {
		_ = container.Close()
	}
}

// --- events ---------------------------------------------------------------

func (b *realBackend) onEvent(evt any) {
	switch v := evt.(type) {
	case *events.Connected:
		b.mu.Lock()
		b.connected = true
		b.mu.Unlock()
		b.em.status("connected", "Verbonden", "")
		if cli := b.client(); cli != nil {
			_ = cli.SendPresence(context.Background(), types.PresenceAvailable)
		}
		go b.afterConnect()
	case *events.Disconnected:
		b.mu.Lock()
		b.connected = false
		restarting := b.restarting
		b.mu.Unlock()
		if !restarting {
			b.em.status("disconnected", "Verbinding verbroken, opnieuw verbinden…", "")
		}
	case *events.LoggedOut:
		b.em.status("logged_out", "Uitgelogd. Koppel opnieuw met de QR-code.", "")
		go b.restartFresh()
	case *events.PairSuccess:
		b.em.status("connecting", "Gekoppeld, synchroniseren…", "")
	case *events.Message:
		b.onMessage(v)
	case *events.HistorySync:
		b.onHistorySync(v)
	case *events.ChatPresence:
		jid := v.Chat.String()
		on := v.State == types.ChatPresenceComposing
		text := ""
		if on {
			name := b.displayName(v.Sender, "")
			if v.Media == types.ChatPresenceMediaAudio {
				text = name + " neemt audio op…"
			} else {
				text = name + " typt…"
			}
			b.cancelBotFallback()
		}
		b.em.typing(jid, on, text)
	case *events.Receipt:
		// Read receipts from other devices clear our unread badge.
		if v.Type == types.ReceiptTypeRead || v.Type == types.ReceiptTypeReadSelf {
			b.st.setUnread(v.Chat.String(), 0)
			b.em.chats(b.st.chatList())
		}
	case *events.Pin:
		val := v.Action.GetPinned()
		b.st.setFlags(v.JID.String(), &val, nil, nil)
		b.em.chats(b.st.chatList())
	case *events.Archive:
		val := v.Action.GetArchived()
		b.st.setFlags(v.JID.String(), nil, &val, nil)
		b.em.chats(b.st.chatList())
	case *events.Mute:
		val := v.Action.GetMuted()
		b.st.setFlags(v.JID.String(), nil, nil, &val)
		b.em.chats(b.st.chatList())
	case *events.MarkChatAsRead:
		if v.Action.GetRead() {
			b.st.setUnread(v.JID.String(), 0)
		} else if v.Action.GetRead() == false {
			// marked unread elsewhere; show at least 1
			b.st.setUnread(v.JID.String(), 1)
		}
		b.em.chats(b.st.chatList())
	case *events.Contact:
		if v.Action != nil {
			name := v.Action.GetFullName()
			if name == "" {
				name = v.Action.GetFirstName()
			}
			b.st.setName(v.JID.String(), name)
			b.em.chats(b.st.chatList())
		}
	case *events.PushName:
		if b.st.name(v.JID.String()) == "" {
			b.st.setName(v.JID.String(), v.NewPushName)
			b.em.chats(b.st.chatList())
		}
	case *events.JoinedGroup:
		b.st.upsertChat(Chat{JID: v.JID.String(), Name: v.Name, Group: true})
		b.em.chats(b.st.chatList())
	case *events.GroupInfo:
		if v.Name != nil {
			b.st.setName(v.JID.String(), v.Name.Name)
			b.em.chats(b.st.chatList())
		}
	case *events.Picture:
		b.st.setAvatar(v.JID.String(), "") // force refetch on next refresh
	case *events.AppStateSyncComplete:
		b.em.chats(b.st.chatList())
		b.checkWASA()
	case *events.OfflineSyncCompleted:
		b.em.chats(b.st.chatList())
		go b.refreshNamesAndAvatars()
	}
}

// afterConnect fetches app-state (pin/archive/mute/contacts + WASA root
// secret) until the Muse bot secret is present, then announces wasa-ready.
func (b *realBackend) afterConnect() {
	b.refreshNamesAndAvatars()
	for attempt := 0; attempt < 24; attempt++ {
		cli := b.client()
		if cli == nil {
			return
		}
		b.mu.Lock()
		full := !b.fullSynced
		b.mu.Unlock()
		for _, name := range appstate.AllPatchNames {
			ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
			err := cli.FetchAppState(ctx, name, full, false)
			cancel()
			if err != nil {
				logf("app-state %s fetch: %v", name, err)
			}
		}
		b.mu.Lock()
		b.fullSynced = true
		b.mu.Unlock()
		b.em.chats(b.st.chatList())
		if b.checkWASA() {
			return
		}
		// WASA secret may arrive with a later app-state push; poll a while.
		time.Sleep(5 * time.Second)
		b.mu.Lock()
		closed, connected := b.closed, b.connected
		b.mu.Unlock()
		if closed || !connected {
			return
		}
	}
	logf("WASA root secret not seen yet; Muse sending may fail until app-state syncs")
}

// checkWASA reports whether the active WASA root secret ID is stored.
// Only its presence is checked; the secret itself is never read or logged.
func (b *realBackend) checkWASA() bool {
	cli := b.client()
	if cli == nil || cli.Store.ChatSettings == nil {
		return false
	}
	id, err := cli.Store.ChatSettings.GetWASARootSecretID(context.Background(), museJID)
	if err != nil || id == "" {
		return false
	}
	b.mu.Lock()
	already := b.wasaReady
	b.wasaReady = true
	b.mu.Unlock()
	if !already {
		b.em.status("wasa-ready", "Muse klaar", "")
	}
	return true
}

func (b *realBackend) displayName(jid types.JID, pushName string) string {
	if jid == museJID {
		return "Muse"
	}
	if n := b.st.name(jid.String()); n != "" {
		return n
	}
	if pushName != "" {
		return pushName
	}
	if cli := b.client(); cli != nil && cli.Store.Contacts != nil {
		if info, err := cli.Store.Contacts.GetContact(context.Background(), jid); err == nil && info.Found {
			for _, n := range []string{info.FullName, info.FirstName, info.BusinessName, info.PushName} {
				if n != "" {
					b.st.setName(jid.String(), n)
					return n
				}
			}
		}
	}
	return fallbackName(jid)
}

func (b *realBackend) ensureChat(jid types.JID, name string) {
	b.st.upsertChat(Chat{
		JID: jid.String(), Name: name,
		Group: isGroupJID(jid), Bot: isBotJID(jid),
	})
	if b.st.name(jid.String()) == "" {
		b.st.setName(jid.String(), fallbackName(jid))
	}
}

func (b *realBackend) onMessage(v *events.Message) {
	info := v.Info
	chat := info.Chat
	if chat.Server == types.BroadcastServer || chat.Server == types.NewsletterServer {
		return // status/newsletters are not chats in this client
	}
	ex := extractMessage(v.Message)
	if ex.Kind == "system" && ex.Text == "" {
		return // sender-key distribution etc.
	}
	senderName := ""
	if !info.IsFromMe {
		senderName = b.displayName(info.Sender, info.PushName)
	}
	b.ensureChat(chat, "")
	msg := Message{
		ID: string(info.ID), FromMe: info.IsFromMe, SenderName: senderName,
		Text: ex.Text, TS: info.Timestamp.Unix(), Kind: ex.Kind,
	}
	if ex.Kind == "reaction" {
		if updated, ok := b.st.attachReaction(chat.String(), ex.ReactionTarget, ex.ReactionEmoji); ok {
			b.em.message(chat.String(), updated)
			b.em.chats(b.st.chatList())
			return
		}
		// Target unknown: show it labeled instead of dropping it.
		msg.Text = fmt.Sprintf("%s reageerde met %s", senderName, ex.ReactionEmoji)
		if info.IsFromMe {
			msg.Text = "Jij reageerde met " + ex.ReactionEmoji
		}
	}
	if ex.Download != nil {
		msg.Media = b.downloadMedia(chat.String(), msg.ID, ex)
	}
	if b.st.addMessage(chat.String(), msg) {
		if !info.IsFromMe {
			b.bumpUnread(chat.String())
		}
		if chat == museJID {
			b.cancelBotFallback()
			b.em.typing(chat.String(), false, "")
		}
		b.em.message(chat.String(), msg)
		b.em.chats(b.st.chatList())
	}
}

func (b *realBackend) bumpUnread(jid string) {
	for _, c := range b.st.chatList() {
		if c.JID == jid {
			b.st.setUnread(jid, c.Unread+1)
			return
		}
	}
	b.st.setUnread(jid, 1)
}

// downloadMedia caches image/video/audio/document/sticker media locally and
// returns the local path ("" on failure; the message still shows its label).
func (b *realBackend) downloadMedia(chatJID, msgID string, ex extracted) string {
	cli := b.client()
	if cli == nil || ex.Download == nil {
		return ""
	}
	safeID := strings.Map(func(r rune) rune {
		if (r >= 'a' && r <= 'z') || (r >= 'A' && r <= 'Z') || (r >= '0' && r <= '9') || r == '-' || r == '_' {
			return r
		}
		return '_'
	}, msgID)
	path := filepath.Join(b.mediaDir, safeID+ex.Ext)
	if _, err := os.Stat(path); err == nil {
		return path
	}
	ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
	defer cancel()
	data, err := cli.Download(ctx, ex.Download)
	if err != nil {
		logf("media download failed for %s: %v", chatJID, err)
		return ""
	}
	if err := os.WriteFile(path, data, 0o600); err != nil {
		logf("media cache write failed: %v", err)
		return ""
	}
	return path
}

func (b *realBackend) onHistorySync(v *events.HistorySync) {
	if v.Data == nil {
		return
	}
	now := time.Now().Unix()
	for _, conv := range v.Data.GetConversations() {
		jid, err := types.ParseJID(conv.GetID())
		if err != nil {
			continue
		}
		jid = jid.ToNonAD()
		if jid.Server == types.BroadcastServer || jid.Server == types.NewsletterServer {
			continue
		}
		name := conv.GetName()
		if name == "" {
			name = conv.GetDisplayName()
		}
		chat := Chat{
			JID: jid.String(), Name: name, Group: isGroupJID(jid), Bot: isBotJID(jid),
			TS: int64(conv.GetConversationTimestamp()), Unread: int(conv.GetUnreadCount()),
			Pinned: conv.GetPinned() != 0, Archived: conv.GetArchived(),
			Muted: int64(conv.GetMuteEndTime()) > now,
		}
		b.st.upsertChat(chat)
		b.st.setFlags(chat.JID, &chat.Pinned, &chat.Archived, &chat.Muted)
		b.st.setUnread(chat.JID, chat.Unread)
		if name == "" && b.st.name(chat.JID) == "" {
			b.st.setName(chat.JID, b.displayName(jid, ""))
		}
		for _, hm := range conv.GetMessages() {
			wm := hm.GetMessage()
			if wm == nil || wm.GetMessage() == nil {
				continue
			}
			key := wm.GetKey()
			ex := extractMessage(wm.GetMessage())
			if ex.Kind == "system" && ex.Text == "" {
				continue
			}
			senderName := ""
			if !key.GetFromMe() {
				if p := wm.GetParticipant(); p != "" {
					if pj, err := types.ParseJID(p); err == nil {
						senderName = b.displayName(pj.ToNonAD(), wm.GetPushName())
					}
				}
				if senderName == "" {
					senderName = b.displayName(jid, wm.GetPushName())
				}
			}
			msg := Message{
				ID: key.GetID(), FromMe: key.GetFromMe(), SenderName: senderName,
				Text: ex.Text, TS: int64(wm.GetMessageTimestamp()), Kind: ex.Kind,
			}
			if ex.Kind == "reaction" {
				if _, ok := b.st.attachReaction(chat.JID, ex.ReactionTarget, ex.ReactionEmoji); ok {
					continue
				}
				msg.Text = fmt.Sprintf("%s reageerde met %s", senderName, ex.ReactionEmoji)
			}
			// History media: only download images eagerly (cheap, GUI shows
			// them inline); other kinds keep their label until opened live.
			if ex.Download != nil && ex.Kind == "image" {
				msg.Media = b.downloadMedia(chat.JID, msg.ID, ex)
			}
			b.st.addMessage(chat.JID, msg)
		}
	}
	b.ensureMuseChat()
	b.em.chats(b.st.chatList())
	b.st.save()
}

// refreshNamesAndAvatars fills contact/group names and avatar URLs.
func (b *realBackend) refreshNamesAndAvatars() {
	cli := b.client()
	if cli == nil {
		return
	}
	ctx := context.Background()
	if cli.Store.Contacts != nil {
		if contacts, err := cli.Store.Contacts.GetAllContacts(ctx); err == nil {
			for jid, info := range contacts {
				for _, n := range []string{info.FullName, info.FirstName, info.BusinessName, info.PushName} {
					if n != "" {
						b.st.setName(jid.String(), n)
						break
					}
				}
			}
		}
	}
	if groups, err := cli.GetJoinedGroups(ctx); err == nil {
		for _, g := range groups {
			b.st.upsertChat(Chat{JID: g.JID.String(), Name: g.Name, Group: true})
		}
	}
	b.ensureMuseChat()
	b.em.chats(b.st.chatList())

	// Avatars: best-effort, capped, in the background.
	go func() {
		count := 0
		for _, c := range b.st.chatList() {
			if c.Avatar != "" || count >= 60 {
				continue
			}
			jid, err := types.ParseJID(c.JID)
			if err != nil {
				continue
			}
			actx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
			info, err := cli.GetProfilePictureInfo(actx, jid, &whatsmeow.GetProfilePictureParams{Preview: true})
			cancel()
			if err == nil && info != nil && info.URL != "" {
				b.st.setAvatar(c.JID, info.URL)
				count++
			}
		}
		if count > 0 {
			b.em.chats(b.st.chatList())
		}
	}()
}

// --- commands -------------------------------------------------------------

func (b *realBackend) handle(cmd Command) {
	switch cmd.Cmd {
	case "send":
		go b.sendText(cmd)
	case "send_attachment":
		go b.sendAttachment(cmd)
	case "open_chat":
		b.openChat(cmd)
	case "refresh":
		b.em.chats(b.st.chatList())
		go func() {
			cli := b.client()
			if cli != nil && cli.IsConnected() {
				for _, name := range appstate.AllPatchNames {
					ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
					_ = cli.FetchAppState(ctx, name, false, false)
					cancel()
				}
				b.checkWASA()
			}
			b.refreshNamesAndAvatars()
		}()
	case "resync":
		go b.resync()
	case "chat_action":
		go b.chatAction(cmd)
	case "call_start":
		go b.callStart(cmd)
	case "call_answer":
		b.callAnswer()
	case "call_reject":
		b.callReject()
	case "call_hangup":
		b.callHangup()
	case "call_mute":
		b.callMute(cmd.Muted)
	case "call_video":
		b.callVideo(cmd.On)
	case "audio_in":
		b.audioIn(cmd.Data)
	case "video_in":
		b.videoIn(cmd.Data)
	default:
		b.em.errorf("onbekend commando %q", cmd.Cmd)
	}
}

func (b *realBackend) sendText(cmd Command) {
	jid, err := parseRecipient(cmd.JID)
	if err != nil {
		b.em.errorf("%v", err)
		return
	}
	if strings.TrimSpace(cmd.Text) == "" {
		b.em.errorf("leeg bericht")
		return
	}
	cli := b.client()
	if cli == nil || !cli.IsConnected() {
		b.em.errorf("niet verbonden")
		return
	}
	b.ensureChat(jid, "")
	ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
	defer cancel()
	// hypermeow handles @bot (WASA) encryption internally for bot JIDs.
	resp, err := cli.SendMessage(ctx, jid, &waE2E.Message{Conversation: proto.String(cmd.Text)})
	if err != nil {
		b.em.errorf("Send failed: %v", err)
		return
	}
	msg := Message{ID: string(resp.ID), FromMe: true, Text: cmd.Text, TS: resp.Timestamp.Unix(), Kind: "text"}
	if msg.TS == 0 {
		msg.TS = time.Now().Unix()
	}
	b.st.addMessage(jid.String(), msg)
	b.em.message(jid.String(), msg)
	b.em.sent(jid.String(), msg.ID)
	b.em.chats(b.st.chatList())
	if jid == museJID {
		b.armBotFallback()
	}
}

func (b *realBackend) sendAttachment(cmd Command) {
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
	data, err := os.ReadFile(cmd.Path)
	if err != nil {
		b.em.errorf("bijlage lezen: %v", err)
		return
	}
	cli := b.client()
	if cli == nil || !cli.IsConnected() {
		b.em.errorf("niet verbonden")
		return
	}
	kind, mimetype := attachmentKind(cmd.Path)
	var mediaType whatsmeow.MediaType
	switch kind {
	case "image":
		mediaType = whatsmeow.MediaImage
	case "video":
		mediaType = whatsmeow.MediaVideo
	case "audio":
		mediaType = whatsmeow.MediaAudio
	default:
		mediaType = whatsmeow.MediaDocument
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	defer cancel()
	up, err := cli.Upload(ctx, data, mediaType)
	if err != nil {
		b.em.errorf("Upload failed: %v", err)
		return
	}
	caption := proto.String(cmd.Caption)
	var msg *waE2E.Message
	switch kind {
	case "image":
		msg = &waE2E.Message{ImageMessage: &waE2E.ImageMessage{
			URL: proto.String(up.URL), DirectPath: proto.String(up.DirectPath),
			MediaKey: up.MediaKey, Mimetype: proto.String(mimetype), Caption: caption,
			FileEncSHA256: up.FileEncSHA256, FileSHA256: up.FileSHA256,
			FileLength: proto.Uint64(up.FileLength),
		}}
	case "video":
		msg = &waE2E.Message{VideoMessage: &waE2E.VideoMessage{
			URL: proto.String(up.URL), DirectPath: proto.String(up.DirectPath),
			MediaKey: up.MediaKey, Mimetype: proto.String(mimetype), Caption: caption,
			FileEncSHA256: up.FileEncSHA256, FileSHA256: up.FileSHA256,
			FileLength: proto.Uint64(up.FileLength),
		}}
	case "audio":
		msg = &waE2E.Message{AudioMessage: &waE2E.AudioMessage{
			URL: proto.String(up.URL), DirectPath: proto.String(up.DirectPath),
			MediaKey: up.MediaKey, Mimetype: proto.String(mimetype),
			FileEncSHA256: up.FileEncSHA256, FileSHA256: up.FileSHA256,
			FileLength: proto.Uint64(up.FileLength),
		}}
	default:
		msg = &waE2E.Message{DocumentMessage: &waE2E.DocumentMessage{
			URL: proto.String(up.URL), DirectPath: proto.String(up.DirectPath),
			MediaKey: up.MediaKey, Mimetype: proto.String(mimetype), Caption: caption,
			FileName:      proto.String(filepath.Base(cmd.Path)),
			FileEncSHA256: up.FileEncSHA256, FileSHA256: up.FileSHA256,
			FileLength: proto.Uint64(up.FileLength),
		}}
	}
	b.ensureChat(jid, "")
	resp, err := cli.SendMessage(ctx, jid, msg)
	if err != nil {
		b.em.errorf("Send failed: %v", err)
		return
	}
	text := cmd.Caption
	if text == "" {
		text = filepath.Base(cmd.Path)
	}
	out := Message{ID: string(resp.ID), FromMe: true, Text: text, TS: time.Now().Unix(), Kind: kind, Media: cmd.Path}
	b.st.addMessage(jid.String(), out)
	b.em.message(jid.String(), out)
	b.em.sent(jid.String(), out.ID)
	b.em.chats(b.st.chatList())
	if jid == museJID {
		b.armBotFallback()
	}
}

func (b *realBackend) openChat(cmd Command) {
	jid, err := parseRecipient(cmd.JID)
	if err != nil {
		b.em.errorf("%v", err)
		return
	}
	b.ensureChat(jid, "")
	b.em.messages(jid.String(), b.st.messages(jid.String()))
	b.st.setUnread(jid.String(), 0)
	b.em.chats(b.st.chatList())
	// Read receipt for the newest incoming message + presence subscribe so
	// typing notifications for this chat arrive.
	if cli := b.client(); cli != nil && cli.IsConnected() {
		go func() {
			ctx := context.Background()
			_ = cli.SubscribePresence(ctx, jid)
			if last, ok := b.st.lastMessage(jid.String()); ok && !last.FromMe {
				sender := jid
				_ = cli.MarkRead(ctx, []types.MessageID{types.MessageID(last.ID)},
					time.Unix(last.TS, 0), jid, sender)
			}
		}()
	}
}

func (b *realBackend) chatAction(cmd Command) {
	jid, err := parseRecipient(cmd.JID)
	if err != nil {
		b.em.errorf("%v", err)
		return
	}
	applyChatAction(b.st, jid.String(), cmd.Action, cmd.Value)
	b.em.chats(b.st.chatList())

	cli := b.client()
	if cli == nil || !cli.IsConnected() {
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	var patch appstate.PatchInfo
	switch cmd.Action {
	case "pin":
		patch = appstate.BuildPin(jid, cmd.Value)
	case "archive":
		ts, key := b.lastMessageKey(jid)
		patch = appstate.BuildArchive(jid, cmd.Value, ts, key)
	case "mute":
		// duration 0 + mute=true means muted forever
		patch = appstate.BuildMute(jid, cmd.Value, 0)
	case "read":
		ts, key := b.lastMessageKey(jid)
		patch = appstate.BuildMarkChatAsRead(jid, cmd.Value, ts, key)
	default:
		b.em.errorf("onbekende chat-actie %q", cmd.Action)
		return
	}
	if err := cli.SendAppState(ctx, patch); err != nil {
		b.em.errorf("Chat action sync failed: %v", err)
	}
}

func (b *realBackend) lastMessageKey(jid types.JID) (time.Time, *waCommon.MessageKey) {
	last, ok := b.st.lastMessage(jid.String())
	if !ok {
		return time.Time{}, nil
	}
	return time.Unix(last.TS, 0), &waCommon.MessageKey{
		RemoteJID: proto.String(jid.String()),
		FromMe:    proto.Bool(last.FromMe),
		ID:        proto.String(last.ID),
	}
}

// resync backs up session+cache, logs out, wipes the session and starts a
// fresh QR pairing. The backup stays on disk for manual recovery.
func (b *realBackend) resync() {
	b.em.status("connecting", "Resync: backup maken en opnieuw koppelen…", "")
	backupDir := filepath.Join(b.dir, "backup-"+time.Now().Format("20060102-150405"))
	_ = os.MkdirAll(backupDir, 0o700)
	b.st.save()
	for _, name := range []string{"session.db", "session.db-wal", "session.db-shm", "cache.json"} {
		if data, err := os.ReadFile(filepath.Join(b.dir, name)); err == nil {
			_ = os.WriteFile(filepath.Join(backupDir, name), data, 0o600)
		}
	}
	logf("resync backup in %s", backupDir)
	if cli := b.client(); cli != nil && cli.IsConnected() && cli.Store.ID != nil {
		ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
		_ = cli.Logout(ctx)
		cancel()
	}
	b.restartFresh()
}

// restartFresh tears down the client, deletes session files, clears cached
// chats and reconnects (which yields a fresh QR when unpaired).
func (b *realBackend) restartFresh() {
	b.mu.Lock()
	if b.restarting || b.closed {
		b.mu.Unlock()
		return
	}
	b.restarting = true
	cli, container := b.cli, b.container
	b.cli, b.container, b.caller, b.call = nil, nil, nil, nil
	b.mu.Unlock()

	if cli != nil {
		cli.Disconnect()
	}
	if container != nil {
		_ = container.Close()
	}
	for _, name := range []string{"session.db", "session.db-wal", "session.db-shm"} {
		_ = os.Remove(filepath.Join(b.dir, name))
	}
	b.st.clear()
	b.ensureMuseChat()
	b.em.chats(b.st.chatList())

	b.mu.Lock()
	b.restarting = false
	b.mu.Unlock()
	b.start()
}

// --- bot typing fallback ----------------------------------------------------

// armBotFallback shows "Muse denkt na…" if no real typing presence or reply
// arrives shortly after sending to Muse (bot presence is unreliable).
func (b *realBackend) armBotFallback() {
	b.mu.Lock()
	defer b.mu.Unlock()
	if b.botTimer != nil {
		b.botTimer.Stop()
	}
	b.botTimer = time.AfterFunc(1200*time.Millisecond, func() {
		b.em.typing(museJID.String(), true, "Muse denkt na…")
	})
}

func (b *realBackend) cancelBotFallback() {
	b.mu.Lock()
	defer b.mu.Unlock()
	if b.botTimer != nil {
		b.botTimer.Stop()
		b.botTimer = nil
	}
}
