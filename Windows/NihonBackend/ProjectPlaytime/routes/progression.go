package routes

import (
	"net/http"
	"strconv"
	"strings"

	"nihon/backend/ProjectPlaytime/state"
)

func handleProgression(q *request) (string, string, bool) {
	switch {
	case q.p == "/users/wallets":
		var coins, tickets int
		q.s.WithAccount(q.key, func(a *state.Account) {
			coins = a.Coins
			tickets = a.Tickets
		})
		q.send(map[string]any{"coins": coins, "tickets": tickets})
		return "GET /users/wallets", "ProjectPlaytime Wallet", true

	case q.p == "/users/level":
		var resp map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			if q.r.Method == http.MethodPost || q.r.Method == http.MethodPut {
				if lvlsStr := q.r.URL.Query().Get("levels"); lvlsStr != "" {
					if add, err := strconv.Atoi(lvlsStr); err == nil && add > 0 {
						a.Level += add
						a.XP = state.XPForLevel(a.Level)
					}
				}
			}
			resp = a.LevelPayload()
		})
		q.send(resp)
		return q.r.Method + " /users/level", "ProjectPlaytime Progression", true

	case q.p == "/users/perks":
		var resp map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			resp = a.PerksPayload()
		})
		q.send(resp)
		return "GET /users/perks", "ProjectPlaytime Perks", true

	case strings.HasPrefix(q.p, "/users/perks/"):
		perkID := strings.TrimPrefix(q.p, "/users/perks/")
		lvl := 1
		if lvlStr := q.r.URL.Query().Get("level"); lvlStr != "" {
			if parsed, err := strconv.Atoi(lvlStr); err == nil && parsed > 0 {
				lvl = parsed
			}
		}
		var resp map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			if perkID != "" {
				a.Perks[perkID] = lvl
			}
			resp = a.PerksPayload()
		})
		q.send(resp)
		return q.r.Method + " /users/perks/{id}", "ProjectPlaytime Perks", true
	}
	return "", "", false
}
