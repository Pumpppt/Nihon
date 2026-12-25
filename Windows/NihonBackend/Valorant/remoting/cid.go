package remoting

import (
	"strings"
)

func chatDomainFromCID(cid string) string {
	switch {
	case strings.Contains(cid, "@ares-parties"):
		return "ares-parties"
	case strings.Contains(cid, "@ares-pregame"):
		return "ares-pregame"
	case strings.Contains(cid, "@ares-coregame"):
		return "ares-coregame"
	default:
		return ""
	}
}

func chatScopedURI(base, cid string) string {
	if domain := chatDomainFromCID(cid); domain != "" {
		return base + "/" + domain
	}
	return base
}

func (srv *Server) extractConversationID(path, partyID string) string {
	rest := path
	for _, prefix := range []string{"/chat/v6/conversations/", "/chat/v4/conversations/", "/chat/v3/conversations/"} {
		if strings.HasPrefix(rest, prefix) {
			rest = strings.TrimPrefix(rest, prefix)
			break
		}
	}
	rest = strings.TrimSuffix(rest, "/messages")
	rest = strings.Trim(rest, "/")
	if rest != "" && rest != "ares-parties" {
		return rest
	}
	return partyID + "@ares-parties." + chatDomain
}
