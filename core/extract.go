package main

import (
	"fmt"
	"strings"

	whatsmeow "github.com/polymorfa/hypermeow"
	"github.com/polymorfa/hypermeow/proto/waE2E"
)

// extracted is the GUI-facing view of a waE2E.Message.
type extracted struct {
	Kind string
	Text string
	// Download is the downloadable media proto (image/video/audio/document/
	// sticker), or nil. Ext is the file extension to cache it under.
	Download whatsmeow.DownloadableMessage
	Ext      string
	Mimetype string
	// Reaction target + emoji, when Kind == "reaction".
	ReactionTarget string
	ReactionEmoji  string
}

// unwrap peels the wrapper layers hypermeow may leave in place (history sync
// messages in particular are not pre-unwrapped like live events).
func unwrap(m *waE2E.Message) *waE2E.Message {
	for m != nil {
		switch {
		case m.GetEphemeralMessage() != nil:
			m = m.GetEphemeralMessage().GetMessage()
		case m.GetViewOnceMessage() != nil:
			m = m.GetViewOnceMessage().GetMessage()
		case m.GetViewOnceMessageV2() != nil:
			m = m.GetViewOnceMessageV2().GetMessage()
		case m.GetDocumentWithCaptionMessage() != nil:
			m = m.GetDocumentWithCaptionMessage().GetMessage()
		case m.GetDeviceSentMessage() != nil:
			m = m.GetDeviceSentMessage().GetMessage()
		case m.GetBotInvokeMessage() != nil:
			m = m.GetBotInvokeMessage().GetMessage()
		case m.GetEditedMessage() != nil:
			m = m.GetEditedMessage().GetMessage()
		default:
			return m
		}
	}
	return m
}

// extractMessage converts a (possibly wrapped) waE2E.Message to kind+text.
// It never returns an empty kind; unknown payloads become kind "other" with
// a short label so the GUI always has something to show.
func extractMessage(raw *waE2E.Message) extracted {
	m := unwrap(raw)
	if m == nil {
		return extracted{Kind: "other", Text: "[leeg bericht]"}
	}
	switch {
	case m.GetConversation() != "":
		return extracted{Kind: "text", Text: m.GetConversation()}
	case m.GetExtendedTextMessage() != nil:
		return extracted{Kind: "text", Text: m.GetExtendedTextMessage().GetText()}
	case m.GetImageMessage() != nil:
		im := m.GetImageMessage()
		return extracted{Kind: "image", Text: im.GetCaption(), Download: im,
			Ext: extForMimetype(im.GetMimetype(), ".jpg"), Mimetype: im.GetMimetype()}
	case m.GetVideoMessage() != nil:
		vm := m.GetVideoMessage()
		return extracted{Kind: "video", Text: vm.GetCaption(), Download: vm,
			Ext: extForMimetype(vm.GetMimetype(), ".mp4"), Mimetype: vm.GetMimetype()}
	case m.GetPtvMessage() != nil:
		vm := m.GetPtvMessage()
		return extracted{Kind: "video", Text: vm.GetCaption(), Download: vm,
			Ext: extForMimetype(vm.GetMimetype(), ".mp4"), Mimetype: vm.GetMimetype()}
	case m.GetAudioMessage() != nil:
		am := m.GetAudioMessage()
		label := "🎤 Spraakbericht"
		if !am.GetPTT() {
			label = "🎵 Audio"
		}
		return extracted{Kind: "audio", Text: label, Download: am,
			Ext: extForMimetype(am.GetMimetype(), ".ogg"), Mimetype: am.GetMimetype()}
	case m.GetDocumentMessage() != nil:
		dm := m.GetDocumentMessage()
		text := dm.GetCaption()
		if text == "" {
			text = dm.GetFileName()
		}
		return extracted{Kind: "document", Text: text, Download: dm,
			Ext: extForMimetype(dm.GetMimetype(), ""), Mimetype: dm.GetMimetype()}
	case m.GetStickerMessage() != nil:
		sm := m.GetStickerMessage()
		return extracted{Kind: "sticker", Text: "Sticker", Download: sm,
			Ext: extForMimetype(sm.GetMimetype(), ".webp"), Mimetype: sm.GetMimetype()}
	case m.GetReactionMessage() != nil:
		rm := m.GetReactionMessage()
		return extracted{Kind: "reaction", Text: rm.GetText(),
			ReactionTarget: rm.GetKey().GetID(), ReactionEmoji: rm.GetText()}
	case m.GetLocationMessage() != nil:
		lm := m.GetLocationMessage()
		text := strings.TrimSpace(lm.GetName() + " " + lm.GetAddress())
		if text == "" {
			text = fmt.Sprintf("📍 %.5f, %.5f", lm.GetDegreesLatitude(), lm.GetDegreesLongitude())
		}
		return extracted{Kind: "location", Text: text}
	case m.GetLiveLocationMessage() != nil:
		return extracted{Kind: "location", Text: "📍 Live locatie"}
	case m.GetContactMessage() != nil:
		return extracted{Kind: "contact", Text: "👤 " + m.GetContactMessage().GetDisplayName()}
	case m.GetContactsArrayMessage() != nil:
		return extracted{Kind: "contact", Text: "👤 Contacten"}
	case m.GetPollCreationMessage() != nil:
		return extracted{Kind: "poll", Text: "📊 " + m.GetPollCreationMessage().GetName()}
	case m.GetPollCreationMessageV2() != nil:
		return extracted{Kind: "poll", Text: "📊 " + m.GetPollCreationMessageV2().GetName()}
	case m.GetPollCreationMessageV3() != nil:
		return extracted{Kind: "poll", Text: "📊 " + m.GetPollCreationMessageV3().GetName()}
	case m.GetButtonsMessage() != nil:
		return extracted{Kind: "text", Text: m.GetButtonsMessage().GetContentText()}
	case m.GetListMessage() != nil:
		return extracted{Kind: "text", Text: m.GetListMessage().GetDescription()}
	case m.GetTemplateMessage() != nil:
		return extracted{Kind: "text", Text: templateText(m.GetTemplateMessage())}
	case m.GetInteractiveMessage() != nil:
		return extracted{Kind: "text", Text: m.GetInteractiveMessage().GetBody().GetText()}
	case m.GetRichResponseMessage() != nil:
		if t := richResponseText(m.GetRichResponseMessage()); t != "" {
			return extracted{Kind: "text", Text: t}
		}
		return extracted{Kind: "other", Text: "[bot-antwoord]"}
	case m.GetProtocolMessage() != nil:
		pm := m.GetProtocolMessage()
		switch pm.GetType() {
		case waE2E.ProtocolMessage_REVOKE:
			return extracted{Kind: "system", Text: "🚫 Dit bericht is verwijderd"}
		case waE2E.ProtocolMessage_EPHEMERAL_SETTING:
			return extracted{Kind: "system", Text: "Berichten verdwijnen-instelling gewijzigd"}
		default:
			return extracted{Kind: "system", Text: "[systeembericht]"}
		}
	case m.GetSenderKeyDistributionMessage() != nil:
		return extracted{Kind: "system", Text: ""}
	default:
		return extracted{Kind: "other", Text: "[bericht]"}
	}
}

