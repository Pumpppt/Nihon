package routes

import (
	"net/http"

	"nihon/backend/Valorant/state"
)

func RouteHTTP(s *state.State, w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	if ver := r.Header.Get("X-Riot-ClientVersion"); ver != "" {
		s.CaptureClientVersion(ver)
	}

	p := r.URL.Path
	if key, cat, ok := handleAuthAndConfig(s, w, r, p); ok {
		return key, cat, true
	}
	if key, cat, ok := handleStore(s, w, r, p); ok {
		return key, cat, true
	}
	if key, cat, ok := handleContracts(s, w, r, p); ok {
		return key, cat, true
	}
	if key, cat, ok := handleParty(s, w, r, p); ok {
		return key, cat, true
	}
	if key, cat, ok := handlePlayer(s, w, r, p); ok {
		return key, cat, true
	}
	return "", "", false
}
