package routes

import (
	"net/http"
	"strings"

	"nihon/backend/Fortnite/responses"
)

func RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	p := r.URL.Path

	switch {
	case strings.HasPrefix(p, "/fortnite/api/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"nihon": "fortnite",
			"path":  p,
		})
		return r.Method + " " + p, "Fortnite", true
	default:
		return "", "", false
	}
}
