package routes

import (
	"strings"

	"nihon/backend/ProjectPlaytime/state"
)

func handleMatches(q *request) (string, string, bool) {
	switch {
	case q.p == "/users/penalties":
		var secs int
		q.s.WithAccount(q.key, func(a *state.Account) {
			secs = a.HostQuitPenaltySeconds
		})
		q.send(map[string]any{"hostQuitPenaltyTimeLeftInSeconds": secs})
		return "GET /users/penalties", "ProjectPlaytime Penalties", true

	case strings.HasPrefix(q.p, "/users/matches/") && strings.HasSuffix(q.p, "/summary"):
		q.s.WithAccount(q.key, func(a *state.Account) {
			a.XP += 500
			for a.XP >= state.XPForLevel(a.Level+1) {
				a.Level++
			}
			a.Tickets += 150
		})
		q.send(map[string]any{
			"matchXp":             500,
			"wasMatchXpDoubled":   false,
			"dailyFirstGameBonus": 0,
			"tickets":             150,
		})
		return "POST /users/matches/{id}/summary", "ProjectPlaytime Match", true

	case strings.HasPrefix(q.p, "/users/matches/") && strings.HasSuffix(q.p, "/host-quit-penalty"):
		q.send(map[string]any{"hostQuitPenaltyTimeLeftInSeconds": 0})
		return "POST /users/matches/{id}/host-quit-penalty", "ProjectPlaytime Penalties", true
	}
	return "", "", false
}
