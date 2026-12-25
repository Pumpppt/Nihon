package routes

import (
	"encoding/json"
	"io"
	"net/http"
	"strings"

	"nihon/backend/Valorant/state"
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
		a := q.s.Get(id)
		out = append(out, map[string]any{"DisplayName": a.GameName, "Subject": id, "GameName": a.GameName, "TagLine": a.TagLine})
	}
	if q.r.Method == http.MethodPost {
		q.send(out[0])
		return
	}
	q.send(out)
}
