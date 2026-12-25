package remoting

import (
	"fmt"
	"html"
	"net"
	"strings"
	"time"
)

func answerStanzas(conn net.Conn, pending, jid, gn, tl string) string {
	gn, tl = html.EscapeString(gn), html.EscapeString(tl) // names come from the client
	for {
		stanza, rest, ok := extractXMPPStanza(pending, "iq")
		if !ok {
			break
		}
		pending = rest
		id := xmppAttr(stanza, "id")
		if id == "" {
			id = "1"
		}
		iqType := xmppAttr(stanza, "type")
		switch {
		case strings.Contains(stanza, "<bind"):
			_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'><bind xmlns='urn:ietf:params:xml:ns:xmpp-bind'><jid>` + jid + `</jid></bind></iq>`))
		case strings.Contains(stanza, "<session"):
			_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'/>`))
		case strings.Contains(stanza, "jabber:iq:riotgames:roster"):
			_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'><query xmlns='jabber:iq:riotgames:roster'/></iq>`))
		case strings.Contains(stanza, "jabber:iq:roster"):
			_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'><query xmlns='jabber:iq:roster'/></iq>`))
		case iqType == "get" || iqType == "set":
			_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'/>`))
		}
	}

	for {
		stanza, rest, ok := extractXMPPStanza(pending, "presence")
		if !ok {
			break
		}
		pending = rest
		to := xmppAttr(stanza, "to")
		if strings.Contains(to, "@") {
			_, _ = conn.Write([]byte(`<presence from='` + to + `' to='` + jid + `'><x xmlns='http://jabber.org/protocol/muc#user'><item affiliation='owner' role='moderator' jid='` + jid + `'/><status code='110'/><status code='210'/></x></presence>`))
		} else {
			_, _ = conn.Write([]byte(`<presence from='` + jid + `' to='` + jid + `'><show>chat</show><status>` + gn + `#` + tl + `</status></presence>`))
		}
	}

	for {
		stanza, rest, ok := extractXMPPStanza(pending, "message")
		if !ok {
			break
		}
		pending = rest
		to := xmppAttr(stanza, "to")
		msgType := xmppAttr(stanza, "type")
		if msgType == "groupchat" && strings.Contains(to, "@") {
			body := xmppInnerText(stanza, "body")
			if body != "" {
				id := xmppAttr(stanza, "id")
				if id == "" {
					id = fmt.Sprintf("nihon-xmpp-%d", time.Now().UTC().UnixMilli())
				}
				_, _ = conn.Write([]byte(`<message type='groupchat' id='` + id + `' from='` + to + `/` + gn + `' to='` + jid + `'><body>` + body + `</body></message>`))
			}
		}
	}
	return pending
}