func templateText(t *waE2E.TemplateMessage) string {
	if h := t.GetHydratedTemplate(); h != nil {
		return h.GetHydratedContentText()
	}
	return ""
}

// richResponseText pulls plain text out of a bot rich-response message
// (Meta AI / Muse style replies) without depending on its full schema.
func richResponseText(rr *waE2E.AIRichResponseMessage) string {
	var parts []string
	for _, sub := range rr.GetSubmessages() {
		if t := sub.GetMessageText(); t != "" {
			parts = append(parts, t)
		}
	}
	return strings.Join(parts, "\n")
}

func extForMimetype(mime, fallback string) string {
	mime = strings.ToLower(strings.Split(mime, ";")[0])
	switch mime {
	case "image/jpeg":
		return ".jpg"
	case "image/png":
		return ".png"
	case "image/webp":
		return ".webp"
	case "image/gif":
		return ".gif"
	case "video/mp4":
		return ".mp4"
	case "video/quicktime":
		return ".mov"
	case "video/webm":
		return ".webm"
	case "audio/ogg", "audio/opus":
		return ".ogg"
	case "audio/mpeg":
		return ".mp3"
	case "audio/mp4", "audio/aac":
		return ".m4a"
	case "application/pdf":
		return ".pdf"
	case "text/plain":
		return ".txt"
	case "application/zip":
		return ".zip"
	}
	if i := strings.LastIndex(mime, "/"); i >= 0 && i+1 < len(mime) {
		sub := mime[i+1:]
		if len(sub) <= 5 && !strings.ContainsAny(sub, ".+ ") {
			return "." + sub
		}
	}
	return fallback
}

// attachmentKind classifies a local file for send_attachment by extension.
func attachmentKind(path string) (kind, mimetype string) {
	lower := strings.ToLower(path)
	ext := ""
	if i := strings.LastIndex(lower, "."); i >= 0 {
		ext = lower[i:]
	}
	switch ext {
	case ".jpg", ".jpeg":
		return "image", "image/jpeg"
	case ".png":
		return "image", "image/png"
	case ".webp":
		return "image", "image/webp"
	case ".gif":
		return "image", "image/gif"
	case ".mp4":
		return "video", "video/mp4"
	case ".mov":
		return "video", "video/quicktime"
	case ".webm":
		return "video", "video/webm"
	case ".mkv":
		return "video", "video/x-matroska"
	case ".mp3":
		return "audio", "audio/mpeg"
	case ".ogg", ".opus":
		return "audio", "audio/ogg"
	case ".m4a":
		return "audio", "audio/mp4"
	case ".pdf":
		return "document", "application/pdf"
	case ".txt":
		return "document", "text/plain"
	case ".zip":
		return "document", "application/zip"
	default:
		return "document", "application/octet-stream"
	}
}
