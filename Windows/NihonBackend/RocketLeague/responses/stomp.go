package responses

import (
	"crypto/sha1"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"net/http"
	"strings"
	"sync"
	"time"

	"nihon/backend/RocketLeague/config"
	"nihon/backend/RocketLeague/profile"
)

type stompClient struct {
	accountID     string
	connectionID  string
	correlationID string
	isEpicConnect bool

	subMu sync.RWMutex
	subs  map[string]string

	send func(frame string) error
}

type stompBroker struct {
	mu      sync.RWMutex
	clients map[string][]*stompClient
	msgSeq  int64
}

var defaultStompBroker = &stompBroker{
	clients: make(map[string][]*stompClient),
}

func (b *stompBroker) nextMsgID() string {
	b.mu.Lock()
	defer b.mu.Unlock()
	b.msgSeq++
	return fmt.Sprintf("nihon-msg-%d", b.msgSeq)
}

func (b *stompBroker) register(c *stompClient) {
	if c.accountID == "" {
		return
	}
	b.mu.Lock()
	defer b.mu.Unlock()
	b.clients[c.accountID] = append(b.clients[c.accountID], c)
}

func (b *stompBroker) unregister(c *stompClient) {
	if c.accountID == "" {
		return
	}
	b.mu.Lock()
	defer b.mu.Unlock()
	list := b.clients[c.accountID]
	for i, existing := range list {
		if existing == c {
			b.clients[c.accountID] = append(list[:i], list[i+1:]...)
			break
		}
	}
	if len(b.clients[c.accountID]) == 0 {
		delete(b.clients, c.accountID)
	}
}

func (c *stompClient) sendMessage(subID, dest, msgType string, payload any) {
	msgID := defaultStompBroker.nextMsgID()
	corrID := c.correlationID
	if corrID == "" {
		corrID = profile.RandomHex(16)
	}
	envelope := map[string]any{
		"id":            msgID,
		"correlationId": corrID,
		"connectionId":  c.connectionID,
		"type":          msgType,
		"timestamp":     time.Now().UnixMilli(),
		"payload":       payload,
	}
	data, err := json.Marshal(envelope)
	if err != nil {
		return
	}
	var sb strings.Builder
	sb.WriteString("MESSAGE\n")
	sb.WriteString("destination:")
	sb.WriteString(dest)
	sb.WriteString("\n")
	sb.WriteString("subscription:")
	sb.WriteString(subID)
	sb.WriteString("\n")
	sb.WriteString("message-id:")
	sb.WriteString(msgID)
	sb.WriteString("\n")
	sb.WriteString("X-Epic-CorrelationId:")
	sb.WriteString(corrID)
	sb.WriteString("\n")
	sb.WriteString("content-type:application/json\n")
	sb.WriteString(fmt.Sprintf("content-length:%d\n\n", len(data)))
	sb.Write(data)
	sb.WriteByte(0)
	_ = c.send(sb.String())
}

func IsAccountOnline(accountID string) bool {
	defaultStompBroker.mu.RLock()
	defer defaultStompBroker.mu.RUnlock()
	for _, c := range defaultStompBroker.clients[accountID] {
		if c.isEpicConnect {
			return true
		}
	}
	return false
}

func (b *stompBroker) pushJSON(accountID, msgType string, payload any) {
	b.mu.RLock()
	targets := append([]*stompClient(nil), b.clients[accountID]...)
	b.mu.RUnlock()

	for _, c := range targets {
		if !c.isEpicConnect {
			continue
		}
		c.subMu.RLock()
		subsCopy := make(map[string]string, len(c.subs))
		for k, v := range c.subs {
			subsCopy[k] = v
		}
		c.subMu.RUnlock()

		if len(subsCopy) == 0 {
			continue
		}

		sent := false
		for subID, dest := range subsCopy {
			lowDest := strings.ToLower(dest)
			lowSub := strings.ToLower(subID)
			if lowDest == "launcher" || strings.Contains(lowDest, "epicaccountid") || strings.HasPrefix(lowSub, "sub-eas-") {
				c.sendMessage(subID, dest, msgType, payload)
				sent = true
			}
		}
		if !sent {
			for subID, dest := range subsCopy {
				c.sendMessage(subID, dest, msgType, payload)
			}
		}
	}
}

