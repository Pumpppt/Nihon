package routes

import (
	"net/http"
	"strings"
	"time"

	"nihon/backend/Valorant/catalog"
	"nihon/backend/Valorant/state"
)

func handleContracts(s *state.State, w http.ResponseWriter, r *http.Request, p string) (string, string, bool) {
	switch {
	case strings.HasPrefix(p, "/account-xp/v1/players/"):
		s.Mu.RLock()
		puuid, lvl, xp := s.PUUID, s.AccountLevel, s.AccountXP
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Version": 1,
			"Subject": puuid,
			"Progress": map[string]int{
				"Level": lvl,
				"XP":    xp,
			},
			"History":                   []any{},
			"LastTimeGrantedFirstWin":   time.Now().UTC().Format(time.RFC3339),
			"NextTimeFirstWinAvailable": time.Now().UTC().Add(24 * time.Hour).Format(time.RFC3339),
		})
		return "GET /account-xp/v1/players/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/contracts/v1/contracts/"):
		if r.Method == http.MethodPost && strings.Contains(p, "/special/") {
			idx := strings.Index(p, "/special/")
			cid := strings.Trim(p[idx+len("/special/"):], "/")
			if cid != "" {
				s.Mu.Lock()
				s.ActiveSpecialContract = cid
				s.Mu.Unlock()
				s.Save()
			}
		}
		s.Mu.RLock()
		puuid, activeSpecial, clientVer := s.PUUID, s.ActiveSpecialContract, s.Version
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, catalog.BuildPlayerContractsForVersion(puuid, activeSpecial, clientVer))
		return "GET /contracts/v1/contracts/{puuid}", "Valorant Contracts", true

	case p == "/contract-definitions/v2/definitions/story":
		state.WriteJSON(w, http.StatusOK, catalog.StoryPayload())
		return "GET /contract-definitions/v2/definitions/story", "Valorant Contracts", true

	case p == "/contract-definitions/v2/definitions":
		s.Mu.RLock()
		clientVer := s.Version
		s.Mu.RUnlock()
		payload := catalog.AllContractDefinitionsPayload()
		if strings.HasPrefix(clientVer, "release-01.08") {
			payload = catalog.FilterContractDefs108(payload)
		}
		w.Header().Set("Content-Type", "application/json; charset=utf-8")
		w.WriteHeader(http.StatusOK)
		_, _ = w.Write(payload)
		return "GET /contract-definitions/v2/definitions", "Valorant Contracts", true

	case strings.HasPrefix(p, "/contracts/v1/item-upgrades"),
		strings.HasPrefix(p, "/contracts/v2/item-upgrades"),
		p == "/contract-definitions/v2/item-upgrades",
		p == "/contract-definitions/v3/item-upgrades",
		strings.HasPrefix(p, "/contract-definitions/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"Definitions": []any{}})
		return "GET /contract-definitions/v2/item-upgrades", "Valorant Contracts", true

	case strings.HasPrefix(p, "/mass-rewards/v1/players/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Version":         1,
			"Subject":         puuid,
			"ProcessedGrants": []any{},
			"Grants":          []any{},
		})
		return "POST /mass-rewards/v1/players/{puuid}/reconcile", "Valorant PD", true
	}
	return "", "", false
}
