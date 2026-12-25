package remoting

import (
	"net/http"
	"strings"
	"time"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
)

// handlePreferences saves whatever settings the client sends, per player.
func handlePreferences(c *call) (int, bool, bool) {
	key, ok := strings.CutPrefix(c.p, "/player-preferences/v1/data-json/")
	if !ok {
		return 0, false, false
	}
	if key == "" {
		key = "RoamingSet"
	}
	if c.r.Method == http.MethodPut || c.r.Method == http.MethodPost {
		body := routes.Body(c.r)
		if _, ok := body["data"]; !ok {
			data, upper := body["Data"]
			if !upper {
				data = body
			}
			body = map[string]any{"data": data}
		}
		if _, ok := body["modified"]; !ok {
			body["modified"] = time.Now().UnixMilli()
		}
		if _, ok := body["type"]; !ok {
			body["type"] = key
		}
		c.srv.State.Update(c.id.puuid, func(a *state.Account) { a.Preferences[key] = body })
		status, handled := c.send(body)
		return status, handled, true
	}
	if saved := c.id.account.Preferences[key]; saved != nil {
		status, handled := c.send(saved)
		return status, handled, true
	}
	v := c.vars()
	v["PREFKEY"] = key
	responses.Write(c.w, http.StatusOK, "chat/roaming.json", v)
	return http.StatusOK, true, true
}