func NotifyPresenceUpdate(s *profile.Store, accountID, status, activity, connID string, props map[string]any) {
	if props == nil {
		props = map[string]any{}
	}
	if connID == "" {
		connID = "local-conn"
	}
	s.Mu.RLock()
	fs := s.Friends[accountID]
	var friendIDs []string
	if fs != nil {
		for fid := range fs.Friends {
			friendIDs = append(friendIDs, fid)
		}
	}
	s.Mu.RUnlock()

	payload := map[string]any{
		"accountId": accountID,
		"namespace": config.DefaultDeploymentID,
		"productId": config.DefaultProductID,
		"appId":     config.DefaultAppID,
		"status":    status,
		"activity":  map[string]any{"value": activity},
		"props":     props,
		"conns": []map[string]any{
			{
				"id":    connID,
				"props": map[string]any{},
			},
		},
		"perNs": []map[string]any{
			{
				"productId": config.DefaultProductID,
				"appId":     config.DefaultAppID,
				"status":    status,
				"activity":  map[string]any{"value": activity},
				"ns":        config.DefaultDeploymentID,
				"props":     props,
				"conns": []map[string]any{
					{
						"id":    connID,
						"props": map[string]any{},
					},
				},
			},
		},
	}
	for _, fid := range friendIDs {
		defaultStompBroker.pushJSON(fid, "presence.v1.UPDATE", payload)
	}
}

func NotifyFriendEvent(fromID, toID, result string) {
	now := time.Now().UTC().Format("2006-01-02T15:04:05.000Z")
	switch result {
	case "pending":
		defaultStompBroker.pushJSON(toID, "friends.v1.FRIEND_INVITE_ENTRY_ADDED", map[string]any{
			"accountId": fromID,
			"direction": "INCOMING",
			"created":   now,
			"favorite":  false,
		})
	case "accepted", "friends":
		defaultStompBroker.pushJSON(toID, "friends.v1.FRIEND_INVITE_ENTRY_REMOVED", map[string]any{
			"accountId": fromID,
			"direction": "OUTGOING",
		})
		defaultStompBroker.pushJSON(fromID, "friends.v1.FRIEND_INVITE_ENTRY_REMOVED", map[string]any{
			"accountId": toID,
			"direction": "INCOMING",
		})
		defaultStompBroker.pushJSON(toID, "friends.v1.FRIEND_ENTRY_ADDED", map[string]any{
			"accountId": fromID,
			"created":   now,
			"favorite":  false,
			"groups":    []any{},
			"mutual":    0,
			"alias":     "",
			"note":      "",
		})
		defaultStompBroker.pushJSON(fromID, "friends.v1.FRIEND_ENTRY_ADDED", map[string]any{
			"accountId": toID,
			"created":   now,
			"favorite":  false,
			"groups":    []any{},
			"mutual":    0,
			"alias":     "",
			"note":      "",
		})
	}
}

func NotifyFriendRemoval(fromID, toID, kind string) {
	eventType := "friends.v1.FRIEND_ENTRY_REMOVED"
	if kind == "invite" {
		eventType = "friends.v1.FRIEND_INVITE_ENTRY_REMOVED"
	}
	defaultStompBroker.pushJSON(toID, eventType, map[string]any{
		"accountId": fromID,
	})
	defaultStompBroker.pushJSON(fromID, eventType, map[string]any{
		"accountId": toID,
	})
}

