package main

import (
	"fmt"
	"regexp"
	"strings"

	"github.com/polymorfa/hypermeow/types"
)

// museJID is the Muse bot chat. hypermeow knows it as types.MuseJID.
var museJID = types.MuseJID

var (
	phoneRe = regexp.MustCompile(`^\+?[0-9]{7,15}$`)
	userRe  = regexp.MustCompile(`^[0-9]+$`)
	// group ids: "120363012345678901" or legacy "31612345678-1234567890"
	groupRe = regexp.MustCompile(`^[0-9]+(-[0-9]+)?$`)
)

// parseRecipient validates and normalizes a recipient supplied by the GUI.
//
// Accepted forms:
//   - full JIDs: 31612345678@s.whatsapp.net, 123456789@lid,
//     120363012345678901@g.us, 1807055946647697@bot (Muse)
//   - bare phone numbers, with or without leading '+': +31612345678
//   - the literal "muse" (case-insensitive) for the Muse bot chat
//
// Anything else (broadcast, newsletter, status, empty user, junk) is rejected
// so the GUI can never accidentally message a non-chat address.
func parseRecipient(s string) (types.JID, error) {
	s = strings.TrimSpace(s)
	if s == "" {
		return types.EmptyJID, fmt.Errorf("empty recipient")
	}
	if strings.EqualFold(s, "muse") {
		return museJID, nil
	}
	if !strings.Contains(s, "@") {
		if !phoneRe.MatchString(s) {
			return types.EmptyJID, fmt.Errorf("invalid phone number %q", s)
		}
		return types.NewJID(strings.TrimPrefix(s, "+"), types.DefaultUserServer), nil
	}
	jid, err := types.ParseJID(s)
	if err != nil {
		return types.EmptyJID, fmt.Errorf("invalid JID %q: %w", s, err)
	}
	jid = jid.ToNonAD()
	switch jid.Server {
	case types.DefaultUserServer, types.LegacyUserServer:
		if !userRe.MatchString(jid.User) {
			return types.EmptyJID, fmt.Errorf("invalid phone JID %q", s)
		}
		jid.Server = types.DefaultUserServer
	case types.HiddenUserServer: // @lid
		if !userRe.MatchString(jid.User) {
			return types.EmptyJID, fmt.Errorf("invalid LID JID %q", s)
		}
	case types.GroupServer: // @g.us
		if !groupRe.MatchString(jid.User) {
			return types.EmptyJID, fmt.Errorf("invalid group JID %q", s)
		}
	case types.BotServer: // @bot, includes Muse
		if !userRe.MatchString(jid.User) {
			return types.EmptyJID, fmt.Errorf("invalid bot JID %q", s)
		}
	default:
		return types.EmptyJID, fmt.Errorf("unsupported JID server in %q", s)
	}
	return jid, nil
}

func isBotJID(jid types.JID) bool {
	return jid.Server == types.BotServer || jid.IsBot()
}

func isGroupJID(jid types.JID) bool {
	return jid.Server == types.GroupServer
}

// fallbackName is the display name used when no contact/group name is known.
func fallbackName(jid types.JID) string {
	if jid == museJID {
		return "Muse"
	}
	switch jid.Server {
	case types.BotServer:
		return "Bot " + jid.User
	case types.GroupServer:
		return "Groep " + jid.User
	case types.HiddenUserServer:
		return "Contact " + jid.User
	default:
		return "+" + jid.User
	}
}
