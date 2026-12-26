package routes

import "nihon/backend/ProjectPlaytime/state"

func handleHealth(q *request) (string, string, bool) {
	switch q.p {
	case "/health":
		q.send(map[string]any{"status": "ok"})
		return "GET /health", "ProjectPlaytime Health", true

	case "/users":
		var username, steamID string
		q.s.WithAccount(q.key, func(a *state.Account) {
			username = a.Username
			steamID = a.SteamID
		})
		q.send(map[string]any{
			"ok":       true,
			"steamId":  steamID,
			"username": username,
		})
		return q.r.Method + " /users", "ProjectPlaytime Users", true
	}
	return "", "", false
}