func HandleEOSStompWebSocket(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	key := r.Header.Get("Sec-WebSocket-Key")
	if key == "" {
		http.Error(w, "missing Sec-WebSocket-Key", http.StatusBadRequest)
		return
	}

	hj, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "hijacking not supported", http.StatusInternalServerError)
		return
	}

	conn, rw, err := hj.Hijack()
	if err != nil {
		return
	}
	defer conn.Close()

	h := sha1.Sum([]byte(key + config.WSGUID))
	accept := base64.StdEncoding.EncodeToString(h[:])

	protoHeader := ""
	if reqProto := strings.TrimSpace(r.Header.Get("Sec-WebSocket-Protocol")); reqProto != "" {
		chosen := strings.TrimSpace(strings.Split(reqProto, ",")[0])
		if chosen != "" {
			protoHeader = "Sec-WebSocket-Protocol: " + chosen + "\r\n"
		}
	}

	_, _ = rw.WriteString(
		"HTTP/1.1 101 Switching Protocols\r\n" +
			"Upgrade: websocket\r\n" +
			"Connection: Upgrade\r\n" +
			"Sec-WebSocket-Accept: " + accept + "\r\n" +
			protoHeader + "\r\n",
	)
	if err := rw.Flush(); err != nil {
		return
	}

	s.AddWS(1)
	defer s.AddWS(-1)

	var writeMu sync.Mutex
	sendText := func(frame string) error {
		writeMu.Lock()
		defer writeMu.Unlock()
		if err := writeWSFrame(rw.Writer, 0x1, []byte(frame)); err != nil {
			return err
		}
		return rw.Flush()
	}

	isEpicConnect := strings.Contains(strings.ToLower(r.URL.Path), "epicconnect")
	httpAccountID := profile.ParseJWTSub(r.Header.Get("Authorization"))
	httpCorrID := r.Header.Get("X-Epic-CorrelationId")
	if httpCorrID == "" {
		httpCorrID = r.Header.Get("X-Epic-Correlation-ID")
	}

	client := &stompClient{
		accountID:     httpAccountID,
		connectionID:  profile.RandomHex(16),
		correlationID: httpCorrID,
		isEpicConnect: isEpicConnect,
		subs:          make(map[string]string),
		send:          sendText,
	}
	registered := false
	sentConnectedEvent := false

	resolveAndRegister := func(newAccountID string) {
		newAccountID = strings.TrimSpace(newAccountID)
		if newAccountID == "" {
			return
		}
		s.Mu.RLock()
		if rec := s.FindAccountByPUIDLocked(newAccountID); rec != nil {
			newAccountID = rec.AccountID
		}
		s.Mu.RUnlock()

		if registered && client.accountID == newAccountID {
			return
		}
		if registered {
			defaultStompBroker.unregister(client)
			registered = false
		}
		client.accountID = newAccountID
		defaultStompBroker.register(client)
		registered = true
	}

	resolveAndRegister(httpAccountID)
	defer func() {
		if registered {
			defaultStompBroker.unregister(client)
			if client.isEpicConnect && client.accountID != "" && !IsAccountOnline(client.accountID) {
				NotifyPresenceUpdate(s, client.accountID, "offline", "", client.connectionID, nil)
			}
		}
	}()

	for {
		opcode, payload, err := readWSFrame(rw.Reader)
		if err != nil {
			return
		}

		switch opcode {
		case 0x8:
			writeMu.Lock()
			_ = writeWSFrame(rw.Writer, 0x8, nil)
			_ = rw.Flush()
			writeMu.Unlock()
			return
		case 0x9:
			writeMu.Lock()
			_ = writeWSFrame(rw.Writer, 0xA, payload)
			_ = rw.Flush()
			writeMu.Unlock()
		case 0xA:
			continue
		case 0x1, 0x2:
			raw := string(payload)
			if strings.TrimSpace(raw) == "" {

				_ = sendText("\n")
				continue
			}

			cmd, headers := parseStompFrame(raw)
			switch cmd {
			case "CONNECT", "STOMP":
				if cid := headers["x-epic-correlationid"]; cid != "" {
					client.correlationID = cid
				} else if cid := headers["x-epic-correlation-id"]; cid != "" {
					client.correlationID = cid
				}
				if sub := profile.ParseJWTSub(headers["passcode"]); sub != "" {
					resolveAndRegister(sub)
				} else if sub := profile.ParseJWTSub(headers["authorization"]); sub != "" {
					resolveAndRegister(sub)
				}
				sessionID := profile.RandomHex(8)
				_ = sendText(fmt.Sprintf("CONNECTED\nversion:1.2\nheart-beat:0,0\nsession:%s\n\n\x00", sessionID))

			case "SUBSCRIBE":
				subID := headers["id"]
				dest := headers["destination"]
				if subID == "" {
					subID = "0"
				}
				if dest == "" {
					dest = "launcher"
				}

				parts := strings.Split(strings.Trim(dest, "/"), "/")
				for i := 0; i+1 < len(parts); i++ {
					if strings.EqualFold(parts[i], "epicAccountId") {
						resolveAndRegister(parts[i+1])
						break
					}
					if strings.EqualFold(parts[i], "productUserId") && client.accountID == "" {
						resolveAndRegister(parts[i+1])
						break
					}
				}

				client.subMu.Lock()
				client.subs[subID] = dest
				client.subMu.Unlock()

				if receipt := headers["receipt"]; receipt != "" {
					_ = sendText(fmt.Sprintf("RECEIPT\nreceipt-id:%s\n\n\x00", receipt))
				}

				if client.isEpicConnect && !sentConnectedEvent {
					sentConnectedEvent = true
					corrID := client.correlationID
					if corrID == "" {
						corrID = profile.RandomHex(16)
					}
					client.sendMessage(subID, dest, "core.connect.v1.connected", map[string]any{
						"connectionId":  client.connectionID,
						"correlationId": corrID,
						"timestamp":     time.Now().UnixMilli(),
					})
					if client.accountID != "" {
						NotifyPresenceUpdate(s, client.accountID, "online", "Main Menu", client.connectionID+"#"+subID, nil)
					}
				}

			case "UNSUBSCRIBE":
				if subID := headers["id"]; subID != "" {
					client.subMu.Lock()
					delete(client.subs, subID)
					client.subMu.Unlock()
				}
				if receipt := headers["receipt"]; receipt != "" {
					_ = sendText(fmt.Sprintf("RECEIPT\nreceipt-id:%s\n\n\x00", receipt))
				}

			case "SEND", "ACK", "NACK":
				if receipt := headers["receipt"]; receipt != "" {
					_ = sendText(fmt.Sprintf("RECEIPT\nreceipt-id:%s\n\n\x00", receipt))
				}

			case "DISCONNECT":
				if receipt := headers["receipt"]; receipt != "" {
					_ = sendText(fmt.Sprintf("RECEIPT\nreceipt-id:%s\n\n\x00", receipt))
				}
				return
			}
		}
	}
}

func parseStompFrame(raw string) (string, map[string]string) {
	headers := make(map[string]string)
	raw = strings.TrimLeft(raw, "\r\n")
	if idx := strings.IndexByte(raw, 0); idx >= 0 {
		raw = raw[:idx]
	}
	parts := strings.SplitN(raw, "\n\n", 2)
	if len(parts) < 2 {
		parts = strings.SplitN(raw, "\r\n\r\n", 2)
	}
	lines := strings.Split(strings.ReplaceAll(parts[0], "\r\n", "\n"), "\n")
	if len(lines) == 0 {
		return "", headers
	}
	cmd := strings.ToUpper(strings.TrimSpace(lines[0]))
	for _, line := range lines[1:] {
		if colon := strings.IndexByte(line, ':'); colon > 0 {
			k := strings.ToLower(strings.TrimSpace(line[:colon]))
			v := strings.TrimSpace(line[colon+1:])
			headers[k] = v
		}
	}
	return cmd, headers
}
