package routes

import (
	"encoding/json"
	"io"
	"net/http"
	"strings"
	"sync"

	"nihon/backend/Valorant/state"
)

var (
	botNamesMu sync.RWMutex
	botNames   = map[string]string{
		"00000000-0000-0000-0000-0000000000b1": "Bot Alpha",
		"00000000-0000-0000-0000-0000000000b2": "Bot Bravo",
		"00000000-0000-0000-0000-0000000000b3": "Bot Charlie",
		"00000000-0000-0000-0000-0000000000b4": "Bot Delta",
		"00000000-0000-0000-0000-0000000000b5": "Bot Echo",
	}
)

func handlePlayer(q *request) (string, string, bool) {
	switch {
	case strings.HasPrefix(q.p, "/personalization/v2/players/") && strings.HasSuffix(q.p, "/playerloadout"):
		if q.r.Method == http.MethodPut || q.r.Method == http.MethodPost {
			if incoming := Body(q.r); len(incoming) > 0 {
				q.a = q.s.Update(q.a.PUUID, func(a *state.Account) { saveLoadout(a, incoming) })
			}
		}
		q.send(q.a.Loadout)
		return q.r.Method + " /personalization/v2/players/{puuid}/playerloadout", "Valorant PD", true

	case q.p == "/name-service/v2/players":
		q.names()
		return q.r.Method + " /name-service/v2/players", "Valorant PD", true

	case q.p == "/nihon/gs/botnames" && q.r.Method == http.MethodPost:
		raw, _ := io.ReadAll(io.LimitReader(q.r.Body, 1<<16))
		var incoming []string
		if json.Unmarshal(raw, &incoming) == nil && len(incoming) > 0 {
			uuids := []string{
				"00000000-0000-0000-0000-0000000000b1",
				"00000000-0000-0000-0000-0000000000b2",
				"00000000-0000-0000-0000-0000000000b3",
				"00000000-0000-0000-0000-0000000000b4",
				"00000000-0000-0000-0000-0000000000b5",
			}
			botNamesMu.Lock()
			for i := 0; i < len(incoming) && i < len(uuids); i++ {
				n := strings.TrimSpace(incoming[i])
				if n != "" {
					botNames[uuids[i]] = n
				}
			}
			botNamesMu.Unlock()
		}
		q.send(map[string]any{"ok": true})
		return "POST /nihon/gs/botnames", "Valorant GS", true
	}
	return "", "", false
}

// saveLoadout stores the client's loadout with canonical keys, advancing Version.
func saveLoadout(a *state.Account, incoming map[string]any) {
	var version int
	switch v := a.Loadout["Version"].(type) {
	case int:
		version = v
	case float64:
		version = int(v)
	}
	state.NormalizeLoadout(incoming, a.PUUID)
	incoming["Version"] = version + 1
	a.Loadout = incoming
}

func (q *request) names() {
	raw, _ := io.ReadAll(io.LimitReader(q.r.Body, 1<<20))
	var ids []string
	if json.Unmarshal(raw, &ids) != nil {
		var wrapped struct{ Subjects, Players, Ids []string }
		_ = json.Unmarshal(raw, &wrapped)
		ids = append(append(wrapped.Subjects, wrapped.Players...), wrapped.Ids...)
	}
	if len(ids) == 0 {
		ids = []string{q.a.PUUID}
	}
	out := []map[string]any{}
	for _, id := range ids {
		botNamesMu.RLock()
		botName, ok := botNames[strings.ToLower(id)]
		botNamesMu.RUnlock()
		if ok {
			out = append(out, map[string]any{"DisplayName": botName, "Subject": id, "GameName": botName, "TagLine": "BOT"})
			continue
		}
		a := q.s.Get(id)
		name := a.GameName
		if name == "" {
			name = "Player"
		}
		tag := a.TagLine
		if tag == "" {
			tag = "2026"
		}
		out = append(out, map[string]any{"DisplayName": name, "Subject": id, "GameName": name, "TagLine": tag})
	}
	if q.r.Method == http.MethodPost {
		q.send(out[0])
		return
	}
	q.send(out)
}
