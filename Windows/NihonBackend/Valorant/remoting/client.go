package remoting

import (
	"bufio"
	"encoding/json"
	"fmt"
	"os"
	"sync"
)

type wampClient struct {
	mu   sync.Mutex
	rw   *bufio.ReadWriter
	subs map[string]bool

	puuid string // guarded by wampMu
	pid   uint32
	sent  map[string]map[string]map[string]any // guarded by socialPushMu
}

func (c *wampClient) sendJSON(v any) error {
	b, err := json.Marshal(v)
	if err != nil {
		return err
	}
	c.mu.Lock()
	err = writeWAMPFrame(c.rw.Writer, 0x1, b)
	if err == nil {
		err = c.rw.Flush()
	}
	c.mu.Unlock()
	if os.Getenv("NIHON_CHAT_TRACE") == "1" {
		if err != nil {
			fmt.Printf("[WAMP >> ERR] %v | %s\n", err, b)
		} else {
			fmt.Printf("[WAMP >>] %s\n", b)
		}
	}
	return err
}

func (srv *Server) broadcastWAMPEvent(topic, uri, eventType string, data any) {
	evt := []any{
		8,
		topic,
		map[string]any{
			"data":      data,
			"eventType": eventType,
			"uri":       uri,
		},
	}
	srv.wampMu.RLock()
	clients := make([]*wampClient, 0, len(srv.wampClients))
	for c := range srv.wampClients {
		c.mu.Lock()
		subbed := c.subs[topic]
		c.mu.Unlock()
		if subbed {
			clients = append(clients, c)
		}
	}
	srv.wampMu.RUnlock()
	for _, c := range clients {
		_ = c.sendJSON(evt)
	}
}

// topicFor is the name under which the client listens to topic, if it does.
// Some clients subscribe to every event at once.
func (c *wampClient) topicFor(topic string) string {
	c.mu.Lock()
	defer c.mu.Unlock()
	for _, t := range []string{topic, "OnJsonApiEvent"} {
		if c.subs[t] {
			return t
		}
	}
	return ""
}

func (c *wampClient) emit(topic, uri, eventType string, data any) {
	if t := c.topicFor(topic); t != "" {
		_ = c.sendJSON([]any{8, t, map[string]any{"data": data, "eventType": eventType, "uri": uri}})
	}
}

func (c *wampClient) pushList(topic, uri, field, key string, payload map[string]any) {
	items, _ := payload[field].([]map[string]any)
	now := map[string]map[string]any{}
	for _, it := range items {
		k, _ := it[key].(string)
		now[k] = it
	}
	for k, old := range c.sent[topic] {
		if _, ok := now[k]; !ok {
			c.emit(topic, uri, "Delete", map[string]any{field: []map[string]any{old}})
		}
	}
	c.sent[topic] = now
	c.emit(topic, uri, "Update", payload)
}

func (srv *Server) sendTo(puuid, topic, uri, eventType string, data any) {
	srv.wampMu.RLock()
	var mine []*wampClient
	for c := range srv.wampClients {
		if stripPID(c.puuid) == stripPID(puuid) {
			mine = append(mine, c)
		}
	}
	srv.wampMu.RUnlock()
	for _, c := range mine {
		c.emit(topic, uri, eventType, data)
	}
}
