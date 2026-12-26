package routes

import "strings"

func handlePurchases(q *request) (string, string, bool) {
	switch {
	case q.p == "/users/purchases/steam":
		q.send(map[string]any{
			"orderId": q.s.NextSteamOrderID(),
			"status":  "ok",
		})
		return "POST /users/purchases/steam", "ProjectPlaytime Purchases", true

	case strings.HasPrefix(q.p, "/users/purchases/steam/"),
		strings.HasPrefix(q.p, "/users/purchases/google-play/"),
		strings.HasPrefix(q.p, "/users/purchases/apple-store/"):
		q.send(map[string]any{"status": "ok"})
		return q.r.Method + " /users/purchases/*", "ProjectPlaytime Purchases", true
	}
	return "", "", false
}
