// Package routes answers Project Playtime HTTP API requests (api.emob.dev).
package routes

import (
	"net/http"

	"nihon/backend/ProjectPlaytime/state"
)

var handlers = []func(*request) (key, category string, ok bool){
	handleHealth,
	handleInventory,
	handleProgression,
	handleRewards,
	handleMatches,
	handlePurchases,
	handleStore,
}

func RouteHTTP(s *state.State, w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	q := &request{
		s:   s,
		w:   w,
		r:   r,
		p:   r.URL.Path,
		key: s.Observe(r),
	}
	for _, handle := range handlers {
		if key, cat, ok := handle(q); ok {
			return key, cat, true
		}
	}
	return "", "", false
}
