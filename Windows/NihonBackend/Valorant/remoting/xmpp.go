package remoting

import (
	"crypto/tls"
	"fmt"
	"net"
	"nihon/backend/Valorant/state"
	"os"
	"strings"
)

func (srv *Server) startXMPPServer(tlsCfg *tls.Config) {
	ln, err := tls.Listen("tcp", fmt.Sprintf("127.0.0.1:%d", state.Defaults().ChatPort), tlsCfg)
	if err != nil {
		return
	}
	go func() {
		for {
			conn, err := ln.Accept()
			if err != nil {
				return
			}
			go srv.handleXMPPConn(conn)
		}
	}()
}

func (srv *Server) handleXMPPConn(conn net.Conn) {
	defer conn.Close()
	a := srv.State.Get("") // until the client says who it is
	domain := a.Region + "1.pvp.net"
	jid, gn, tl := a.PUUID+"@"+domain+"/RC-NIHON", a.GameName, a.TagLine
	authenticated := false
	trace := os.Getenv("NIHON_CHAT_TRACE") == "1"
	if trace {
		fmt.Printf("[XMPP] connected %s\n", conn.RemoteAddr())
		defer fmt.Printf("[XMPP] disconnected %s\n", conn.RemoteAddr())
	}

	buf := make([]byte, 4096)
	var pending string
	for {
		n, err := conn.Read(buf)
		if err != nil || n == 0 {
			return
		}
		pending += string(buf[:n])
		if trace {
			fmt.Printf("[XMPP] << %s\n", pending)
		}

		for {
			idx := strings.Index(pending, "<stream:stream")
			if idx == -1 {
				break
			}
			end := strings.IndexByte(pending[idx:], '>')
			if end == -1 {
				break
			}
			pending = pending[:idx] + pending[idx+end+1:]
			var resp string
			if !authenticated {
				resp = `<?xml version='1.0'?><stream:stream from='` + domain + `' id='nihon-xmpp-1' version='1.0' xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'><stream:features><mechanisms xmlns='urn:ietf:params:xml:ns:xmpp-sasl'><mechanism>X-Riot-RSO-PAS</mechanism><mechanism>PLAIN</mechanism></mechanisms></stream:features>`
			} else {
				resp = `<?xml version='1.0'?><stream:stream from='` + domain + `' id='nihon-xmpp-2' version='1.0' xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'><stream:features><bind xmlns='urn:ietf:params:xml:ns:xmpp-bind'/><session xmlns='urn:ietf:params:xml:ns:xmpp-session'/></stream:features>`
			}
			_, _ = conn.Write([]byte(resp))
		}

		pending = strings.TrimLeft(pending, " \t\r\n")
		if strings.HasPrefix(pending, "<?xml") {
			if end := strings.Index(pending, "?>"); end != -1 {
				pending = pending[end+2:]
			}
		}

		for {
			stanza, rest, ok := extractXMPPStanza(pending, "auth")
			if !ok {
				break
			}
			pending = rest
			if who, ok := srv.xmppIdentity(stanza); ok {
				jid, gn, tl = who.PUUID+"@"+domain+"/RC-NIHON", who.GameName, who.TagLine
			}
			authenticated = true
			_, _ = conn.Write([]byte(`<success xmlns='urn:ietf:params:xml:ns:xmpp-sasl'/>`))
		}

		pending = answerStanzas(conn, pending, jid, gn, tl)

		if strings.Contains(pending, "</stream:stream>") {
			_, _ = conn.Write([]byte(`</stream:stream>`))
			return
		}
	}
}
