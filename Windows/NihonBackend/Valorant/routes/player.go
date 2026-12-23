package routes

import (
	"encoding/json"
	"io"
	"net/http"
	"strings"

	"nihon/backend/Valorant/catalog"
	"nihon/backend/Valorant/state"
)

func handlePlayer(s *state.State, w http.ResponseWriter, r *http.Request, p string) (string, string, bool) {
	switch {
	case strings.HasPrefix(p, "/personalization/v2/players/") && strings.HasSuffix(p, "/playerloadout"):
		if r.Method == http.MethodPut {
			var incoming map[string]any
			if json.NewDecoder(r.Body).Decode(&incoming) == nil && incoming != nil {
				s.Mu.Lock()
				incoming["Subject"] = s.PUUID
				if _, hasLower := incoming["subject"]; hasLower {
					incoming["subject"] = s.PUUID
				}
				nextVer := 2
				switch v := s.Loadout["Version"].(type) {
				case int:
					nextVer = v + 1
				case float64:
					nextVer = int(v) + 1
				default:
					switch lv := s.Loadout["version"].(type) {
					case int:
						nextVer = lv + 1
					case float64:
						nextVer = int(lv) + 1
					}
				}
				incoming["Version"] = nextVer
				if _, hasLower := incoming["version"]; hasLower {
					incoming["version"] = nextVer
				}
				s.Loadout = incoming
				out := s.Loadout
				s.Mu.Unlock()
				s.Save()
				state.WriteJSON(w, http.StatusOK, out)
				return "PUT /personalization/v2/players/{puuid}/playerloadout", "Valorant PD", true
			}
		}
		s.Mu.RLock()
		out := s.Loadout
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, out)
		return "GET /personalization/v2/players/{puuid}/playerloadout", "Valorant PD", true

	case p == "/name-service/v2/players":
		s.Mu.RLock()
		puuid, gn, tl := s.PUUID, s.GameName, s.TagLine
		s.Mu.RUnlock()
		var ids []string
		if rawBody, err := io.ReadAll(r.Body); err == nil && len(rawBody) > 0 {
			if json.Unmarshal(rawBody, &ids) != nil {
				var wrapped struct {
					Subjects []string `json:"Subjects"`
					Players  []string `json:"Players"`
					IDs      []string `json:"Ids"`
				}
				if json.Unmarshal(rawBody, &wrapped) == nil {
					if len(wrapped.Subjects) > 0 {
						ids = wrapped.Subjects
					} else if len(wrapped.Players) > 0 {
						ids = wrapped.Players
					} else if len(wrapped.IDs) > 0 {
						ids = wrapped.IDs
					}
				}
			}
		}
		if len(ids) == 0 {
			ids = []string{puuid}
		}
		out := make([]map[string]any, 0, len(ids))
		for _, id := range ids {
			name, tag := gn, tl
			if id != puuid {
				name, tag = "", ""
				s.Mu.RLock()
				if prof := s.Profiles[id]; prof != nil {
					name, tag = prof.GameName, prof.TagLine
				}
				s.Mu.RUnlock()
			}
			out = append(out, map[string]any{
				"DisplayName": "",
				"Subject":     id,
				"GameName":    name,
				"TagLine":     tag,
			})
		}
		state.WriteJSON(w, http.StatusOK, out)
		return r.Method + " /name-service/v2/players", "Valorant PD", true

	case strings.HasPrefix(p, "/mmr/v1/players/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Version":                     1,
			"Subject":                     puuid,
			"NewPlayerExperienceFinished": true,
			"QueueSkills":                 map[string]any{},
			"LatestCompetitiveUpdate":     map[string]any{},
			"IsLeaderboardAnonymized":     false,
			"IsActRankBadgeHidden":        false,
		})
		return "GET /mmr/v1/players/{puuid}", "Valorant PD", true

	case p == "/restrictions/v3/penalties":
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{"Subject": puuid, "Penalties": []any{}, "Version": 1})
		return "GET /restrictions/v3/penalties", "Valorant PD", true

	case strings.HasPrefix(p, "/daily-ticket/v1/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"DailyRewards": map[string]any{"RemainingLifetimeSeconds": 86400, "BonusMilestones": []any{}}})
		return "GET /daily-ticket/v1/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/match-history/v1/history/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{"Subject": puuid, "BeginIndex": 0, "EndIndex": 0, "Total": 0, "History": []any{}})
		return "GET /match-history/v1/history/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/playerPref/v3/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"data": ""})
		return "GET /playerPref/v3/", "Valorant PD", true

	case strings.HasPrefix(p, "/patch-notes/"):
		locale := strings.TrimPrefix(p, "/patch-notes/v1/notes/")
		if locale == p {
			locale = "fr_FR"
		}
		state.WriteJSON(w, http.StatusOK, catalog.BuildPatchNotes(locale))
		return "GET /patch-notes/v1/notes/{locale}", "Valorant Shared", true

	case p == "/news", p == "/v1/news", p == "/content/v1/news", strings.HasPrefix(p, "/news/"):
		state.WriteJSON(w, http.StatusOK, catalog.BuildNews())
		return "GET /v1/news", "Valorant Shared", true

	case strings.HasPrefix(p, "/collector/"), strings.HasPrefix(p, "/v1/accounts/") && strings.HasSuffix(p, "/events"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"status": "ok"})
		return "POST /collector/v2/events", "Valorant Telemetry", true
	}
	return "", "", false
}
