// Package routes answers the game server side of the API.
package routes

import (
	"net/http"
	"regexp"
	"strings"
	"sync"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/state"
)

// playerPath finds the segments that carry a player, not a bundle or contract.
var playerPath = regexp.MustCompile(`/(?:players|sessions|wallet|storefront|history|daily-ticket/v1|store/v1/entitlements|contracts/v1/contracts)/([^/]+)`)

var table = sync.OnceValue(func() responses.Table { return responses.LoadTable("tables/game.json") })

// handlers answer the requests that depend on saved data.
var handlers = []func(*request) (key, category string, ok bool){handleGameserver, handleParty, handleStore, handlePlayer, handleContracts}

func RouteHTTP(s *state.State, w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	p := r.URL.Path
	// The client decides who it is: path first, then token or window.
	puuid := ""
	if m := playerPath.FindStringSubmatch(p); m != nil && state.IsID(m[1]) {
		puuid = m[1]
	}
	if puuid == "" || strings.HasPrefix(p, "/parties/") {
		puuid = r.Header.Get(CallerHeader)
	}
	q := &request{s: s, w: w, r: r, p: p, a: s.Observe(puuid, r)}
	for _, handle := range handlers {
		if key, cat, ok := handle(q); ok {
			return key, cat, true
		}
	}
	if route, ok := table().Match(p); ok {
		responses.Write(w, route.Status, route.File, s.Vars(q.a, r, 0))
		return r.Method + " " + route.Path, route.Category, true
	}
	return "", "", false
}
