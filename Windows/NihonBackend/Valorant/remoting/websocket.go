package remoting

import (
	"crypto/sha1"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"net/http"
	"os"
	"strings"
	"time"
)

const wsMagicGUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

func (srv *Server) handleWAMPWebSocket(w http.ResponseWriter, r *http.Request, onLog func(method, url string, status int, found bool)) {
	key := r.Header.Get("Sec-WebSocket-Key")
	if key == "" {
		http.Error(w, "missing key", http.StatusBadRequest)
		return
	}
	hj, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "no hijack", http.StatusInternalServerError)
		return
	}
	conn, rw, err := hj.Hijack()
	if err != nil {
		return
	}
	defer conn.Close()

	h := sha1.Sum([]byte(key + wsMagicGUID))
	accept := base64.StdEncoding.EncodeToString(h[:])

	proto := r.Header.Get("Sec-WebSocket-Protocol")
	if os.Getenv("NIHON_CHAT_TRACE") == "1" {
		fmt.Printf("[WAMP OPEN] uri=%s proto=%q\n", r.URL.RequestURI(), proto)
	}
	resp := "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n"
	if proto != "" {
		firstProto := strings.TrimSpace(strings.Split(proto, ",")[0])
		resp += "Sec-WebSocket-Protocol: " + firstProto + "\r\n"
	}
	resp += "\r\n"
	_, _ = rw.WriteString(resp)
	_ = rw.Flush()

	client := &wampClient{
		rw:    rw,
		subs:  map[string]bool{},
		puuid: srv.CallerPUUID(r),
		pid:   pidOf(r),
		sent:  map[string]map[string]map[string]any{},
	}
	srv.wampMu.Lock()
	srv.wampClients[client] = struct{}{}
	srv.wampMu.Unlock()
	defer func() {
		srv.wampMu.Lock()
		delete(srv.wampClients, client)
		srv.wampMu.Unlock()
		srv.pushSocialWAMPUpdates() // friends see this player go offline
	}()

	go func() {
		ticker := time.NewTicker(25 * time.Second)
		defer ticker.Stop()
		for range ticker.C {
			client.mu.Lock()
			err := writeWAMPFrame(rw.Writer, 0x9, nil)
			if err == nil {
				err = rw.Flush()
			}
			client.mu.Unlock()
			if err != nil {
				return
			}
		}
	}()

	for {
		op, payload, err := readWAMPFrame(rw.Reader)
		if err != nil {
			return
		}
		switch op {
		case 0x8:
			client.mu.Lock()
			_ = writeWAMPFrame(rw.Writer, 0x8, nil)
			_ = rw.Flush()
			client.mu.Unlock()
			return
		case 0x9:
			client.mu.Lock()
			_ = writeWAMPFrame(rw.Writer, 0xA, payload)
			_ = rw.Flush()
			client.mu.Unlock()
		case 0x1:
			if onLog != nil {
				onLog("WAMP", string(payload), http.StatusOK, true)
			}
			var arr []any
			if json.Unmarshal(payload, &arr) == nil && len(arr) >= 2 {
				codeFloat, okCode := arr[0].(float64)
				topic, okTopic := arr[1].(string)
				if !okCode || !okTopic {
					continue
				}
				switch int(codeFloat) {
				case 5:
					client.mu.Lock()
					client.subs[topic] = true
					client.mu.Unlock()
					srv.sendInitialWAMPEvent(client, topic)
					if topic == "OnJsonApiEvent" || strings.HasPrefix(topic, "OnJsonApiEvent_chat_") && (strings.Contains(topic, "friend") || strings.Contains(topic, "presences")) {
						srv.pushSocialWAMPUpdates() // records what was sent, announces us as online
					}
				case 6:
					client.mu.Lock()
					delete(client.subs, topic)
					client.mu.Unlock()
				}
			}
		}
	}
}
